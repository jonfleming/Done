#include <M5Unified.h>
#include <Preferences.h>
#include <WiFi.h>
#include <time.h>

Preferences prefs;

const char* WIFI_SSID = "FLEMING_2";
const char* WIFI_PASSWORD = "90130762";
const long GMT_OFFSET_SEC = 0;
const int DAYLIGHT_OFFSET_SEC = 0;

static const int HISTORY_DAYS = 7;
bool history[HISTORY_DAYS] = {false};   // [0] = today, [1] = yesterday, ...
int viewOffset = 0;                     // 0 = today, 6 = six days ago
bool checked = false;
String todayKey;

void printRtcDate(const char* label, const m5::rtc_date_t& date) {
    Serial.printf("[RTC] %s: %04d-%02d-%02d\n", label, date.year, date.month, date.date);
}

void printHistoryState(const char* label) {
    Serial.printf("[HIST] %s | todayKey=%s | viewOffset=%d | states=", label, todayKey.c_str(), viewOffset);
    for (int i = 0; i < HISTORY_DAYS; ++i) {
        Serial.print(history[i] ? '1' : '0');
    }
    Serial.println();
}

String makeDateKey(const m5::rtc_date_t& date) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", date.year, date.month, date.date);
    return String(buf);
}

const char* getWeekdayShort(const m5::rtc_date_t& date) {
    static const char* kWeekdays[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

    struct tm t = {};
    t.tm_year = date.year - 1900;
    t.tm_mon = date.month - 1;
    t.tm_mday = date.date;
    t.tm_hour = 12;
    mktime(&t);

    if (t.tm_wday < 0 || t.tm_wday > 6) {
        return "???";
    }
    return kWeekdays[t.tm_wday];
}

bool parseDateKey(const String& key, m5::rtc_date_t* date) {
    int year, month, day;
    if (sscanf(key.c_str(), "%d-%d-%d", &year, &month, &day) != 3) {
        return false;
    }

    date->year = year;
    date->month = month;
    date->date = day;
    return true;
}

long toEpochDay(const m5::rtc_date_t& date) {
    struct tm t = {};
    t.tm_year = date.year - 1900;
    t.tm_mon = date.month - 1;
    t.tm_mday = date.date;
    t.tm_hour = 12;
    time_t raw = mktime(&t);
    return (long)(raw / 86400);
}

m5::rtc_date_t addDays(const m5::rtc_date_t& date, int days) {
    struct tm t = {};
    t.tm_year = date.year - 1900;
    t.tm_mon = date.month - 1;
    t.tm_mday = date.date + days;
    t.tm_hour = 12;
    mktime(&t);

    m5::rtc_date_t result;
    result.year = t.tm_year + 1900;
    result.month = t.tm_mon + 1;
    result.date = t.tm_mday;
    return result;
}

void saveHistory() {
    prefs.putString("today", todayKey);
    for (int i = 0; i < HISTORY_DAYS; ++i) {
        String key = "day" + String(i);
        prefs.putBool(key.c_str(), history[i]);
    }
}

void clearHistory() {
    for (int i = 0; i < HISTORY_DAYS; ++i) {
        history[i] = false;
    }
}

void syncHistoryToToday() {
    m5::rtc_date_t currentDate;
    M5.Rtc.getDate(&currentDate);
    String currentKey = makeDateKey(currentDate);

    printRtcDate("syncHistoryToToday current RTC", currentDate);
    Serial.printf("[HIST] stored todayKey before sync: %s\n", todayKey.c_str());

    if (todayKey.length() == 0) {
        Serial.println("[HIST] No stored todayKey found. Initializing with current RTC date.");
        todayKey = currentKey;
        viewOffset = 0;
        saveHistory();
        printHistoryState("after init");
        return;
    }

    if (todayKey == currentKey) {
        if (viewOffset < 0 || viewOffset >= HISTORY_DAYS) {
            Serial.println("[HIST] viewOffset out of range. Resetting to today.");
            viewOffset = 0;
        }
        printHistoryState("already on today");
        return;
    }

    m5::rtc_date_t previousDate;
    if (!parseDateKey(todayKey, &previousDate)) {
        Serial.printf("[HIST] Could not parse stored todayKey: %s. Clearing history.\n", todayKey.c_str());
        clearHistory();
        todayKey = currentKey;
        viewOffset = 0;
        saveHistory();
        printHistoryState("after invalid stored date reset");
        return;
    }

    printRtcDate("parsed stored todayKey", previousDate);
    int diff = (int)(toEpochDay(currentDate) - toEpochDay(previousDate));
    Serial.printf("[HIST] Day difference between RTC and stored date: %d\n", diff);

    if (diff <= 0 || diff >= HISTORY_DAYS) {
        Serial.println("[HIST] Difference is out of range. Clearing history and jumping to today.");
        clearHistory();
        todayKey = currentKey;
        viewOffset = 0;
        saveHistory();
        printHistoryState("after diff reset");
        return;
    }

    for (int i = HISTORY_DAYS - 1; i >= diff; --i) {
        history[i] = history[i - diff];
    }
    for (int i = 0; i < diff; ++i) {
        history[i] = false;
    }

    todayKey = currentKey;
    viewOffset = 0;
    saveHistory();
    printHistoryState("after roll forward");
}

void loadHistory() {
    Serial.println("[BOOT] Loading history from Preferences...");
    todayKey = prefs.getString("today", "");
    Serial.printf("[BOOT] prefs todayKey: %s\n", todayKey.c_str());
    for (int i = 0; i < HISTORY_DAYS; ++i) {
        String key = "day" + String(i);
        history[i] = prefs.getBool(key.c_str(), false);
    }
    viewOffset = 0;
    printHistoryState("after prefs load");
    syncHistoryToToday();
}

bool syncRtcFromWiFi() {
    Serial.println("[WIFI] Starting RTC sync over Wi-Fi...");

    if (strcmp(WIFI_SSID, "YOUR_WIFI_NAME") == 0 || strlen(WIFI_SSID) == 0) {
        Serial.println("[WIFI] SSID not configured. Skipping Wi-Fi time sync.");
        return false;
    }

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.printf("[WIFI] Connecting to SSID: %s\n", WIFI_SSID);

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
        delay(250);
        Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() != WL_CONNECTED) {
        Serial.printf("[WIFI] Connection failed. Status=%d\n", WiFi.status());
        WiFi.disconnect(true, true);
        WiFi.mode(WIFI_OFF);
        return false;
    }

    Serial.printf("[WIFI] Connected. IP=%s\n", WiFi.localIP().toString().c_str());
    configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, "pool.ntp.org", "time.nist.gov");

    struct tm timeinfo;
    bool ok = getLocalTime(&timeinfo, 10000);
    if (ok) {
        m5::rtc_date_t date;
        m5::rtc_time_t clock;

        date.year = timeinfo.tm_year + 1900;
        date.month = timeinfo.tm_mon + 1;
        date.date = timeinfo.tm_mday;

        clock.hours = timeinfo.tm_hour;
        clock.minutes = timeinfo.tm_min;
        clock.seconds = timeinfo.tm_sec;

        M5.Rtc.setDate(&date);
        M5.Rtc.setTime(&clock);

        printRtcDate("RTC updated from NTP", date);
        Serial.printf("[RTC] Time set to %02d:%02d:%02d\n", clock.hours, clock.minutes, clock.seconds);
    } else {
        Serial.println("[WIFI] NTP request failed. RTC was not updated.");
    }

    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    Serial.println("[WIFI] Wi-Fi disconnected.");
    return ok;
}

