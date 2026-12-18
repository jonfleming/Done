#include <M5Unified.h>
#include <Preferences.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <esp_system.h>
#include <time.h>

Preferences prefs;

const char* TIME_ZONE = "PST8PDT,M3.2.0,M11.1.0";
const char* CONFIG_AP_SSID = "M5StickC-Setup";
String wifiSsid;
String wifiPassword;
bool configPortalActive = false;
bool portalSyncSucceeded = false;
DNSServer dnsServer;
WebServer configServer(80);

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

    if (wifiSsid.length() == 0) {
        Serial.println("[WIFI] No saved SSID. Skipping Wi-Fi time sync.");
        return false;
    }

    WiFi.mode(configPortalActive ? WIFI_AP_STA : WIFI_STA);
    WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
    Serial.printf("[WIFI] Connecting to saved network: %s\n", wifiSsid.c_str());

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
        delay(250);
        Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() != WL_CONNECTED) {
        Serial.printf("[WIFI] Connection failed. Status=%d\n", WiFi.status());
        WiFi.disconnect(false, false);
        WiFi.mode(configPortalActive ? WIFI_AP : WIFI_OFF);
        return false;
    }

    Serial.printf("[WIFI] Connected. IP=%s\n", WiFi.localIP().toString().c_str());
    configTzTime(TIME_ZONE, "pool.ntp.org", "time.nist.gov");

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

    WiFi.disconnect(false, false);
    WiFi.mode(configPortalActive ? WIFI_AP : WIFI_OFF);
    Serial.println("[WIFI] Wi-Fi disconnected.");
    return ok;
}

void sendConfigPage(const String& message = "") {
    String page =
        "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>M5StickC Wi-Fi setup</title><style>"
        "body{font:16px sans-serif;max-width:420px;margin:2em auto;padding:0 1em}"
        "input,button{box-sizing:border-box;font:inherit;width:100%;padding:.7em;margin:.4em 0}"
        "button{background:#1769aa;color:white;border:0}</style></head><body>"
        "<h1>Wi-Fi setup</h1><p>Enter the network used to get the current date and time.</p>";
    if (message.length() > 0) {
        page += "<p>" + message + "</p>";
    }
    page +=
        "<form method='post' action='/save'>"
        "<label>Network name (SSID)<input name='ssid' maxlength='32' required></label>"
        "<label>Wi-Fi password<input name='password' type='password' maxlength='63' "
        "autocomplete='new-password'></label>"
        "<button type='submit'>Save and test connection</button></form>"
        "<p>Leave the password empty for an open network.</p></body></html>";
    configServer.send(200, "text/html", page);
}

void handleConfigSave() {
    String newSsid = configServer.arg("ssid");
    String newPassword = configServer.arg("password");

    if (newSsid.length() == 0 || newSsid.length() > 32 ||
        newPassword.length() > 63 ||
        (newPassword.length() > 0 && newPassword.length() < 8)) {
        sendConfigPage("Invalid network name or password length. WPA passwords must be 8-63 characters.");
        return;
    }

    wifiSsid = newSsid;
    wifiPassword = newPassword;
    prefs.putString("wifiSsid", wifiSsid);
    prefs.putString("wifiPassword", wifiPassword);
    Serial.println("[WIFI] Saved Wi-Fi settings. Testing connection and NTP...");

    if (syncRtcFromWiFi()) {
        portalSyncSucceeded = true;
        sendConfigPage("Connected and time synchronized. You can close this page.");
    } else {
        sendConfigPage("Could not connect or synchronize time. Check the credentials and try again.");
    }
}

bool runConfigPortal() {
    char apPassword[8 + 1];
    snprintf(apPassword, sizeof(apPassword), "90130762");

    configPortalActive = true;
    portalSyncSucceeded = false;
    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP(CONFIG_AP_SSID, apPassword)) {
        Serial.println("[PORTAL] Failed to start setup access point.");
        configPortalActive = false;
        WiFi.mode(WIFI_OFF);
        return false;
    }

    IPAddress portalIp = WiFi.softAPIP();
    dnsServer.start(53, "*", portalIp);
    configServer.on("/", HTTP_GET, []() { sendConfigPage(); });
    configServer.on("/save", HTTP_POST, handleConfigSave);
    configServer.onNotFound([]() {
        configServer.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
        configServer.send(302, "text/plain", "");
    });
    configServer.begin();

    Serial.printf("[PORTAL] Setup AP started: %s, address %s\n",
                  CONFIG_AP_SSID, portalIp.toString().c_str());
    M5.Display.fillScreen(TFT_BLACK);
    M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);
    M5.Display.setTextSize(1);
    M5.Display.setCursor(5, 8);
    M5.Display.println("Wi-Fi setup");
    M5.Display.println("Connect to:");
    M5.Display.println(CONFIG_AP_SSID);
    M5.Display.printf("Password: %s\n", apPassword);
    M5.Display.printf("Open %s\n", portalIp.toString().c_str());
    M5.Display.println("to configure Wi-Fi");

    while (!portalSyncSucceeded) {
        dnsServer.processNextRequest();
        configServer.handleClient();
        delay(2);
    }

    configServer.stop();
    dnsServer.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    configPortalActive = false;
    Serial.println("[PORTAL] Setup portal closed.");
    return true;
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
    M5.update();
    bool forceConfigPortal = M5.BtnB.isPressed();

    Serial.println();
    Serial.println("[BOOT] Device starting...");
    m5::rtc_date_t bootDate;
    M5.Rtc.getDate(&bootDate);
    printRtcDate("RTC before Wi-Fi sync", bootDate);

    prefs.begin("ui-state", false);
    wifiSsid = prefs.getString("wifiSsid", "");
    wifiPassword = prefs.getString("wifiPassword", "");
    if (forceConfigPortal || !syncRtcFromWiFi()) {
        if (!runConfigPortal()) {
            Serial.println("[PORTAL] Setup portal unavailable. Continuing with the current RTC value.");
        }
    }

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