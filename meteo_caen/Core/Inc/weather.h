/**
  * @file  weather.h
  * @brief Fetches the weather in Caen over Ethernet and prints it on the UART.
  */
#ifndef WEATHER_H
#define WEATHER_H

/** Sets up the module. Call once, after MX_LWIP_Init(). */
void Weather_Init(void);

/** Runs the module. Call repeatedly, after MX_LWIP_Process(). */
void Weather_Process(void);

/** Requests an immediate update (blue button). */
void Weather_Refresh(void);

#endif /* WEATHER_H */
