#include "rssi_tracker.h"

#include "core/display.h"
#include "core/mykeyboard.h"
#include "core/net_utils.h"
#include "modules/others/audio.h"
#include <WiFi.h>
#include <globals.h>

// ----------------------------------------------------------------------------
// Tunables
// ----------------------------------------------------------------------------
namespace {

constexpr int AVG_WINDOW = 5;         // sliding average length
constexpr int RSSI_FLOOR = -90;       // weak end of the useful range (dBm)
constexpr int RSSI_CEIL = -30;        // strong end of the useful range (dBm)
constexpr int STRONG_THRESHOLD = -40; // "you're basically on it" cue
constexpr uint32_t SCAN_MS = 110;     // dwell per channel for the targeted scan

constexpr uint32_t BEEP_MIN_INTERVAL = 100;  // fastest beep spacing (ms)
constexpr uint32_t BEEP_MAX_INTERVAL = 1000; // slowest beep spacing (ms)
constexpr uint32_t BEEP_DURATION = 40;       // non-blocking beep length (ms)

constexpr int SEG_COUNT = 20; // bargraph segments
constexpr int CW = 6;         // GLCD glyph width at text size 1 (px)

bool macEq(const uint8_t *a, const uint8_t *b) {
    for (int i = 0; i < 6; i++)
        if (a[i] != b[i]) return false;
    return true;
}

// Level colour used for both the bargraph and the numbers.
uint16_t levelColor(int rssi) {
    if (rssi >= -55) return TFT_GREEN;
    if (rssi >= -70) return TFT_YELLOW;
    return TFT_RED;
}

// Normalise an RSSI value to 0.0 (floor) .. 1.0 (ceil).
float rssiNorm(int rssi) {
    float t = (float)(rssi - RSSI_FLOOR) / (float)(RSSI_CEIL - RSSI_FLOOR);
    return constrain(t, 0.0f, 1.0f);
}

// ----------------------------------------------------------------------------
// Measurement loop
// ----------------------------------------------------------------------------
void rssi_tracker_run(const uint8_t *bssid, int channel, const String &ssid) {
    // Drain any button left over from the target selection menu.
    delay(200);
    check(SelPress);
    check(EscPress);
    check(AnyKeyPress);

    // --- Geometry (tuned for the 320x170 landscape panel, derived from the
    //     live screen size so it degrades gracefully on other displays) ------
    const int W = tftWidth;
    const int H = tftHeight;
    const int padX = 8;
    const int topY = BORDER_PAD_Y + 20;    // first row, clear of the title band
    const int yBssid = topY;               // BSSID line
    const int ySsid = topY + 12;           // SSID line
    const int yDiv = topY + 24;            // divider rule
    const int yBig = topY + 30;            // big averaged number (size FG)
    const int yInst = yBig + 30;           // instant RSSI + channel (size FP)
    const int barH = 22;
    const int barY = H - barH - 18;        // signal bar
    const int barX = padX;
    const int barW = W - 2 * padX;
    const int segStep = barW / SEG_COUNT;
    const int segW = segStep - 2;
    const int yBottom = H - 9;             // scale ends + hint share the last row

    // --- Static frame (drawn once) --------------------------------------
    drawMainBorderWithTitle("RSSI TRACKER");

    tft.setTextSize(FP);
    tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
    tft.drawString("BSSID " + macToString(bssid), padX, yBssid);
    String ssidLabel = ssid.length() ? ssid : String("<hidden>");
    if (ssidLabel.length() > 26) ssidLabel = ssidLabel.substring(0, 26);
    tft.drawString("SSID  " + ssidLabel, padX, ySsid);

    tft.drawFastHLine(padX, yDiv, W - 2 * padX, bruceConfig.priColor);

    // "dBm" unit sits to the right of the (dynamic) big number.
    tft.setTextSize(FM);
    tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
    tft.drawString("dBm", padX + 88, yBig + 8);

    // Empty bargraph outline + fixed scale labels at each end.
    for (int s = 0; s < SEG_COUNT; s++) {
        int sx = barX + s * segStep;
        tft.drawRect(sx, barY, segW, barH, bruceConfig.priColor);
    }
    tft.setTextSize(FP);
    tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
    tft.drawString(String(RSSI_FLOOR), barX, yBottom);
    tft.drawString(String(RSSI_CEIL), barX + barW - 3 * CW, yBottom);

    // --- Loop state ------------------------------------------------------
    int hist[AVG_WINDOW];
    int histCount = 0, histIdx = 0;
    long histSum = 0;

    bool muted = false;
    uint32_t lastBeep = 0;

    // Cached values so we only repaint what actually changes.
    int lastAvg = 999, lastInst = 999, lastCh = -1, lastTrend = -2, lastFilled = 0;
    uint16_t lastColor = 0;
    int lastMuted = -1;
    uint32_t lastMissAt = 0;
    bool haveReading = false;

    // Centre hint (mute state); clears only the band between the scale labels.
    auto drawHint = [&]() {
        String h = String("OK:") + (muted ? "unmute" : "mute") + "  ESC:back";
        int hx = (W - (int)h.length() * CW) / 2;
        tft.fillRect(barX + 4 * CW, yBottom - 1, W - 2 * (barX + 4 * CW), 10, bruceConfig.bgColor);
        tft.setTextSize(FP);
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        tft.drawString(h, hx, yBottom);
    };
    drawHint();

    while (!check(EscPress)) {
        if (check(SelPress)) {
            muted = !muted;
            if (muted) {
#if defined(BUZZ_PIN)
                noTone(BUZZ_PIN);
#endif
            }
        }

        // Targeted, single-channel scan filtered on the BSSID. Passing the known
        // channel keeps it fast; channel 0 falls back to hopping all channels.
        uint8_t ch = channel > 0 ? (uint8_t)channel : 0;
        int n = WiFi.scanNetworks(false, true, false, SCAN_MS, ch, nullptr, bssid);
        int inst = 0;
        bool found = false;
        if (n > 0) {
            inst = WiFi.RSSI(0);
            int foundCh = WiFi.channel(0);
            if (foundCh > 0) channel = foundCh;
            found = true;
        }
        WiFi.scanDelete();

        if (found) {
            haveReading = true;
            // Sliding average over the last AVG_WINDOW readings.
            if (histCount < AVG_WINDOW) {
                hist[histCount++] = inst;
                histSum += inst;
            } else {
                histSum -= hist[histIdx];
                hist[histIdx] = inst;
                histSum += inst;
                histIdx = (histIdx + 1) % AVG_WINDOW;
            }
            int avg = (int)(histSum / histCount);

            // --- Beeper --------------------------------------------------
            if (!muted && bruceConfig.soundEnabled) {
                float t = rssiNorm(avg);
                if (avg >= STRONG_THRESHOLD) {
                    // Distinct rapid high trill: "you're there".
                    if (millis() - lastBeep >= 70) {
                        lastBeep = millis();
                        _tone(4000, 40);
                    }
                } else {
                    // Non-linear (t^2) so beep spacing tightens sharply as you
                    // close in on the target, giving finer aim near the peak.
                    uint32_t interval =
                        (uint32_t)(BEEP_MAX_INTERVAL - (BEEP_MAX_INTERVAL - BEEP_MIN_INTERVAL) * t * t);
                    unsigned int freq = 1800 + (unsigned int)(1400 * t);
                    if (millis() - lastBeep >= interval) {
                        lastBeep = millis();
                        _tone(freq, BEEP_DURATION);
                    }
                }
            }

            uint16_t color = levelColor(avg);

            // --- Averaged RSSI (big) + trend arrow -----------------------
            if (avg != lastAvg) {
                tft.fillRect(padX, yBig, 80, 24, bruceConfig.bgColor);
                tft.setTextSize(FG);
                tft.setTextColor(color, bruceConfig.bgColor);
                tft.drawString(String(avg), padX, yBig);

                int trend = (lastAvg == 999) ? 0 : (avg > lastAvg ? 1 : (avg < lastAvg ? -1 : 0));
                if (trend != lastTrend) {
                    int ax = W - 44, ay = yBig, ah = 22, aw = 26;
                    tft.fillRect(ax - 2, ay, aw + 6, ah + 2, bruceConfig.bgColor);
                    if (trend > 0)
                        tft.fillTriangle(ax, ay + ah, ax + aw, ay + ah, ax + aw / 2, ay, TFT_GREEN);
                    else if (trend < 0)
                        tft.fillTriangle(ax, ay, ax + aw, ay, ax + aw / 2, ay + ah, TFT_RED);
                    else
                        tft.fillRect(ax, ay + ah / 2 - 2, aw, 4, bruceConfig.priColor);
                    lastTrend = trend;
                }
                lastAvg = avg;
            }

            // --- Instant RSSI + channel ----------------------------------
            if (inst != lastInst || channel != lastCh) {
                tft.fillRect(padX, yInst, W - 2 * padX, 10, bruceConfig.bgColor);
                tft.setTextSize(FP);
                tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
                tft.drawString("inst " + String(inst) + " dBm", padX, yInst);
                String chs = "CH " + String(channel);
                tft.drawString(chs, W - padX - (int)chs.length() * CW, yInst);
                lastInst = inst;
                lastCh = channel;
            }

            // --- Bargraph (only changed segments) ------------------------
            int filled = (int)roundf(rssiNorm(avg) * SEG_COUNT);
            if (filled != lastFilled || color != lastColor) {
                for (int s = 0; s < SEG_COUNT; s++) {
                    bool on = s < filled;
                    bool was = s < lastFilled;
                    if (on != was || (on && color != lastColor)) {
                        int sx = barX + s * segStep;
                        if (on) {
                            tft.fillRect(sx, barY, segW, barH, color);
                        } else {
                            tft.fillRect(sx, barY, segW, barH, bruceConfig.bgColor);
                            tft.drawRect(sx, barY, segW, barH, bruceConfig.priColor);
                        }
                    }
                }
                lastFilled = filled;
                lastColor = color;
            }
        } else {
            // No echo from the target this round.
            if (haveReading && millis() - lastMissAt > 400) {
                lastMissAt = millis();
                if (lastInst != 998) {
                    tft.fillRect(padX, yInst, W - 2 * padX, 10, bruceConfig.bgColor);
                    tft.setTextSize(FP);
                    tft.setTextColor(TFT_RED, bruceConfig.bgColor);
                    tft.drawString("searching...", padX, yInst);
                    lastInst = 998;
                }
            }
        }

        if (lastMuted != (int)muted) {
            drawHint();
            lastMuted = (int)muted;
        }

        delay(5); // feed the watchdog and let the input task breathe
    }

#if defined(BUZZ_PIN)
    noTone(BUZZ_PIN);
#endif
}

} // namespace

