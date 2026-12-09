/*
 * Hardware of the ESP32-S3-WROOM-1 N16R8 camera board (Freenove FNK0085,
 * also sold as "ESP32-S3-CAM"): 16 MB quad flash, 8 MB octal PSRAM, two USB-C
 * sockets ("COM" = CH340/CP210x on UART0, "USB" = native USB-Serial/JTAG) and
 * an OV5640 module on the 8-bit parallel camera bus.
 *
 * Only this block has to be changed for a different carrier board.  The
 * mapping below matches the pin labels of this board: XCLK on GPIO15, SCCB on
 * GPIO4/5, the eight data lines on GPIO8..GPIO18, VSYNC/HREF/PCLK on
 * GPIO6/7/13.  PWDN and RESET are not wired, the sensor is switched by
 * stopping XCLK and the DMA (see camera.c).
 */

#pragma once

#define BOARD_CAM_PIN_PWDN    (-1)
#define BOARD_CAM_PIN_RESET   (-1)
#define BOARD_CAM_PIN_XCLK    15
#define BOARD_CAM_PIN_SIOD     4 /* SCCB data */
#define BOARD_CAM_PIN_SIOC     5 /* SCCB clock */

#define BOARD_CAM_PIN_D7      16
#define BOARD_CAM_PIN_D6      17
#define BOARD_CAM_PIN_D5      18
#define BOARD_CAM_PIN_D4      12
#define BOARD_CAM_PIN_D3      10
#define BOARD_CAM_PIN_D2       8
#define BOARD_CAM_PIN_D1       9
#define BOARD_CAM_PIN_D0      11

#define BOARD_CAM_PIN_VSYNC    6
#define BOARD_CAM_PIN_HREF     7
#define BOARD_CAM_PIN_PCLK    13

/* Master clock of the sensor.  20 MHz is the usual value for OV5640 on the
 * S3; the DVP data rate at 1920x1080 stays well inside the LCD_CAM limits. */
#define BOARD_CAM_XCLK_HZ     20000000

/* Low-side Darlington switch for the illumination: high = lamp on, -1 = not
 * fitted.  GPIO21 is a free header pin on this board (right header, silk
 * "21"), no strapping, no JTAG pad, not on the flash/PSRAM bus.
 *
 * Wiring: GPIO21 -> 1 kOhm -> base, emitter -> GND, collector -> cathode of the
 * LED string, anode -> its supply.  A 10 kOhm resistor from the base to GND
 * keeps the lamp dark while the chip is in reset (the pin is high-Z then). */
#define BOARD_LAMP_GPIO       21