void drawUI() {
    syncHistoryToToday();

    auto lcd = &M5.Display;
    lcd->fillScreen(TFT_BLACK);

    m5::rtc_date_t today;
    m5::rtc_time_t now;
    M5.Rtc.getDate(&today);
    M5.Rtc.getTime(&now);

    m5::rtc_date_t shownDate = addDays(today, -viewOffset);
    checked = history[viewOffset];

    lcd->setTextColor(TFT_WHITE, TFT_BLACK);
    lcd->setTextSize(2);
    lcd->setCursor(10, 10);

    char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %s", shownDate.year, shownDate.month, shownDate.date, getWeekdayShort(shownDate));
    lcd->print(buf);

    lcd->setTextSize(1);
    lcd->setCursor(10, 35);
    if (viewOffset == 0) {
        lcd->print("Today");
    } else {
        lcd->printf("%d day%s ago", viewOffset, viewOffset == 1 ? "" : "s");
    }

    uint16_t color = checked ? TFT_GREEN : TFT_RED;
    lcd->fillCircle(40, 80, 15, color);

    lcd->setTextSize(1);
    lcd->setCursor(70, 75);
    lcd->print(checked ? "ON" : "OFF");

    lcd->setCursor(10, 110);
    lcd->print("A:Toggle  B:<  PWR:>");
}

void setup() {
    auto cfg = M5.config();
    M5.begin(cfg);
    M5.Display.setRotation(1);
    M5.Rtc.begin();
    Serial.begin(115200);
    delay(300);

    Serial.println();
    Serial.println("[BOOT] Device starting...");
    m5::rtc_date_t bootDate;
    M5.Rtc.getDate(&bootDate);
    printRtcDate("RTC before Wi-Fi sync", bootDate);

    prefs.begin("ui-state", false);
    syncRtcFromWiFi();

    M5.Rtc.getDate(&bootDate);
    printRtcDate("RTC after Wi-Fi sync", bootDate);

    loadHistory();
    drawUI();
}

void loop() {
    M5.update();
    syncHistoryToToday();

    if (M5.BtnA.wasPressed()) {
        history[viewOffset] = !history[viewOffset];
        checked = history[viewOffset];
        saveHistory();
        drawUI();
    }

    if (M5.BtnB.wasPressed()) {
        if (viewOffset < HISTORY_DAYS - 1) {
            viewOffset++;
            drawUI();
        }
    }

    if (M5.BtnPWR.wasPressed()) {
        if (viewOffset > 0) {
            viewOffset--;
            drawUI();
        }
    }
}