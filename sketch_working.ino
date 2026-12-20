#include <M5Unified.h>
#include <WiFi.h>

// ================== SETTINGS ==================
const char* WIFI_SSID = "__"; // WIFI NAME
const char* WIFI_PASS = "__"; // WIFI PASSWORD
const char* TZ_POSIX  = "MSK-3";   // POSIX timezone: "MSK-3" = Moscow, UTC+3

// Screen refresh: twice a day, at these local times
const int REFRESH_HOUR1 = 0;      // first refresh (HH:MM), just after midnight
const int REFRESH_MIN1  = 2;
const int REFRESH_HOUR2 = 12;     // second refresh (HH:MM)
const int REFRESH_MIN2  = 0;
// ==============================================

// Index order: tm_wday (0 = Sunday)
static const char* WDAY[7] = {"SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY",
                              "THURSDAY", "FRIDAY", "SATURDAY"};
static const char* MONTH[12] = {"JANUARY", "FEBRUARY", "MARCH", "APRIL",
                                "MAY", "JUNE", "JULY", "AUGUST",
                                "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};
static const char* WSH[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"}; // Monday first

// ---------- read RTC into struct tm ----------
static bool rtcToTm(struct tm* t) {
  m5::rtc_datetime_t dt;                   // the type lives in namespace m5
  if (!M5.Rtc.getDateTime(&dt)) return false;
  if (dt.date.year < 2020) return false;   // RTC not set yet
  t->tm_year = dt.date.year - 1900;
  t->tm_mon  = dt.date.month - 1;
  t->tm_mday = dt.date.date;
  t->tm_hour = dt.time.hours;
  t->tm_min  = dt.time.minutes;
  t->tm_sec  = dt.time.seconds;
  t->tm_isdst = 0;
  mktime(t);                              // fills tm_wday, tm_yday
  return true;
}

// ---------- write struct tm into RTC ----------
static void tmToRtc(const struct tm* t) {
  M5.Rtc.setDateTime(t);                   // M5Unified accepts struct tm directly
}

// ---------- one-time NTP sync (only when the RTC is not set) ----------
static bool syncNtp(struct tm* t) {
  if (WIFI_SSID[0] == '\0') return false;
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(200);
  }
  if (WiFi.status() != WL_CONNECTED) return false;
  configTzTime(TZ_POSIX, "pool.ntp.org", "time.nist.gov", "time.google.com");
  bool ok = getLocalTime(t, 10000);       // wait up to 10 s for correct time
  WiFi.disconnect(true, true);
  return ok;
}

// ---------- month grid ----------
static void drawCalendar(const struct tm& t) {
  auto d = &M5.Display;
  const int colW = 960 / 7;               // column width
  const int top  = 316;                   // top of the first week row
  const int rowH = (540 - top) / 6;       // row height

  // weekday of the 1st of the month (0 = Monday)
  struct tm f = t;
  f.tm_mday = 1;
  f.tm_hour = 12;
  mktime(&f);
  int lead = (f.tm_wday + 6) % 7;

  // days in month: "day 0" of the next month
  struct tm nxt = f;
  nxt.tm_mon++;
  nxt.tm_mday = 1;
  mktime(&nxt);
  nxt.tm_mday = 0;
  mktime(&nxt);
  int dim = nxt.tm_mday;

  // header MO..SU
  d->setTextDatum(textdatum_t::middle_center);
  d->setFont(&fonts::FreeSansBold12pt7b);
  for (int i = 0; i < 7; i++) {
    d->setTextColor(i >= 5 ? TFT_DARKGRAY : TFT_BLACK);
    d->drawString(WSH[i], i * colW + colW / 2, 298);
  }

  // days
  for (int day = 1; day <= dim; day++) {
    int idx = lead + day - 1;
    int cx  = (idx % 7) * colW + colW / 2;
    int cy  = top + (idx / 7) * rowH + rowH / 2;
    bool today   = (day == t.tm_mday);
    bool weekend = (idx % 7 >= 5);

    char b[4];
    snprintf(b, sizeof(b), "%d", day);

    if (today) {                           // today: filled badge
      d->fillRoundRect(cx - colW / 2 + 10, cy - rowH / 2 + 2,
                       colW - 20, rowH - 4, 10, TFT_BLACK);
      d->setTextColor(TFT_WHITE, TFT_BLACK);
      d->setFont(&fonts::FreeSansBold18pt7b);
    } else {
      d->setTextColor(weekend ? TFT_DARKGRAY : TFT_BLACK);
      d->setFont(&fonts::FreeSans18pt7b);
    }
    d->drawString(b, cx, cy);
  }
}

// ---------- small battery icon (drawn left of the percentage) ----------
static void drawBatteryIcon(int pct, int x, int y) {
  auto d = &M5.Display;
  const int w = 46, h = 22;
  d->drawRoundRect(x, y - h / 2, w, h, 3, TFT_BLACK);
  d->fillRect(x + w + 3, y - 5, 6, 10, TFT_BLACK);     // plus terminal
  int fw = (w - 4) * pct / 100;
  if (fw > 0) {
    d->fillRect(x + 2, y - h / 2 + 2, fw, h - 4, TFT_BLACK);
  }
}

// ---------- main screen ----------
static void drawScreen(const struct tm& t) {
  auto d = &M5.Display;
  d->clear(TFT_WHITE);
  d->setTextDatum(textdatum_t::middle_center);
  d->setTextColor(TFT_BLACK);

  // weekday
  d->setFont(&fonts::FreeSansBold18pt7b);
  d->drawString(WDAY[t.tm_wday], 480, 40);

  // day of month - huge digits, flanked by battery level and year
  d->setFont(&fonts::FreeSansBold24pt7b);
  d->setTextSize(4);                       // ~136 px tall digits
  char b[12];
  snprintf(b, sizeof(b), "%d", t.tm_mday);
  const int adv = 27;                      // approx. digit advance, 24pt font
  int dateW = (int)strlen(b) * adv * 4;
  int dateL = 480 - dateW / 2;             // left edge of the date
  int dateR = 480 + dateW / 2;             // right edge of the date
  d->drawString(b, 480, 150);
  d->setTextSize(1);

  // battery level - big, LEFT of the date
  int pct = M5.Power.getBatteryLevel();    // 0..100 %
  if (pct < 0)   pct = 0;
  if (pct > 100) pct = 100;
  snprintf(b, sizeof(b), "%d%%", pct);
  d->setTextSize(2);                       // ~68 px tall
  int pctW = ((int)strlen(b) - 1) * adv * 2 + 42 * 2;   // digits + '%'
  int grpW = 55 + 12 + pctW;               // icon + gap + number
  int leftZone = dateL - 24;               // free width on the left
  int gx = (leftZone - grpW) / 2;          // group centered in the left zone
  if (gx < 4) gx = 4;
  drawBatteryIcon(pct, gx, 150);
  d->setTextDatum(textdatum_t::middle_left);
  d->drawString(b, gx + 55 + 12, 150);
  d->setTextDatum(textdatum_t::middle_center);

  // year - big, RIGHT of the date
  snprintf(b, sizeof(b), "%d", t.tm_year + 1900);
  int yearW = (int)strlen(b) * adv * 2;
  int yearC = 930 - yearW / 2;             // right-aligned, 30 px from the edge
  d->drawString(b, yearC, 150);
  d->setTextSize(1);

  // month
  d->setFont(&fonts::FreeSansBold18pt7b);
  d->drawString(MONTH[t.tm_mon], 480, 250);

  drawCalendar(t);
  d->display();                             // push to the e-ink panel
}

// ---------- error screen: RTC not set ----------
static void drawNoTime() {
  auto d = &M5.Display;
  d->clear(TFT_WHITE);
  d->setTextDatum(textdatum_t::middle_center);
  d->setTextColor(TFT_BLACK);
  d->setFont(&fonts::FreeSans12pt7b);
  d->drawString("Time is not set.", 480, 220);
  d->drawString("Check the Wi-Fi network in range", 480, 270);
  d->drawString("and re-flash the device:", 480, 320);
  d->drawString("the date will be set via NTP.", 480, 370);
  d->display();
}

// ---------- deep sleep until the next scheduled refresh ----------
static void sleepUntilNextRefresh(const struct tm& t) {
  int32_t now = t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;
  int32_t r1  = REFRESH_HOUR1 * 3600 + REFRESH_MIN1 * 60;
  int32_t r2  = REFRESH_HOUR2 * 3600 + REFRESH_MIN2 * 60;
  uint32_t s1 = (r1 > now) ? (uint32_t)(r1 - now) : (uint32_t)(86400 - now + r1);
  uint32_t s2 = (r2 > now) ? (uint32_t)(r2 - now) : (uint32_t)(86400 - now + r2);
  uint32_t s  = (s1 < s2) ? s1 : s2;

  delay(3000);                             // let the e-ink update settle
  M5.Power.timerSleep(s);                  // deep sleep; wake -> setup() again
}

void setup() {
  M5.begin();
  auto d = &M5.Display;
  d->setRotation(1);                       // landscape 960 x 540
  d->setEpdMode(epd_mode_t::epd_quality);  // quality e-ink mode

  setenv("TZ", TZ_POSIX, 1);               // timezone for mktime/localtime
  tzset();

  struct tm t;
  bool haveTime = rtcToTm(&t);             // 1) take time from the RTC

  if (!haveTime && syncNtp(&t)) {          // 2) RTC empty -> sync once via NTP
    tmToRtc(&t);
    haveTime = true;
  }

  if (haveTime) {
    drawScreen(t);                         // calendar + big date, that is all
    sleepUntilNextRefresh(t);             // sleep until the next refresh
  } else {
    drawNoTime();
  }
}

void loop() {
  // Normally unreachable: the device sleeps in setup() and reboots on wake.
  struct tm t;
  if (rtcToTm(&t)) {
    drawScreen(t);
    sleepUntilNextRefresh(t);
  } else {
    drawNoTime();
  }
  delay(60000);
}