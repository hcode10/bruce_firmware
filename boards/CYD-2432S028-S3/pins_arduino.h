#ifndef Pins_Arduino_h
#define Pins_Arduino_h

#include <stdint.h>

// ---------------------------------------------------------------------------
// CYD-2432S028 with a stock 40-pin ESP32-S3-WROOM-1 (N16R8) soldered onto the
// original 38-pin ESP32-WROOM-32 footprint, shifted by +2 pads (the S3's two
// extra pins hang off one end, unsoldered).
//
// Every GPIO below is the original CYD/WROOM pin mapped through that +2 physical
// offset onto the S3. The offset is confirmed by hardware: the on-board CH340
// (old TX0/RX0 traces) reaches the S3 UART0 on GPIO43/44 -> clean boot logs.
//
// Octal PSRAM is DISABLED (see the .json: memory_type qio_qspi). With the +2
// shift nothing critical lands on the PSRAM pins (35/36/37) -- only the RGB LED,
// which stays disabled.
// ---------------------------------------------------------------------------

static const uint8_t TX = 43; // old GPIO1  (CH340 TX -> S3 UART0)
static const uint8_t RX = 44; // old GPIO3  (CH340 RX -> S3 UART0)

static const uint8_t SDA = 20; // old GPIO27
static const uint8_t SCL = 2;  // old GPIO22

static const uint8_t SS = 38;   // SD CS   old GPIO5
static const uint8_t MOSI = 1;  // SD MOSI old GPIO23
static const uint8_t MISO = 40; // SD MISO old GPIO19
static const uint8_t SCK = 39;  // SD SCK  old GPIO18

// Deepsleep wake on the touch IRQ line (old GPIO36 -> S3 GPIO6)
#define DEEPSLEEP_WAKEUP_PIN 6
#define DEEPSLEEP_PIN_ACT    LOW
#endif /* Pins_Arduino_h */