// ----------------------------------------------------------------------------
// Target selection + entry point
// ----------------------------------------------------------------------------
void rssi_tracker_menu() {
    // Make sure the radio is up so we can scan (leave an existing STA link alone).
    if (WiFi.getMode() == WIFI_MODE_NULL) {
        WiFi.mode(WIFI_MODE_STA);
        delay(150);
    }

    displayTextLine("Scanning...");
    int n = WiFi.scanNetworks(false, true); // include hidden SSIDs

    uint8_t selBssid[6] = {0};
    int selChannel = 0;
    String selSsid = "";
    bool haveTarget = false;

    std::vector<Option> opts;

    // Manual BSSID entry for hidden APs whose BSSID was grabbed elsewhere.
    opts.push_back({"Enter BSSID", [&]() {
                        String s = keyboard("", 17, "BSSID AA:BB:CC:DD:EE:FF");
                        s.trim();
                        if (s.length() < 11) return;
                        stringToMAC(s.c_str(), selBssid);
                        selChannel = 0;
                        selSsid = "";
                        for (int i = 0; i < n; i++) {
                            uint8_t b[6];
                            WiFi.BSSID(i, b);
                            if (macEq(b, selBssid)) {
                                selChannel = WiFi.channel(i);
                                selSsid = WiFi.SSID(i);
                                break;
                            }
                        }
                        haveTarget = true;
                    }});

    for (int i = 0; i < n; i++) {
        String ssid = WiFi.SSID(i);
        String disp = ssid.length() ? ssid : ("<hidden> " + WiFi.BSSIDstr(i));
        String label = disp + " (" + String(WiFi.RSSI(i)) + "|ch" + String(WiFi.channel(i)) + ")";
        opts.push_back({label, [&, i]() {
                            WiFi.BSSID(i, selBssid);
                            selChannel = WiFi.channel(i);
                            selSsid = WiFi.SSID(i);
                            haveTarget = true;
                        }});
    }

    opts.push_back({"Back", [&]() { haveTarget = false; }});

    loopOptions(opts, MENU_TYPE_SUBMENU, "RSSI Target");
    WiFi.scanDelete();

    if (haveTarget) rssi_tracker_run(selBssid, selChannel, selSsid);
}
