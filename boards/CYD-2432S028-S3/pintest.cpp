// ---------------------------------------------------------------------------
// CYD-2432S028 (ESP32-S3 mod) — 4-combo visual role test (human-verified)
//
// Buzzed 5 LCD pins = {19,48,47,9,20}, all healthy. MOSI=9 (only one left after
// SCK/MISO in {19,20} and CS/DC in {47,48}). That leaves 4 combos. Each fills the
// panel a distinct color; whichever makes the screen show that color is correct.
//   RED    : SCK=19 CS=47 DC=48
//   GREEN  : SCK=19 CS=48 DC=47
//   BLUE   : SCK=20 CS=47 DC=48
//   YELLOW : SCK=20 CS=48 DC=47   (MOSI=9 always)
//
//   pio run -e CYD-S3-pintest -t upload -t monitor
// ---------------------------------------------------------------------------
#include <Arduino.h>
#include "hal/usb_serial_jtag_ll.h"

#define BL_PIN 42
#define T_MOSI 9

static int T_SCK, T_CS, T_DC;

static inline void sendByte(uint8_t d) {
    for (uint8_t b = 0; b < 8; b++) {
        digitalWrite(T_MOSI, (d & 0x80) ? HIGH : LOW);
        d <<= 1;
        digitalWrite(T_SCK, HIGH);
        digitalWrite(T_SCK, LOW);
    }
}
static inline void cmd(uint8_t c) { digitalWrite(T_DC, LOW); digitalWrite(T_CS, LOW); sendByte(c); digitalWrite(T_CS, HIGH); }
static inline void dat(uint8_t d) { digitalWrite(T_DC, HIGH); digitalWrite(T_CS, LOW); sendByte(d); digitalWrite(T_CS, HIGH); }

static void initLCD() {
    cmd(0x01); delay(150);
    cmd(0x11); delay(120);
    cmd(0x3A); dat(0x55);
    cmd(0x36); dat(0x48);
    cmd(0x29); delay(20);
}
static void fill(uint16_t c) {
    cmd(0x2A); dat(0); dat(0); dat(0); dat(239);
    cmd(0x2B); dat(0); dat(0); dat(0x01); dat(0x3F);
    cmd(0x2C);
    digitalWrite(T_DC, HIGH); digitalWrite(T_CS, LOW);
    uint8_t hi = c >> 8, lo = c & 0xFF;
    for (long i = 0; i < 240L * 320L; i++) { sendByte(hi); sendByte(lo); }
    digitalWrite(T_CS, HIGH);
}

struct Combo { int sck, cs, dc; const char *name; uint16_t col; };
static const Combo COMBOS[] = {
    {19, 47, 48, "RED",    0xF800},
    {19, 48, 47, "GREEN",  0x07E0},
    {20, 47, 48, "BLUE",   0x001F},
    {20, 48, 47, "YELLOW", 0xFFE0},
};

void setup() {
    Serial.begin(115200);
    delay(400);
    usb_serial_jtag_ll_phy_enable_pad(false);
    pinMode(BL_PIN, OUTPUT);
    digitalWrite(BL_PIN, HIGH);
    pinMode(T_MOSI, OUTPUT);
    Serial.println("\n\n=== 4-combo visual test (MOSI=9) ===");
}

void loop() {
    for (int i = 0; i < 4; i++) {
        T_SCK = COMBOS[i].sck;
        T_CS = COMBOS[i].cs;
        T_DC = COMBOS[i].dc;
        pinMode(T_SCK, OUTPUT);
        pinMode(T_CS, OUTPUT);
        pinMode(T_DC, OUTPUT);
        digitalWrite(T_CS, HIGH);
        digitalWrite(T_SCK, LOW);
        Serial.printf(">> %-7s : SCK=%d MOSI=9 CS=%d DC=%d\n", COMBOS[i].name, T_SCK, T_CS, T_DC);
        initLCD();
        fill(COMBOS[i].col);
        delay(3000);
    }
    Serial.println("--- repeating ---");
}
