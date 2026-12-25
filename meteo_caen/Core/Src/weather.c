/**
  * @file  weather.c
  * @brief Fetches the weather in Caen over Ethernet and prints it on the UART.
  *
  * Sequence, never blocking the main loop:
  *
  *   DHCP -> DNS -> TCP connection -> HTTP request -> display -> wait
  *
  * LwIP runs without an RTOS here (NO_SYS = 1): LwIP calls every "on_xxx"
  * function from MX_LWIP_Process(), so never concurrently with the rest of
  * the code.
  */
#include "weather.h"
#include "main.h"

#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/netif.h"
#include "lwip/tcp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- Settings ------------------------------------------------------------ */

#define API_HOST            "api.open-meteo.com"
#define API_PORT            80U
#define CITY                "Caen"
#define LATITUDE            "49.18"
#define LONGITUDE           "-0.36"

#define PERIOD_MS           (10U * 60U * 1000U)     /* one update every 10 min  */
#define RETRY_MS            (30U * 1000U)           /* after an error           */
#define TIMEOUT_MS          (15U * 1000U)           /* maximum request time     */

/* HTTP/1.0: the server sends the response in one piece, then closes the
 * connection. With HTTP/1.1 it would use chunked encoding. */
static const char REQUEST[] =
  "GET /v1/forecast?latitude=" LATITUDE "&longitude=" LONGITUDE
  "&current=temperature_2m,apparent_temperature,relative_humidity_2m,"
  "precipitation,weather_code,wind_speed_10m,wind_direction_10m"
  "&timezone=Europe%2FParis HTTP/1.0\r\n"
  "Host: " API_HOST "\r\n"
  "User-Agent: stm32-weather\r\n"
  "Connection: close\r\n"
  "\r\n";

/* --- Module state -------------------------------------------------------- */

typedef enum
{
  STATE_WAIT_IP,  /* cable unplugged or DHCP not finished */
  STATE_IDLE,     /* waiting for the next update          */
  STATE_DNS,      /* name lookup in progress              */
  STATE_HTTP      /* connecting or receiving              */
} State;

extern struct netif gnetif;           /* created by CubeMX in lwip.c */

static State           state = STATE_WAIT_IP;
static struct tcp_pcb *connection;     /* NULL when no connection is open */
static uint32_t        request_start;
static uint32_t        idle_start;
static uint32_t        idle_duration;

static char            response[2048];
static size_t          response_len;

/* --- LEDs: blue = request in progress, green = success, red = error ------- */

static void leds(GPIO_PinState green, GPIO_PinState blue, GPIO_PinState red)
{
  HAL_GPIO_WritePin(LD1_GPIO_Port, LD1_Pin, green);
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, blue);
  HAL_GPIO_WritePin(LD3_GPIO_Port, LD3_Pin, red);
}

static void go_idle(uint32_t duration)
{
  state = STATE_IDLE;
  idle_start = HAL_GetTick();
  idle_duration = duration;
}

static void fail(const char *reason)
{
  printf("[ERROR] %s, retrying in %lu s\r\n",
         reason, (unsigned long)(RETRY_MS / 1000U));
  leds(GPIO_PIN_RESET, GPIO_PIN_RESET, GPIO_PIN_SET);
  go_idle(RETRY_MS);
}

/* --- JSON parsing -------------------------------------------------------- */

/** Copies the value of "key" into dest. Enough for this simple, flat JSON. */
static int json_value(const char *json, const char *key, char *dest, size_t size)
{
  char pattern[40];
  size_t n = 0;

  snprintf(pattern, sizeof pattern, "\"%s\":", key);
  const char *p = strstr(json, pattern);
  if (p == NULL)
  {
    return 0;
  }
  p += strlen(pattern);
  if (*p == '"')
  {
    p++;
  }
  while (*p != '\0' && *p != ',' && *p != '}' && *p != '"' && n < size - 1U)
  {
    dest[n++] = *p++;
  }
  dest[n] = '\0';
  return n > 0U;
}

/** WMO weather codes, as documented by Open-Meteo. */
static const char *description(int code)
{
  switch (code)
  {
    case 0:                    return "Clear sky";
    case 1:                    return "Mainly clear";
    case 2:                    return "Partly cloudy";
    case 3:                    return "Overcast";
    case 45: case 48:          return "Fog";
    case 51: case 53: case 55: return "Drizzle";
    case 56: case 57:          return "Freezing drizzle";
    case 61:                   return "Light rain";
    case 63:                   return "Moderate rain";
    case 65:                   return "Heavy rain";
    case 66: case 67:          return "Freezing rain";
    case 71: case 73: case 75: return "Snow";
    case 77:                   return "Snow grains";
    case 80: case 81: case 82: return "Rain showers";
    case 85: case 86:          return "Snow showers";
    case 95:                   return "Thunderstorm";
    case 96: case 99:          return "Thunderstorm with hail";
    default:                   return "Unknown";
  }
}

static const char *compass_point(int degrees)
{
  static const char *const names[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  return names[((degrees + 22) / 45) % 8];
}

static void print_weather(void)
{
  char observed[20], temp[12], feels_like[12], humidity[12];
  char rain[12], code[8], wind[12], direction[8];

  response[response_len] = '\0';

  /* Expected first line: "HTTP/1.x 200 OK" */
  if (strncmp(response, "HTTP/1.", 7) != 0 || strncmp(response + 8, " 200", 4) != 0)
  {
    fail("Unexpected HTTP response");
    return;
  }

  /* The same keys exist in "current_units", so start from "current". */
  const char *json = strstr(response, "\"current\":{");
  if (json == NULL
      || !json_value(json, "time", observed, sizeof observed)
      || !json_value(json, "temperature_2m", temp, sizeof temp)
      || !json_value(json, "apparent_temperature", feels_like, sizeof feels_like)
      || !json_value(json, "relative_humidity_2m", humidity, sizeof humidity)
      || !json_value(json, "precipitation", rain, sizeof rain)
      || !json_value(json, "weather_code", code, sizeof code)
      || !json_value(json, "wind_speed_10m", wind, sizeof wind)
      || !json_value(json, "wind_direction_10m", direction, sizeof direction))
  {
    fail("Incomplete JSON");
    return;
  }

  /* "2026-12-25T21:30" -> "2026-12-25 21:30" */
  char *t = strchr(observed, 'T');
  if (t != NULL)
  {
    *t = ' ';
  }

  printf("\r\n");
  printf("======== Weather in %s =========\r\n", CITY);
  printf("  Observed at   : %s\r\n", observed);
  printf("  Conditions    : %s\r\n", description(atoi(code)));
  printf("  Temperature   : %s °C (feels like %s °C)\r\n", temp, feels_like);
  printf("  Humidity      : %s %%\r\n", humidity);
  printf("  Precipitation : %s mm\r\n", rain);
  printf("  Wind          : %s km/h, %s\r\n", wind, compass_point(atoi(direction)));
  printf("====================================\r\n");

  leds(GPIO_PIN_SET, GPIO_PIN_RESET, GPIO_PIN_RESET);
  go_idle(PERIOD_MS);
}

/* --- TCP / HTTP ---------------------------------------------------------- */

static void detach(struct tcp_pcb *pcb)
{
  tcp_arg(pcb, NULL);
  tcp_recv(pcb, NULL);
  tcp_err(pcb, NULL);
  connection = NULL;
}

/** TCP error: LwIP has already freed the connection, do not touch it again. */
static void on_error(void *arg, err_t err)
{
  LWIP_UNUSED_ARG(arg);
  connection = NULL;
  printf("[HTTP] LwIP error %d\r\n", (int)err);
  fail("Connection lost or refused");
}

static err_t on_receive(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
  LWIP_UNUSED_ARG(arg);
  LWIP_UNUSED_ARG(err);

  if (p != NULL)
  {
    size_t room = sizeof response - 1U - response_len;
    size_t n = (p->tot_len < room) ? p->tot_len : room;

    response_len += pbuf_copy_partial(p, response + response_len, (u16_t)n, 0);
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
  }

  /* p == NULL: the server closed, so the response is complete. */
  err_t result = ERR_OK;
  detach(pcb);
  if (tcp_close(pcb) != ERR_OK)
  {
    tcp_abort(pcb);
    result = ERR_ABRT;
  }
  print_weather();
  return result;
}

static err_t on_connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
  LWIP_UNUSED_ARG(arg);
  LWIP_UNUSED_ARG(err);

  err_t e = tcp_write(pcb, REQUEST, sizeof REQUEST - 1U, 0);
  if (e == ERR_OK)
  {
    e = tcp_output(pcb);
  }
  if (e != ERR_OK)
  {
    detach(pcb);
    tcp_abort(pcb);
    fail("Could not send the request");
    return ERR_ABRT;
  }
  return ERR_OK;
}

static void connect_to(const ip_addr_t *ip)
{
  printf("[HTTP] Connecting to %s\r\n", ipaddr_ntoa(ip));
  state = STATE_HTTP;
  response_len = 0;

  connection = tcp_new();
  if (connection == NULL)
  {
    fail("Not enough TCP memory");
    return;
  }
  tcp_recv(connection, on_receive);
  tcp_err(connection, on_error);

  if (tcp_connect(connection, ip, API_PORT, on_connected) != ERR_OK)
  {
    struct tcp_pcb *pcb = connection;
    detach(pcb);
    tcp_abort(pcb);
    fail("Could not connect");
  }
}

/* --- DNS ----------------------------------------------------------------- */

static void on_dns(const char *name, const ip_addr_t *ip, void *arg)
{
  LWIP_UNUSED_ARG(name);
  LWIP_UNUSED_ARG(arg);

  if (state != STATE_DNS)
  {
    return;                         /* the answer came too late */
  }
  if (ip == NULL)
  {
    fail("Name not found (DNS)");
    return;
  }
  connect_to(ip);
}

static void start_request(void)
{
  ip_addr_t ip;

  printf("\r\n[DNS]  Looking up %s\r\n", API_HOST);
  leds(GPIO_PIN_RESET, GPIO_PIN_SET, GPIO_PIN_RESET);
  state = STATE_DNS;
  request_start = HAL_GetTick();

  err_t e = dns_gethostbyname(API_HOST, &ip, on_dns, NULL);
  if (e == ERR_OK)
  {
    connect_to(&ip);                /* address already cached */
  }
  else if (e != ERR_INPROGRESS)
  {
    fail("Could not send the DNS request");
  }
}

/* --- Public functions ---------------------------------------------------- */

void Weather_Init(void)
{
  printf("\r\n\r\n*** STM32F767ZI - Weather in %s over Ethernet ***\r\n", CITY);
  printf("[ETH]  Waiting for the cable and an IP address (DHCP)...\r\n");
}

void Weather_Refresh(void)
{
  if (state == STATE_IDLE)
  {
    idle_duration = 0;
  }
}

void Weather_Process(void)
{
  uint32_t now = HAL_GetTick();
  int network_ok = netif_is_link_up(&gnetif) && dhcp_supplied_address(&gnetif);

  /* Cable unplugged: drop everything and start over. */
  if (!network_ok && state != STATE_WAIT_IP)
  {
    if (connection != NULL)
    {
      struct tcp_pcb *pcb = connection;
      detach(pcb);
      tcp_abort(pcb);
    }
    printf("[ETH]  Network lost, waiting...\r\n");
    leds(GPIO_PIN_RESET, GPIO_PIN_RESET, GPIO_PIN_SET);
    state = STATE_WAIT_IP;
    return;
  }

  switch (state)
  {
    case STATE_WAIT_IP:
      if (network_ok)
      {
        printf("[DHCP] IP address: %s\r\n", ip4addr_ntoa(netif_ip4_addr(&gnetif)));
        start_request();
      }
      break;

    case STATE_IDLE:
      if (now - idle_start >= idle_duration)
      {
        start_request();
      }
      break;

    case STATE_DNS:
    case STATE_HTTP:
      if (now - request_start >= TIMEOUT_MS)
      {
        if (connection != NULL)
        {
          struct tcp_pcb *pcb = connection;
          detach(pcb);
          tcp_abort(pcb);
        }
        fail("Request timed out");
      }
      break;
  }
}
