#include <SPI.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_system.h>
#include <time.h>
#include "cn_font.h"

TFT_eSPI tft = TFT_eSPI();

// ========== 界面配色 ==========
#define UI_RGB(r, g, b) ((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))
const uint16_t UI_HEADER = UI_RGB(10, 30, 44);     // 标题栏底色
const uint16_t UI_ACCENT = UI_RGB(0, 170, 220);    // 分隔线
const uint16_t UI_TITLE  = UI_RGB(0, 220, 255);    // 标题文字
const uint16_t UI_GRID   = UI_RGB(34, 68, 86);     // 面板网格线
const uint16_t UI_CARD   = UI_RGB(20, 28, 38);     // 卡片底色
const uint16_t UI_SELECT = UI_RGB(22, 62, 82);     // 选中项底色
const uint16_t UI_LABEL  = UI_RGB(150, 175, 190);  // 次要标签
const uint16_t UI_VALUE  = UI_RGB(90, 230, 160);   // 数值/强调绿色
const uint16_t UI_TEMP   = UI_RGB(255, 210, 70);   // 温度/晴天黄色
const uint16_t UI_RAIN   = UI_RGB(120, 205, 255);  // 雨天蓝色
const uint16_t UI_SNOW   = UI_RGB(200, 235, 255);  // 雪天浅蓝白
const uint16_t UI_WARN   = UI_RGB(255, 165, 80);   // 雷雨橙色
const uint16_t UI_DUST   = UI_RGB(205, 180, 140);  // 雾霾沙尘
Preferences preferences;
WiFiServer server(80);  // 使用WiFiServer代替WebServer

// WiFi配置（从Preferences读取）
String wifiSsid = "";
String wifiPassword = "";

// 按钮
#define BTN_UP    32   // K1：菜单下移 / 游戏右移
#define BTN_DOWN  33   // K2：菜单上移 / 游戏左移
#define BTN_OK    34
#define BTN_BACK  35
#define TFT_BLK   22
#define LED_PIN   2    // 板载LED
#define LED_OFF_DELAY 300000  // 5分钟 = 300000毫秒

const int btnPins[] = {BTN_UP, BTN_DOWN, BTN_OK, BTN_BACK};
unsigned long bootTime = 0;
bool ledOff = false;
bool ledManualControl = false;  // 用户是否手动控制过LED

// 菜单状态
enum AppState {
  STATE_MENU,
  STATE_WEATHER,
  STATE_WIFI_INFO,
  STATE_AP_CONFIG,
  STATE_CITY_HOTSPOT, // 城市选择热点模式
  STATE_GAME          // 俄罗斯方块小游戏
};

AppState currentState = STATE_MENU;
int menuIndex = 0;
const int menuCount = 4;

// 可选城市列表
const char* allCities[] = {
  "长沙","武汉","郑州","合肥","南昌","太原",
  "上海","南京","杭州","福州","济南",
  "苏州","无锡","常州","宁波","温州","厦门","青岛",
  "广州","深圳","珠海","汕头","佛山","韶关","湛江",
  "肇庆","江门","茂名","惠州","梅州","汕尾","河源",
  "阳江","清远","东莞","中山","潮州","揭阳","云浮",
  "南宁","柳州","桂林","梧州","北海","防城港","钦州",
  "贵港","玉林","百色","贺州","河池","来宾","崇左",
  "海口","三亚","儋州","邵东",
  "十堰","宜昌","襄阳","荆州","黄冈","恩施",
  "株洲","湘潭","衡阳","邵阳","岳阳","常德","张家界",
  "益阳","郴州","永州","怀化","娄底",
  "开封","洛阳","平顶山","安阳","新乡","焦作","许昌",
  "南阳","商丘","信阳","周口","驻马店"
};
const int allCitiesCount = sizeof(allCities) / sizeof(allCities[0]);

// 默认城市（首次使用或配置缺失时）
const char* defaultCities[] = {"长沙", "邵东", "深圳", "桂林", "武汉", "上海", "广州", "海口"};
const int MAX_CITIES = 8;

// 用户选择的城市（最多8个）
String userCities[MAX_CITIES] = {"长沙", "邵东", "深圳", "桂林", "武汉", "上海", "广州", "海口"};
int cityCount = MAX_CITIES;
int currentCity = 0;

struct WeatherData {
  String weather;
  String temperature;
  String humidity;
  String windDir;
  String windPower;
  bool valid;
};

WeatherData weatherCache[MAX_CITIES];
unsigned long lastRefresh = 0;
const unsigned long REFRESH_INTERVAL = 600000;  // 10分钟自动刷新
int weatherRefreshDone = -1;                    // -1 表示空闲，否则为本轮已刷新的城市数
int weatherRefreshStart = 0;                    // 本轮刷新起始城市下标
bool weatherDirty = true;                       // 城市列表变化后需立即刷新

// WiFi断线重连
unsigned long lastWifiReconnectAttempt = 0;
const unsigned long WIFI_RECONNECT_INTERVAL = 15000;

// 时间刷新
unsigned long lastTimeRefresh = 0;
const unsigned long TIME_REFRESH_INTERVAL = 1000;
unsigned long lastWifiRefresh = 0;
const unsigned long WIFI_REFRESH_INTERVAL = 1000;

// NTP
const char* ntpServer = "ntp.aliyun.com";
const long gmtOffset_sec = 8 * 3600;
const int daylightOffset_sec = 0;

// 背光控制
unsigned long lastActivityTime = 0;
const unsigned long DIM_TIMEOUT = 180000;  // 3分钟
const int BRIGHTNESS_HIGH = 255;
const int BRIGHTNESS_LOW = 30;
bool isDimmed = false;

// 菜单项
const char* menuItems[] = {"天气", "WiFi信息", "WiFi配网", "俄罗斯方块"};

// 游戏按键消抖 / 连发状态（结构体放在首个函数之前，供 Arduino 自动生成函数原型使用）
struct GameKey {
  bool stable;
  bool candidate;
  unsigned long candidateAt;
  bool prev;
  unsigned long nextRepeat;
};

// ========== 中文16x16绘制（支持缩放） ==========
void drawCN(int x, int y, const char* str, uint16_t fg, uint16_t bg, int scale = 1) {
  while (*str) {
    uint8_t c = *str;
    if (c < 0x80) {
      // ASCII 字符只有 8px 高：按所在行高垂直居中，避免与 16px 汉字顶部对齐
      tft.setTextColor(fg, bg);
      tft.setTextSize(1);
      tft.drawChar(x, y + (16 * scale - 8) / 2, c, fg, bg, 1);
      x += 8 * scale;
      str++;
    } else {
      uint16_t unicode;
      if ((c & 0xE0) == 0xC0) {
        unicode = ((c & 0x1F) << 6) | (str[1] & 0x3F);
        str += 2;
      } else if ((c & 0xF0) == 0xE0) {
        unicode = ((c & 0x0F) << 12) | ((str[1] & 0x3F) << 6) | (str[2] & 0x3F);
        str += 3;
      } else { str++; continue; }

      int idx = -1;
      for (int i = 0; ; i++) {
        uint16_t val = pgm_read_word(&cn_font_chars[i]);
        if (val == 0) break;
        if (val == unicode) { idx = i; break; }
      }

      if (idx >= 0) {
        for (int row = 0; row < 16; row++) {
          uint8_t byte1 = pgm_read_byte(&cn_font_data[idx][row * 2]);
          uint8_t byte2 = pgm_read_byte(&cn_font_data[idx][row * 2 + 1]);
          for (int col = 0; col < 8; col++) {
            if (byte1 & (0x80 >> col)) {
              tft.fillRect(x + col * scale, y + row * scale, scale, scale, fg);
            }
          }
          for (int col = 0; col < 8; col++) {
            if (byte2 & (0x80 >> col)) {
              tft.fillRect(x + (col + 8) * scale, y + row * scale, scale, scale, fg);
            }
          }
        }
      }
      x += 16 * scale;
    }
  }
}

// ========== WiFi配置管理 ==========
void loadWifiConfig() {
  preferences.begin("wifi-config", true);
  wifiSsid = preferences.getString("ssid", "");
  wifiPassword = preferences.getString("password", "");
  preferences.end();

  // 未配置时保持为空，由 setup() 引导进入 AP 配网
  Serial.println("Loaded: SSID=" + (wifiSsid.length() > 0 ? wifiSsid : String("(none)")));
}

void saveWifiConfig(String ssid, String pass) {
  preferences.begin("wifi-config", false);
  preferences.putString("ssid", ssid);
  preferences.putString("password", pass);
  preferences.end();
  Serial.println("Saved: SSID=" + ssid);
}

void clearWifiConfig() {
  preferences.begin("wifi-config", false);
  preferences.clear();
  preferences.end();
  Serial.println("Config cleared");
}

// ========== 城市配置管理 ==========
void loadCityConfig() {
  preferences.begin("city-config", true);
  cityCount = preferences.getInt("count", MAX_CITIES);
  if (cityCount < 1 || cityCount > MAX_CITIES) cityCount = MAX_CITIES;
  for (int i = 0; i < cityCount; i++) {
    String key = "city" + String(i);
    userCities[i] = preferences.getString(key.c_str(), "");
    if (userCities[i].length() == 0) {
      userCities[i] = defaultCities[i];
    }
  }
  preferences.end();
  Serial.println("[City] Loaded " + String(cityCount) + " cities");
}

void saveCityConfig() {
  preferences.begin("city-config", false);
  preferences.putInt("count", cityCount);
  for (int i = 0; i < cityCount && i < MAX_CITIES; i++) {
    String key = "city" + String(i);
    preferences.putString(key.c_str(), userCities[i]);
  }
  preferences.end();
  Serial.println("[City] Saved " + String(cityCount) + " cities");
}

// ========== 通用工具 ==========
String htmlEscape(const String &s) {
  String out;
  out.reserve(s.length() + 16);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += c; break;
    }
  }
  return out;
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void urlDecode(String &str) {
  String out;
  out.reserve(str.length());
  for (size_t i = 0; i < str.length(); i++) {
    char c = str[i];
    if (c == '+') {
      out += ' ';
    } else if (c == '%' && i + 2 < str.length()) {
      int hi = hexValue(str[i + 1]);
      int lo = hexValue(str[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out += (char)((hi << 4) | lo);
        i += 2;
        continue;
      }
      out += c;
    } else {
      out += c;
    }
  }
  str = out;
}

String urlEncode(const String &str) {
  static const char *hex = "0123456789ABCDEF";
  String out;
  out.reserve(str.length() * 3);
  for (size_t i = 0; i < str.length(); i++) {
    unsigned char c = (unsigned char)str[i];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 0x0F];
    }
  }
  return out;
}

String getFormField(const String &body, const String &key) {
  int start = 0;
  while (start <= (int)body.length()) {
    int end = body.indexOf('&', start);
    if (end < 0) end = body.length();
    int eq = body.indexOf('=', start);
    if (eq >= 0 && eq < end) {
      if (body.substring(start, eq) == key) {
        return body.substring(eq + 1, end);
      }
    }
    if (end >= (int)body.length()) break;
    start = end + 1;
  }
  return "";
}

int utf8CharCount(const String &str) {
  int count = 0;
  for (size_t i = 0; i < str.length(); i++) {
    if (((uint8_t)str[i] & 0xC0) != 0x80) count++;
  }
  return count;
}

String utf8Truncate(const String &str, int maxChars) {
  int count = 0;
  for (size_t i = 0; i < str.length(); i++) {
    if (((uint8_t)str[i] & 0xC0) != 0x80) {
      if (count == maxChars) return str.substring(0, i);
      count++;
    }
  }
  return str;
}

// 计算 drawCN 绘制宽度：ASCII 按 8*scale，中文按 16*scale
int textWidthCN(const char *str, int scale = 1) {
  int w = 0;
  while (*str) {
    uint8_t c = (uint8_t)*str;
    if (c < 0x80) {
      w += 8 * scale;
      str++;
    } else if ((c & 0xE0) == 0xC0) {
      w += 16 * scale;
      str += 2;
    } else if ((c & 0xF0) == 0xE0) {
      w += 16 * scale;
      str += 3;
    } else {
      str++;
    }
  }
  return w;
}

void drawCenteredCN(int y, const char *str, uint16_t fg, uint16_t bg, int scale = 1) {
  int x = (160 - textWidthCN(str, scale)) / 2;
  if (x < 0) x = 0;
  drawCN(x, y, str, fg, bg, scale);
}

// 统一页面标题栏（高度 24px + 底部强调线）
void drawPageHeader(const char *title) {
  tft.fillRect(0, 0, 160, 24, UI_HEADER);
  tft.drawFastHLine(0, 24, 160, UI_ACCENT);
  drawCenteredCN(4, title, UI_TITLE, UI_HEADER, 1);
}

// 底部小字提示（ASCII，默认字体）
void drawFooterText(const String &text) {
  tft.setTextColor(UI_LABEL, TFT_BLACK);
  tft.setTextSize(1);
  int x = (160 - (int)text.length() * 6) / 2;
  if (x < 0) x = 0;
  tft.setCursor(x, 120);
  tft.print(text);
}

// 网址胶囊条（12px 高，底部留给操作提示）
void drawUrlPill(const String &url, int y) {
  int textW = url.length() * 6;
  int w = textW + 12;
  if (w > 158) w = 158;
  int x = (160 - w) / 2;
  int textX = (160 - textW) / 2;
  if (textX < 3) textX = 3;
  tft.fillRoundRect(x, y, w, 12, 3, UI_CARD);
  tft.drawRoundRect(x, y, w, 12, 3, UI_ACCENT);
  tft.setTextColor(UI_TEMP, UI_CARD);
  tft.setTextSize(1);
  tft.setCursor(textX, y + 2);
  tft.print(url);
}

// 温度保留整数显示，让不同城市字号统一
String formatTemperature(const String &raw) {
  if (raw.length() == 0) return raw;
  float v = raw.toFloat();
  if (isnan(v)) return raw;
  return String((int)roundf(v));
}

// 按像素宽度截断文本（UTF-8 安全）
String clipTextCN(const String &s, int maxWidth, int scale = 1) {
  String out = "";
  int w = 0;
  for (size_t i = 0; i < s.length();) {
    uint8_t c = (uint8_t)s[i];
    size_t len = 1;
    int cw = 8 * scale;
    if (c >= 0x80) {
      if ((c & 0xE0) == 0xC0) { len = 2; cw = 16 * scale; }
      else if ((c & 0xF0) == 0xE0) { len = 3; cw = 16 * scale; }
      else { i++; continue; }
    }
    if (i + len > s.length() || w + cw > maxWidth) break;
    out += s.substring(i, i + len);
    w += cw;
    i += len;
  }
  return out;
}

// 16px 高数值文本宽度（ASCII 用 2 倍默认字体 12px，中文 16px）
int valueWidth16(const String &s) {
  int w = 0;
  for (size_t i = 0; i < s.length();) {
    uint8_t c = (uint8_t)s[i];
    if (c < 0x80) { w += 12; i++; }
    else if ((c & 0xE0) == 0xC0) { w += 16; i += 2; }
    else if ((c & 0xF0) == 0xE0) { w += 16; i += 3; }
    else i++;
  }
  return w;
}

String clipValue16(const String &s, int maxWidth) {
  String out = "";
  int w = 0;
  for (size_t i = 0; i < s.length();) {
    uint8_t c = (uint8_t)s[i];
    size_t len = 1;
    int cw = 12;
    if (c >= 0x80) {
      if ((c & 0xE0) == 0xC0) { len = 2; cw = 16; }
      else if ((c & 0xF0) == 0xE0) { len = 3; cw = 16; }
      else { i++; continue; }
    }
    if (i + len > s.length() || w + cw > maxWidth) break;
    out += s.substring(i, i + len);
    w += cw;
    i += len;
  }
  return out;
}

// 绘制 16px 高混合文本：ASCII 用 2 倍默认字体，中文用 1 倍点阵字库
void drawValue16(int x, int y, const String &s, uint16_t fg, uint16_t bg) {
  for (size_t i = 0; i < s.length();) {
    uint8_t c = (uint8_t)s[i];
    if (c < 0x80) {
      tft.drawChar(x, y, c, fg, bg, 2);
      x += 12;
      i++;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < s.length()) {
      String ch = s.substring(i, i + 2);
      drawCN(x, y, ch.c_str(), fg, bg, 1);
      x += 16;
      i += 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < s.length()) {
      String ch = s.substring(i, i + 3);
      drawCN(x, y, ch.c_str(), fg, bg, 1);
      x += 16;
      i += 3;
    } else {
      i++;
    }
  }
}

// 天气描述按类型着色，方便一眼分辨晴雨雪雾
uint16_t weatherTextColor(const String &w) {
  if (w.indexOf("雷") >= 0) return UI_WARN;
  if (w.indexOf("雨") >= 0) return UI_RAIN;
  if (w.indexOf("雪") >= 0 || w.indexOf("冰") >= 0 || w.indexOf("雹") >= 0) return UI_SNOW;
  if (w.indexOf("晴") >= 0) return UI_TEMP;
  if (w.indexOf("雾") >= 0 || w.indexOf("霾") >= 0 || w.indexOf("霭") >= 0 ||
      w.indexOf("尘") >= 0 || w.indexOf("沙") >= 0) return UI_DUST;
  return TFT_WHITE;
}

// 圆角卡片底框
void drawCardFrame(int x, int y, int w, int h,
                   uint16_t bg = UI_CARD, uint16_t border = UI_GRID, int radius = 5) {
  tft.fillRoundRect(x, y, w, h, radius, bg);
  tft.drawRoundRect(x, y, w, h, radius, border);
}

// 底部操作提示（16px 高，放在 y=112 刚好贴到底部）
void drawFooterHint(const char *text) {
  drawCenteredCN(112, text, UI_LABEL, TFT_BLACK, 1);
}

bool hasNonAscii(const String &s) {
  for (size_t i = 0; i < s.length(); i++) {
    if ((uint8_t)s[i] >= 0x80) return true;
  }
  return false;
}

// 默认字体（ASCII 6px 宽）截断，超长时末尾显示 ".."
String fitAsciiText(const String &s, int maxChars) {
  if ((int)s.length() <= maxChars) return s;
  if (maxChars <= 2) return s.substring(0, maxChars);
  return s.substring(0, maxChars - 2) + "..";
}

// 点阵字体（ASCII 8px、汉字 16px）按宽度截断，超长时末尾显示 ".."
String fitCNText(const String &s, int maxWidth) {
  String clipped = clipTextCN(s, maxWidth, 1);
  if (clipped.length() == s.length()) return s;
  if (maxWidth >= 24) {
    String base = clipTextCN(s, maxWidth - 16, 1);
    if (base.length() > 0) return base + "..";
  }
  return clipped;
}

// 在卡片的 16px 行内绘制值：纯 ASCII 用默认字体，含中文用点阵字库
void drawCardValue(int x, int rowY, const String &value, int maxWidth,
                   uint16_t color = UI_VALUE, uint16_t bg = UI_CARD) {
  if (hasNonAscii(value)) {
    String show = fitCNText(value, maxWidth);
    drawCN(x, rowY, show.c_str(), color, bg, 1);
  } else {
    String show = fitAsciiText(value, maxWidth / 6);
    tft.setTextColor(color, bg);
    tft.setTextSize(1);
    tft.setCursor(x, rowY + 4);
    tft.print(show);
  }
}

// 在 16px 高的行内水平居中绘制文本（启动页 SSID 等）
void drawCenteredValue(int rowY, const String &value, uint16_t fg, uint16_t bg) {
  if (hasNonAscii(value)) {
    String show = fitCNText(value, 144);
    int x = (160 - textWidthCN(show.c_str(), 1)) / 2;
    if (x < 0) x = 0;
    drawCN(x, rowY, show.c_str(), fg, bg, 1);
  } else {
    String show = fitAsciiText(value, 24);
    tft.setTextColor(fg, bg);
    tft.setTextSize(1);
    int x = (160 - (int)show.length() * 6) / 2;
    if (x < 0) x = 0;
    tft.setCursor(x, rowY + 4);
    tft.print(show);
  }
}

// 启动/连接状态页：统一标题栏 + 居中大号状态 + SSID
void drawBootStatus(const char *status, uint16_t color, const String &sub) {
  tft.fillScreen(TFT_BLACK);
  drawPageHeader("天气屏");
  drawCenteredCN(44, status, color, TFT_BLACK, 2);
  if (sub.length() > 0) drawCenteredValue(88, sub, TFT_WHITE, TFT_BLACK);
}

void sendHttp(WiFiClient &client, const String &html, const String &status = "200 OK") {
  client.println("HTTP/1.1 " + status);
  client.println("Content-type:text/html; charset=utf-8");
  client.println("Connection:close");
  client.println();
  client.print(html);
}

// ========== AP配网网页 ==========
String scanNetworksHtml() {
  String html = "<option value=''>-- 选择网络 --</option>";
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    String raw = WiFi.SSID(i);
    if (raw.length() == 0) continue;
    String esc = htmlEscape(raw);
    html += "<option value='" + esc + "'>" + esc + " (" + String(WiFi.RSSI(i)) + "dBm)</option>";
  }
  html += "<option value='__manual__'>手动输入...</option>";
  return html;
}

String buildCitySelects() {
  String html = "";
  for (int i = 0; i < cityCount && i < MAX_CITIES; i++) {
    html += "<label>城市" + String(i + 1) + ":</label><select name='city" + String(i) + "'>";
    for (int j = 0; j < allCitiesCount; j++) {
      String c = String(allCities[j]);
      html += "<option value='" + htmlEscape(c) + "'";
      if (userCities[i] == c) html += " selected";
      html += ">" + htmlEscape(c) + "</option>";
    }
    html += "</select>";
  }
  return html;
}

String buildMainPage() {
  String networks = scanNetworksHtml();
  String citySelects = buildCitySelects();
  String html = R"HTML(<!DOCTYPE html>
<html>
<head>
<meta charset='UTF-8'>
<meta name='viewport' content='width=device-width, initial-scale=1'>
<title>ESP32 配置</title>
<style>
body{font-family:Arial;margin:20px;background:#f0f0f0}
.container{max-width:400px;margin:0 auto;background:white;padding:20px;border-radius:10px;box-shadow:0 2px 10px rgba(0,0,0,0.1)}
h2{color:#333;text-align:center;border-bottom:2px solid #4CAF50;padding-bottom:10px}
.section{margin:15px 0;padding:10px;background:#f9f9f9;border-radius:5px}
label{display:block;margin:8px 0 3px;font-weight:bold;font-size:14px}
select,input{width:100%;padding:8px;border:1px solid #ddd;border-radius:5px;box-sizing:border-box;font-size:14px;margin-bottom:5px}
select{background:white}
button{width:100%;padding:12px;background:#4CAF50;color:white;border:none;border-radius:5px;font-size:16px;cursor:pointer;margin-top:15px}
button:hover{background:#45a049}
.btn-danger{background:#f44336;margin-top:10px}
.btn-danger:hover{background:#d32f2f}
.info{background:#e3f2fd;padding:8px;border-radius:5px;margin:8px 0;font-size:13px}
h3{color:#666;margin:5px 0}
</style>
</head>
<body>
<div class='container'>
<h2>ESP32 配置</h2>
<div class='info'>IP: )HTML" + WiFi.softAPIP().toString() + R"HTML(</div>
<form action='/save' method='POST'>
<div class='section'>
<h3>WiFi设置</h3>
<label>WiFi网络:</label>
<select name='ssid' id='ssid' onchange='document.getElementById("manual_ssid").style.display=(this.value==="__manual__")?"block":"none"'>
)HTML" + networks + R"HTML(</select>
<label>或手动输入WiFi名称:</label>
<input type='text' id='manual_ssid' name='manual_ssid' placeholder='WiFi名称' style='display:none'>
<label>密码:</label>
<input type='password' name='password' placeholder='WiFi密码'>
</div>
<div class='section'>
<h3>城市设置</h3>
)HTML" + citySelects + R"HTML(
</div>
<button type='submit'>保存并重启</button>
</form>
<form action='/clear' method='POST'>
<button type='submit' class='btn-danger'>清除WiFi配置</button>
</form>
</div>
</body>
</html>
)HTML";
  return html;
}

String buildCitiesPage() {
  String citySelects = buildCitySelects();
  String html = R"HTML(<!DOCTYPE html>
<html>
<head>
<meta charset='UTF-8'>
<meta name='viewport' content='width=device-width, initial-scale=1'>
<title>城市设置</title>
<style>
body{font-family:Arial;margin:20px;background:#f0f0f0}
.container{max-width:400px;margin:0 auto;background:white;padding:20px;border-radius:10px;box-shadow:0 2px 10px rgba(0,0,0,0.1)}
h2{color:#333;text-align:center;border-bottom:2px solid #4CAF50;padding-bottom:10px}
label{display:block;margin:8px 0 3px;font-weight:bold;font-size:14px}
select{width:100%;padding:8px;border:1px solid #ddd;border-radius:5px;box-sizing:border-box;font-size:14px;margin-bottom:5px;background:white}
button{width:100%;padding:12px;background:#4CAF50;color:white;border:none;border-radius:5px;font-size:16px;cursor:pointer;margin-top:15px}
button:hover{background:#45a049}
.tip{background:#e3f2fd;padding:8px;border-radius:5px;margin:10px 0;font-size:13px;color:#333}
</style>
</head>
<body>
<div class='container'>
<h2>城市设置</h2>
<div class='tip'>保存后请在设备上按 K4 返回天气页面</div>
<form action='/save-cities' method='POST'>
)HTML" + citySelects + R"HTML(
<button type='submit'>保存</button>
</form>
</div>
</body>
</html>
)HTML";
  return html;
}

bool applyCityFields(const String &body) {
  bool changed = false;
  for (int i = 0; i < cityCount && i < MAX_CITIES; i++) {
    String raw = getFormField(body, "city" + String(i));
    if (raw.length() == 0) continue;
    urlDecode(raw);
    raw.trim();
    if (raw.length() > 0 && userCities[i] != raw) {
      userCities[i] = raw;
      changed = true;
    }
  }
  if (changed) saveCityConfig();
  return changed;
}

void invalidateWeatherCache() {
  for (int i = 0; i < MAX_CITIES; i++) {
    weatherCache[i].valid = false;
    weatherCache[i].weather = "";
    weatherCache[i].temperature = "";
    weatherCache[i].humidity = "";
    weatherCache[i].windDir = "";
    weatherCache[i].windPower = "";
  }
  weatherRefreshDone = -1;
  weatherDirty = true;
  lastRefresh = 0;
  currentCity = 0;
}

void handleClient() {
  WiFiClient client = server.available();
  if (!client) return;

  Serial.println("New client connected");

  String request = "";
  String body = "";
  bool isBody = false;
  int contentLength = 0;

  unsigned long timeout = millis();
  while (client.connected() && millis() - timeout < 10000) {
    if (client.available()) {
      char c = client.read();
      timeout = millis();

      if (!isBody) {
        request += c;
        if (request.endsWith("\r\n\r\n")) {
          int clIdx = request.indexOf("Content-Length:");
          if (clIdx < 0) clIdx = request.indexOf("content-length:");
          if (clIdx >= 0) {
            int start = request.indexOf(':', clIdx) + 1;
            int end = request.indexOf("\r\n", start);
            contentLength = request.substring(start, end).toInt();
          }
          isBody = true;
          if (contentLength <= 0) break;
        }
      } else {
        body += c;
        if ((int)body.length() >= contentLength) break;
      }
    }
  }

  // 解析请求路径（精确匹配，避免 /save 误匹配 /save-cities）
  String path = "";
  int sp1 = request.indexOf(' ');
  if (sp1 >= 0) {
    int sp2 = request.indexOf(' ', sp1 + 1);
    if (sp2 > sp1) path = request.substring(sp1 + 1, sp2);
  }
  bool isPost = request.startsWith("POST ");
  Serial.println("Path: " + path);

  if (!isPost && path == "/") {
    sendHttp(client, buildMainPage());
  } else if (isPost && path == "/save") {
    String ssid = getFormField(body, "ssid");
    urlDecode(ssid);
    ssid.trim();
    String manual = getFormField(body, "manual_ssid");
    urlDecode(manual);
    manual.trim();
    if (ssid == "__manual__" || ssid.length() == 0) ssid = manual;
    String password = getFormField(body, "password");
    urlDecode(password);

    Serial.println("Parsed SSID: [" + ssid + "]");

    if (ssid.length() > 0 && ssid != "__manual__") {
      saveWifiConfig(ssid, password);
      applyCityFields(body);
      invalidateWeatherCache();
      String html = R"HTML(<!DOCTYPE html>
<html><head><meta charset='UTF-8'>
<title>保存成功</title>
<style>body{font-family:Arial;text-align:center;padding:50px}
h2{color:#4CAF50}p{font-size:18px}</style>
</head><body>
<h2>配置已保存!</h2>
<p>SSID: )HTML" + htmlEscape(ssid) + R"HTML(</p>
<p>ESP32正在重启...</p>
</body></html>
)HTML";
      sendHttp(client, html);
      delay(800);
      ESP.restart();
    } else {
      sendHttp(client, R"HTML(<!DOCTYPE html>
<html><head><meta charset='UTF-8'></head>
<body style='font-family:Arial;text-align:center;padding:50px'>
<h2>错误: WiFi名称为空</h2><a href='/'>返回</a>
</body></html>
)HTML");
    }
  } else if (isPost && path == "/clear") {
    clearWifiConfig();
    String html = R"HTML(<!DOCTYPE html>
<html><head><meta charset='UTF-8'>
<title>已清除</title>
<style>body{font-family:Arial;text-align:center;padding:50px}
h2{color:#f44336}p{font-size:18px}</style>
</head><body>
<h2>配置已清除!</h2>
<p>ESP32正在重启...</p>
</body></html>
)HTML";
    sendHttp(client, html);
    delay(800);
    ESP.restart();
  } else if (!isPost && path == "/cities") {
    sendHttp(client, buildCitiesPage());
  } else if (isPost && path == "/save-cities") {
    bool changed = applyCityFields(body);
    if (changed) {
      invalidateWeatherCache();
      Serial.println("[City] Updated via web");
    }
    sendHttp(client, R"HTML(<!DOCTYPE html>
<html><head><meta charset='UTF-8'>
<title>保存成功</title>
<style>body{font-family:Arial;text-align:center;padding:50px}
h2{color:#4CAF50}p{font-size:18px}</style>
</head><body>
<h2>城市配置已保存!</h2>
<p>请返回设备，按K4键回到天气页面</p>
</body></html>
)HTML");
  } else {
    sendHttp(client, "<html><body><h2>404 Not Found</h2></body></html>", "404 Not Found");
  }

  delay(10);
  client.stop();
  Serial.println("Client disconnected");
}

// ========== 主菜单 ==========
void showMenu() {
  tft.fillScreen(TFT_BLACK);
  drawPageHeader("菜单");

  for (int i = 0; i < menuCount; i++) {
    // 4 项菜单：19px 高卡片 + 2px 间距，从 y=26 排到 y=107，底部留给操作提示
    int y = 26 + i * 21;
    bool selected = (i == menuIndex);
    uint16_t bg = selected ? UI_SELECT : UI_CARD;
    uint16_t border = selected ? UI_ACCENT : UI_GRID;
    uint16_t fg = selected ? UI_TEMP : TFT_WHITE;

    drawCardFrame(6, y, 148, 19, bg, border, 4);
    if (selected) {
      tft.fillRect(12, y + 4, 3, 11, UI_TITLE);
    }
    int tx = (160 - textWidthCN(menuItems[i], 1)) / 2;
    drawCN(tx, y + 2, menuItems[i], fg, bg, 1);
  }

  drawFooterHint("K1/K2选择  K3确定");
}

bool fetchWeather(const char* city, int index) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Weather] WiFi not connected");
    return false;
  }

  Serial.print("[Weather] Fetching: ");
  Serial.println(city);

  HTTPClient http;
  http.setTimeout(5000);
  http.begin("https://uapis.cn/api/v1/misc/weather?city=" + urlEncode(String(city)));
  int httpCode = http.GET();

  Serial.print("[Weather] HTTP Code: ");
  Serial.println(httpCode);

  if (httpCode == 200) {
    String payload = http.getString();
    http.end();
    Serial.print("[Weather] Response: ");
    Serial.println(payload);

    JsonDocument doc;
    if (!deserializeJson(doc, payload)) {
      weatherCache[index].weather = doc["weather"].as<String>();
      weatherCache[index].temperature = doc["temperature"].as<String>();
      weatherCache[index].humidity = doc["humidity"].as<String>();
      weatherCache[index].windDir = doc["wind_direction"].as<String>();
      weatherCache[index].windPower = doc["wind_power"].as<String>();
      weatherCache[index].valid = true;
      Serial.print("[Weather] OK: ");
      Serial.print(city);
      Serial.print(" - ");
      Serial.println(weatherCache[index].weather);
      return true;
    } else {
      Serial.println("[Weather] JSON parse failed");
    }
  } else {
    http.end();
    Serial.println("[Weather] Request failed");
  }
  // 失败时保留旧数据（若已有有效缓存），避免一次网络抖动就清空屏幕
  return false;
}

void fetchAllWeather() {
  tft.fillScreen(TFT_BLACK);
  drawPageHeader("正在获取");

  // 进度条
  const int barX = 20, barY = 36, barW = 120, barH = 8;
  tft.fillRect(barX, barY, barW, barH, UI_GRID);

  for (int i = 0; i < cityCount; i++) {
    // 当前城市名（居中，3 字以内 2 倍字）
    String city = userCities[i];
    int chars = utf8CharCount(city);
    int scale = (chars <= 3) ? 2 : 1;
    String cityShow = (chars <= (scale == 2 ? 3 : 8)) ? city : utf8Truncate(city, 8);
    tft.fillRect(0, 50, 160, 40, TFT_BLACK);
    tft.fillRect(0, 96, 160, 12, TFT_BLACK);
    drawCenteredCN((scale == 2) ? 54 : 62, cityShow.c_str(), TFT_WHITE, TFT_BLACK, scale);

    // 已完成进度
    tft.fillRect(barX, barY, barW, barH, UI_GRID);
    tft.fillRect(barX, barY, barW * i / cityCount, barH, UI_TITLE);

    bool ok = fetchWeather(userCities[i].c_str(), i);

    // 更新进度和状态
    tft.fillRect(barX, barY, barW, barH, UI_GRID);
    tft.fillRect(barX, barY, barW * (i + 1) / cityCount, barH, UI_TITLE);
    tft.fillRect(0, 96, 160, 12, TFT_BLACK);
    String status = String(i + 1) + "/" + String(cityCount) + (ok ? "  OK" : "  FAIL");
    tft.setTextColor(ok ? UI_VALUE : TFT_RED, TFT_BLACK);
    tft.setTextSize(1);
    tft.setCursor((160 - (int)status.length() * 6) / 2, 98);
    tft.print(status);
    delay(150);
  }
  lastRefresh = millis();
  weatherDirty = false;
  weatherRefreshDone = -1;
}

// 右上角时间/日期（2 倍字号，右对齐）
void drawWeatherClock(const struct tm &timeinfo) {
  tft.setTextSize(2);
  tft.setTextColor(TFT_WHITE, UI_HEADER);
  tft.setCursor(100, 2);
  tft.printf("%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
  tft.setTextColor(TFT_LIGHTGREY, UI_HEADER);
  tft.setCursor(100, 20);
  tft.printf("%02d/%02d", timeinfo.tm_mon + 1, timeinfo.tm_mday);
}

// 天气页顶部：城市名 + 时钟 + 强调线
void drawWeatherHeader() {
  tft.fillRect(0, 0, 160, 38, UI_HEADER);

  String cityName = userCities[currentCity];
  int cityChars = utf8CharCount(cityName);
  // 3 字以内用 2 倍字（3 字从 x=2 开始刚好避开右侧时钟），更长的用 1 倍字
  int cityScale = (cityChars <= 3) ? 2 : 1;
  int cityX = (cityChars <= 2) ? 4 : 2;
  int cityY = (cityScale == 2) ? 3 : 11;
  String cityShow = (cityChars <= (cityScale == 2 ? 3 : 5)) ? cityName : utf8Truncate(cityName, 5);
  drawCN(cityX, cityY, cityShow.c_str(), UI_TITLE, UI_HEADER, cityScale);

  struct tm timeinfo;
  if (getLocalTime(&timeinfo, 10)) {
    drawWeatherClock(timeinfo);
  }

  tft.drawFastHLine(0, 38, 160, UI_ACCENT);
}

void showWeather() {
  tft.fillScreen(TFT_BLACK);
  drawWeatherHeader();

  if (!weatherCache[currentCity].valid) {
    bool loading = (weatherRefreshDone >= 0) || (weatherDirty && WiFi.status() == WL_CONNECTED);
    drawCenteredCN(68, loading ? "正在获取" : "获取失败",
                   loading ? UI_TEMP : TFT_RED, TFT_BLACK, 2);
    return;
  }

  // === 上方主信息区：天气描述 + 温度（开放式布局，不用网格切割）===
  String weatherStr = weatherCache[currentCity].weather;
  int charCount = utf8CharCount(weatherStr);
  int weatherScale = (charCount <= 2) ? 2 : 1;
  String weatherShow = clipTextCN(weatherStr, 88, weatherScale);
  if (weatherShow.length() == 0) weatherShow = weatherStr;
  int descW = textWidthCN(weatherShow.c_str(), weatherScale);
  int descX = (88 - descW) / 2;
  if (descX < 2) descX = 2;
  int descY = (weatherScale == 2) ? 48 : 56;
  drawCN(descX, descY, weatherShow.c_str(), weatherTextColor(weatherStr), TFT_BLACK, weatherScale);

  // 温度（居中、整数显示、自动字号）
  String tempStr = formatTemperature(weatherCache[currentCity].temperature);
  if (tempStr.length() > 4) tempStr = tempStr.substring(0, 4);
  int tempSize = (tempStr.length() >= 3) ? 2 : 3;
  int tempW = tempStr.length() * 6 * tempSize;
  int suffixW = (tempSize == 3) ? 24 : 20;  // 度数小圆圈 + C 的总宽度
  int tempX = 90 + (70 - (tempW + suffixW)) / 2;
  if (tempX < 91) tempX = 91;
  int tempY = 40 + (48 - 8 * tempSize) / 2;
  tft.setTextSize(tempSize);
  tft.setTextColor(UI_TEMP, TFT_BLACK);
  tft.setCursor(tempX, tempY);
  tft.print(tempStr);
  int tempEndX = tft.getCursorX();
  int degGap = (tempSize == 3) ? 6 : 8;
  int degR = (tempSize == 3) ? 2 : 3;
  tft.drawCircle(tempEndX + 2, tempY + 2, degR, UI_TEMP);
  tft.setCursor(tempEndX + degGap, tempY);
  tft.print("C");

  // === 底部圆角状态条：湿度 / 风力 / 风向（三列无网格线）===
  tft.fillRoundRect(2, 88, 156, 39, 6, UI_CARD);
  tft.drawRoundRect(2, 88, 156, 39, 6, UI_GRID);

  // 标签
  drawCN(14, 91, "湿度", UI_LABEL, UI_CARD);
  drawCN(56, 91, "风力", UI_LABEL, UI_CARD);
  drawCN(106, 91, "风向", UI_LABEL, UI_CARD);

  // 湿度数值
  String humShow = clipValue16(weatherCache[currentCity].humidity + "%", 48);
  int humW = valueWidth16(humShow);
  drawValue16(6 + (48 - humW) / 2, 108, humShow, UI_VALUE, UI_CARD);

  // 风力数值
  String windPower = clipValue16(weatherCache[currentCity].windPower, 36);
  int windPowerW = valueWidth16(windPower);
  drawValue16(54 + (36 - windPowerW) / 2, 108, windPower, UI_VALUE, UI_CARD);

  // 风向数值（超长风向缩短显示，5 字“无持续风向”显示为“无持续”）
  String windDir = weatherCache[currentCity].windDir;
  if (utf8CharCount(windDir) > 4) {
    if (windDir.indexOf("无持续") >= 0) windDir = "无持续";
    else windDir = utf8Truncate(windDir, 4);
  }
  String windDirShow = clipValue16(windDir, 64);
  int windDirW = valueWidth16(windDirShow);
  drawValue16(90 + (64 - windDirW) / 2, 108, windDirShow, UI_VALUE, UI_CARD);
}

void drawWifiInfoClock() {
  tft.fillRect(8, 115, 56, 10, TFT_BLACK);
  tft.setTextSize(1);
  tft.setTextColor(UI_TITLE, TFT_BLACK);
  struct tm timeinfo;
  if (getLocalTime(&timeinfo, 10)) {
    char buf[9];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
             timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
    tft.setCursor(10, 116);
    tft.print(buf);
  } else {
    tft.setCursor(10, 116);
    tft.print("--:--:--");
  }
}

void showWifiInfo() {
  tft.fillScreen(TFT_BLACK);
  drawPageHeader("WiFi信息");
  drawCardFrame(4, 27, 152, 74, UI_CARD, UI_GRID, 6);

  const int labelX = 10;
  const int valueX = 44;
  const int valueW = 106;
  const int row1 = 29, row2 = 47, row3 = 65, row4 = 83;

  drawCN(labelX, row1, "名称", UI_LABEL, UI_CARD);
  String ssid = WiFi.SSID();
  if (ssid.length() == 0) ssid = "--";
  drawCardValue(valueX, row1, ssid, valueW, UI_VALUE);

  drawCN(labelX, row2, "密码", UI_LABEL, UI_CARD);
  String passShow = (wifiPassword.length() > 0) ? wifiPassword : String("--");
  drawCardValue(valueX, row2, passShow, valueW, UI_VALUE);

  drawCN(labelX, row3, "地址", UI_LABEL, UI_CARD);
  drawCardValue(valueX, row3, WiFi.localIP().toString(), valueW, UI_VALUE);

  // 行间细分隔线
  tft.drawFastHLine(10, 46, 140, UI_GRID);
  tft.drawFastHLine(10, 64, 140, UI_GRID);
  tft.drawFastHLine(10, 82, 140, UI_GRID);

  drawCN(labelX, row4, "信号", UI_LABEL, UI_CARD);
  int rssi = WiFi.RSSI();
  String level;
  uint16_t levelColor;
  int bars;
  if (rssi > -50) {
    level = "强"; levelColor = UI_VALUE; bars = 4;
  } else if (rssi > -70) {
    level = "中"; levelColor = UI_TEMP; bars = (rssi > -60) ? 3 : 2;
  } else {
    level = "弱"; levelColor = TFT_RED; bars = 1;
  }
  tft.setTextColor(UI_VALUE, UI_CARD);
  tft.setTextSize(1);
  tft.setCursor(valueX, row4 + 4);
  tft.print(String(rssi) + "dBm");
  drawCN(102, row4, level.c_str(), levelColor, UI_CARD);
  // 4 格信号柱，由短到长
  for (int i = 0; i < 4; i++) {
    int h = 4 + i * 3;
    tft.fillRect(124 + i * 6, 99 - h, 4, h, (i < bars) ? levelColor : UI_GRID);
  }

  drawWifiInfoClock();
  drawCN(160 - 8 - textWidthCN("K4 返回"), 112, "K4 返回", UI_LABEL, TFT_BLACK, 1);
}

// ========== AP配网页面 ==========
void startAPConfig() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("ESP32", "");
  Serial.println("AP started: ESP32");
  Serial.println("IP: " + WiFi.softAPIP().toString());
  server.begin();
  Serial.println("Web server started");
}

// 配网 / 城市热点共用版式：顶部热点信息卡片 + 中文步骤 + 网址胶囊条
void drawHotspotPage(const char *title, const String &apName, const String &url) {
  tft.fillScreen(TFT_BLACK);
  drawPageHeader(title);

  drawCardFrame(4, 26, 152, 37, UI_CARD, UI_GRID, 6);

  drawCN(10, 28, "热点", UI_LABEL, UI_CARD);
  drawCardValue(44, 28, apName, 60, UI_VALUE);
  drawCN(114, 28, "开放", UI_TEMP, UI_CARD);

  drawCN(10, 45, "地址", UI_LABEL, UI_CARD);
  drawCardValue(44, 45, WiFi.softAPIP().toString(), 100, UI_VALUE);

  drawCenteredCN(65, "手机连接热点", TFT_WHITE, TFT_BLACK);
  drawCenteredCN(82, "浏览器访问", TFT_WHITE, TFT_BLACK);
  drawUrlPill(url, 99);
  drawFooterHint("K4 返回");
}

void showAPConfigPage() {
  drawHotspotPage("WiFi配网", "ESP32", "http://" + WiFi.softAPIP().toString());
}

// ========== 城市选择热点页面 ==========
void showCityHotspotPage() {
  drawHotspotPage("城市选择", "ESP32-City", "http://" + WiFi.softAPIP().toString() + "/cities");
}

// ========== 俄罗斯方块小游戏 ==========
const int TETRIS_W = 10;
const int TETRIS_H = 20;
const int TETRIS_FX = 2;       // 场地左上角 x
const int TETRIS_FY = 4;       // 场地左上角 y
const int TETRIS_CELL = 6;     // 每格步进（5px 方块 + 1px 网格线）
const int TETRIS_BLOCK = 5;    // 方块像素大小

// 4x4 位图，bit = row*4+col，每个方块 4 个旋转状态
const uint16_t TETRIS_SHAPES[7][4] = {
  {0x00F0, 0x4444, 0x0F00, 0x2222}, // I
  {0x0066, 0x0066, 0x0066, 0x0066}, // O
  {0x0072, 0x0262, 0x0270, 0x0232}, // T
  {0x0036, 0x0231, 0x0036, 0x0231}, // S
  {0x0063, 0x0132, 0x0063, 0x0132}, // Z
  {0x0071, 0x0226, 0x0470, 0x0322}, // J
  {0x0074, 0x0622, 0x0170, 0x0223}  // L
};

const uint16_t TETRIS_COLORS[8] = {
  TFT_BLACK,
  UI_RGB(0, 210, 255),    // I 青色
  UI_RGB(255, 205, 60),   // O 黄色
  UI_RGB(185, 120, 255),  // T 紫色
  UI_RGB(90, 230, 150),   // S 绿色
  UI_RGB(255, 95, 95),    // Z 红色
  UI_RGB(90, 150, 255),   // J 蓝色
  UI_RGB(255, 165, 80)    // L 橙色
};

uint8_t tetrisBoard[TETRIS_H][TETRIS_W];
int tetrisPiece = 0;
int tetrisNext = 0;
int tetrisRot = 0;
int tetrisX = 3;
int tetrisY = 0;
int tetrisLines = 0;
int tetrisLevel = 1;
unsigned long tetrisScore = 0;
unsigned long tetrisLastDrop = 0;
bool tetrisGameOver = false;

// K3 短按旋转 / 长按快速下落
bool tetrisRotLong = false;
unsigned long tetrisRotDownAt = 0;
unsigned long tetrisSoftDropAt = 0;

GameKey tetrisKeyLeft = {false, false, 0, false, 0};
GameKey tetrisKeyRight = {false, false, 0, false, 0};
GameKey tetrisKeyRot = {false, false, 0, false, 0};
GameKey tetrisKeyBack = {false, false, 0, false, 0};

GameKey newGameKey() {
  GameKey k = {false, false, 0, false, 0};
  return k;
}

void resetTetrisKeys() {
  tetrisKeyLeft = newGameKey();
  tetrisKeyRight = newGameKey();
  tetrisKeyRot = newGameKey();
  tetrisKeyBack = newGameKey();
  tetrisRotLong = false;
  tetrisRotDownAt = 0;
  tetrisSoftDropAt = 0;
}

bool pollTetrisKey(int pin, GameKey &k, unsigned long now) {
  bool raw = (digitalRead(pin) == LOW);
  if (raw != k.candidate) {
    k.candidate = raw;
    k.candidateAt = now;
  }
  if (k.candidate != k.stable && now - k.candidateAt >= 25) {
    k.stable = k.candidate;
  }
  return k.stable;
}

bool tetrisCollides(uint16_t mask, int px, int py) {
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      if (mask & (1u << (r * 4 + c))) {
        int bx = px + c;
        int by = py + r;
        if (bx < 0 || bx >= TETRIS_W || by < 0 || by >= TETRIS_H) return true;
        if (tetrisBoard[by][bx] != 0) return true;
      }
    }
  }
  return false;
}

void drawTetrisField() {
  for (int r = 0; r < TETRIS_H; r++) {
    for (int c = 0; c < TETRIS_W; c++) {
      uint16_t color = tetrisBoard[r][c] ? TETRIS_COLORS[tetrisBoard[r][c]] : TFT_BLACK;
      tft.fillRect(TETRIS_FX + c * TETRIS_CELL, TETRIS_FY + r * TETRIS_CELL,
                   TETRIS_BLOCK, TETRIS_BLOCK, color);
    }
  }
  if (tetrisGameOver) return;

  uint16_t mask = TETRIS_SHAPES[tetrisPiece][tetrisRot];
  uint16_t color = TETRIS_COLORS[tetrisPiece + 1];
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      if (mask & (1u << (r * 4 + c))) {
        int bx = tetrisX + c;
        int by = tetrisY + r;
        if (bx >= 0 && bx < TETRIS_W && by >= 0 && by < TETRIS_H) {
          tft.fillRect(TETRIS_FX + bx * TETRIS_CELL, TETRIS_FY + by * TETRIS_CELL,
                       TETRIS_BLOCK, TETRIS_BLOCK, color);
        }
      }
    }
  }
}

void drawTetrisStats() {
  // 得分
  String s = String(tetrisScore);
  tft.fillRect(100, 26, 57, 16, TFT_BLACK);
  tft.setTextColor(UI_TEMP, TFT_BLACK);
  if (s.length() <= 4) {
    tft.setTextSize(2);
    tft.setCursor(156 - (int)s.length() * 12, 26);
  } else {
    tft.setTextSize(1);
    tft.setCursor(156 - (int)s.length() * 6, 30);
  }
  tft.print(s);

  // 行数
  String l = String(tetrisLines);
  tft.fillRect(102, 44, 55, 16, TFT_BLACK);
  tft.setTextColor(UI_VALUE, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(156 - (int)l.length() * 12, 44);
  tft.print(l);

  // 下一个方块预览（在 4x4 预览框内居中）
  tft.fillRect(128, 60, 28, 26, TFT_BLACK);
  uint16_t mask = TETRIS_SHAPES[tetrisNext][0];
  uint16_t color = TETRIS_COLORS[tetrisNext + 1];
  int minR = 4, maxR = -1, minC = 4, maxC = -1;
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      if (mask & (1u << (r * 4 + c))) {
        if (r < minR) minR = r;
        if (r > maxR) maxR = r;
        if (c < minC) minC = c;
        if (c > maxC) maxC = c;
      }
    }
  }
  if (maxR >= minR) {
    int offR = (4 - (maxR - minR + 1)) / 2 - minR;
    int offC = (4 - (maxC - minC + 1)) / 2 - minC;
    for (int r = 0; r < 4; r++) {
      for (int c = 0; c < 4; c++) {
        if (mask & (1u << (r * 4 + c))) {
          int rr = r + offR;
          int cc = c + offC;
          tft.fillRect(130 + cc * 5, 62 + rr * 5, 4, 4, color);
        }
      }
    }
  }
}

// 紧凑混排：ASCII 按 6px 步进，给右侧按键提示节省宽度
void drawCompactCN(int x, int y, const char* str, uint16_t fg, uint16_t bg) {
  while (*str) {
    uint8_t c = (uint8_t)*str;
    if (c < 0x80) {
      tft.setTextColor(fg, bg);
      tft.setTextSize(1);
      tft.drawChar(x, y + 4, *str, fg, bg, 1);
      x += 6;
      str++;
    } else {
      int len = ((c & 0xE0) == 0xC0) ? 2 : 3;
      char buf[4] = {0, 0, 0, 0};
      for (int i = 0; i < len && str[i]; i++) buf[i] = str[i];
      drawCN(x, y, buf, fg, bg, 1);
      x += 16;
      str += len;
    }
  }
}

void drawTetrisScreen() {
  tft.fillScreen(TFT_BLACK);

  // 场地网格底色 + 外框
  tft.fillRect(TETRIS_FX, TETRIS_FY, 60, 120, UI_GRID);
  tft.drawRect(TETRIS_FX - 1, TETRIS_FY - 1, 62, 122, UI_ACCENT);

  // 右侧信息栏
  drawCN(72, 4, "俄罗斯方块", UI_TITLE, TFT_BLACK, 1);
  tft.drawFastHLine(66, 22, 92, UI_ACCENT);
  drawCN(68, 26, "得分", UI_LABEL, TFT_BLACK);
  drawCN(68, 44, "行数", UI_LABEL, TFT_BLACK);
  drawCN(68, 62, "下一个", UI_LABEL, TFT_BLACK);
  drawCompactCN(70, 88, "K1右K2左K4退", UI_LABEL, TFT_BLACK);
  drawCompactCN(71, 106, "K3转 长按落", UI_LABEL, TFT_BLACK);
}

void drawTetrisGameOver() {
  tft.fillScreen(TFT_BLACK);
  drawPageHeader("俄罗斯方块");
  drawCenteredCN(38, "游戏结束", TFT_RED, TFT_BLACK, 2);
  String scoreText = String("得分 ") + String(tetrisScore);
  drawCenteredCN(80, scoreText.c_str(), UI_TEMP, TFT_BLACK, 1);
  drawCenteredCN(104, "K3重开 K4返回", UI_LABEL, TFT_BLACK, 1);
}

void tetrisSpawn() {
  tetrisPiece = tetrisNext;
  tetrisNext = (int)(esp_random() % 7);
  tetrisRot = 0;
  tetrisX = 3;
  tetrisY = 0;
  tetrisLastDrop = millis();

  if (tetrisCollides(TETRIS_SHAPES[tetrisPiece][0], tetrisX, tetrisY)) {
    tetrisGameOver = true;
    drawTetrisGameOver();
    return;
  }
  drawTetrisStats();
  drawTetrisField();
}

void tetrisLockPiece() {
  uint16_t mask = TETRIS_SHAPES[tetrisPiece][tetrisRot];
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      if (mask & (1u << (r * 4 + c))) {
        int bx = tetrisX + c;
        int by = tetrisY + r;
        if (bx >= 0 && bx < TETRIS_W && by >= 0 && by < TETRIS_H) {
          tetrisBoard[by][bx] = (uint8_t)(tetrisPiece + 1);
        }
      }
    }
  }

  int cleared = 0;
  for (int r = TETRIS_H - 1; r >= 0; r--) {
    bool full = true;
    for (int c = 0; c < TETRIS_W; c++) {
      if (tetrisBoard[r][c] == 0) {
        full = false;
        break;
      }
    }
    if (full) {
      cleared++;
      for (int rr = r; rr > 0; rr--) {
        memcpy(tetrisBoard[rr], tetrisBoard[rr - 1], TETRIS_W);
      }
      memset(tetrisBoard[0], 0, TETRIS_W);
      r++;  // 当前行已换成上一行，重新检查
    }
  }

  if (cleared > 0) {
    int base = 100;
    if (cleared == 2) base = 300;
    else if (cleared == 3) base = 500;
    else if (cleared >= 4) base = 800;
    tetrisScore += (unsigned long)base * (unsigned long)tetrisLevel;
    tetrisLines += cleared;
    int newLevel = 1 + tetrisLines / 5;
    if (newLevel > tetrisLevel) tetrisLevel = newLevel;
  }

  tetrisSpawn();
}

unsigned long tetrisDropInterval() {
  int lv = tetrisLevel;
  if (lv > 11) lv = 11;
  return (unsigned long)(650 - (lv - 1) * 55);
}

void tetrisMove(int dx) {
  if (tetrisGameOver) return;
  if (!tetrisCollides(TETRIS_SHAPES[tetrisPiece][tetrisRot], tetrisX + dx, tetrisY)) {
    tetrisX += dx;
    drawTetrisField();
  }
}

void tetrisRotate() {
  if (tetrisGameOver) return;
  int nr = (tetrisRot + 1) % 4;
  uint16_t mask = TETRIS_SHAPES[tetrisPiece][nr];
  static const int kicks[6][2] = {{0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}};
  for (int i = 0; i < 6; i++) {
    int nx = tetrisX + kicks[i][0];
    int ny = tetrisY + kicks[i][1];
    if (!tetrisCollides(mask, nx, ny)) {
      tetrisRot = nr;
      tetrisX = nx;
      tetrisY = ny;
      drawTetrisField();
      return;
    }
  }
}

void updateTetris() {
  if (currentState != STATE_GAME || tetrisGameOver) return;
  unsigned long now = millis();
  if (now - tetrisLastDrop < tetrisDropInterval()) return;
  tetrisLastDrop = now;
  uint16_t mask = TETRIS_SHAPES[tetrisPiece][tetrisRot];
  if (!tetrisCollides(mask, tetrisX, tetrisY + 1)) {
    tetrisY++;
    drawTetrisField();
  } else {
    tetrisLockPiece();
  }
}

void tetrisSoftDrop() {
  if (tetrisGameOver) return;
  uint16_t mask = TETRIS_SHAPES[tetrisPiece][tetrisRot];
  if (!tetrisCollides(mask, tetrisX, tetrisY + 1)) {
    tetrisY++;
    tetrisLastDrop = millis();  // 避免普通重力紧接着再落一格
    drawTetrisField();
  } else {
    tetrisLockPiece();
  }
}

void startTetris() {
  currentState = STATE_GAME;
  memset(tetrisBoard, 0, sizeof(tetrisBoard));
  tetrisScore = 0;
  tetrisLines = 0;
  tetrisLevel = 1;
  tetrisRot = 0;
  tetrisX = 3;
  tetrisY = 0;
  tetrisGameOver = false;
  tetrisNext = (int)(esp_random() % 7);
  tetrisLastDrop = millis();
  drawTetrisScreen();
  tetrisSpawn();
}

void handleGameInput() {
  unsigned long now = millis();
  bool left = pollTetrisKey(BTN_DOWN, tetrisKeyLeft, now);    // K2 左移
  bool right = pollTetrisKey(BTN_UP, tetrisKeyRight, now);   // K1 右移
  bool ok = pollTetrisKey(BTN_OK, tetrisKeyRot, now);
  bool back = pollTetrisKey(BTN_BACK, tetrisKeyBack, now);

  bool leftPressed = left && !tetrisKeyLeft.prev;
  bool rightPressed = right && !tetrisKeyRight.prev;
  bool okPressed = ok && !tetrisKeyRot.prev;
  bool backPressed = back && !tetrisKeyBack.prev;

  if (left || right || ok || back) {
    if (isDimmed) {
      ledcWrite(TFT_BLK, BRIGHTNESS_HIGH);
      isDimmed = false;
      Serial.println("[Backlight] Restored");
    }
    lastActivityTime = millis();
  }

  if (backPressed) {
    // 等松手后再回菜单，避免菜单把长按 K4 误判成重启
    while (digitalRead(BTN_BACK) == LOW) delay(10);
    resetTetrisKeys();
    currentState = STATE_MENU;
    Serial.println("[Game] Back to menu");
    showMenu();
    return;
  }

  if (okPressed) {
    tetrisRotDownAt = now;
    tetrisRotLong = false;
  }

  if (tetrisGameOver) {
    if (okPressed) {
      // 用“已长按”标记占住松手事件，避免重开后松手还转一次
      tetrisRotLong = true;
      tetrisSoftDropAt = now;
      Serial.println("[Game] Restart");
      startTetris();
    }
    tetrisKeyLeft.prev = left;
    tetrisKeyRight.prev = right;
    tetrisKeyRot.prev = ok;
    tetrisKeyBack.prev = back;
    return;
  }

  if (leftPressed) {
    tetrisMove(-1);
    tetrisKeyLeft.nextRepeat = now + 220;
  } else if (left && now >= tetrisKeyLeft.nextRepeat) {
    tetrisMove(-1);
    tetrisKeyLeft.nextRepeat = now + 110;
  }

  if (rightPressed) {
    tetrisMove(1);
    tetrisKeyRight.nextRepeat = now + 220;
  } else if (right && now >= tetrisKeyRight.nextRepeat) {
    tetrisMove(1);
    tetrisKeyRight.nextRepeat = now + 110;
  }

  // K3：短按（<300ms 松手）旋转；按住超过 300ms 进入快速下落
  if (ok) {
    if (!tetrisRotLong && now - tetrisRotDownAt >= 300) {
      tetrisRotLong = true;
      tetrisSoftDropAt = now - 45;
    }
    if (tetrisRotLong && now - tetrisSoftDropAt >= 45) {
      tetrisSoftDropAt = now;
      tetrisSoftDrop();
    }
  } else if (tetrisKeyRot.prev && !tetrisRotLong) {
    tetrisRotate();
  }

  tetrisKeyLeft.prev = left;
  tetrisKeyRight.prev = right;
  tetrisKeyRot.prev = ok;
  tetrisKeyBack.prev = back;
}

// ========== setup ==========
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== ESP32 ===");

  // GPIO34/35 是输入专用引脚，没有内部上拉，设置 INPUT_PULLUP 会报 gpio_pullup_en 错误
  // 这两个按键依赖外部上拉电阻（按下接地），这里按普通输入读取
  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BTN_OK, INPUT);
  pinMode(BTN_BACK, INPUT);
  
  // 初始化背光PWM
  ledcAttach(TFT_BLK, 5000, 8);  // 引脚，5kHz，8位分辨率
  ledcWrite(TFT_BLK, BRIGHTNESS_HIGH);
  lastActivityTime = millis();
  Serial.println("[Backlight] Initialized");

  // 初始化板载LED
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  bootTime = millis();
  Serial.println("[LED] On, will off after 5 minutes");

  pinMode(17, OUTPUT);
  digitalWrite(17, HIGH); delay(50);
  digitalWrite(17, LOW);  delay(50);
  digitalWrite(17, HIGH); delay(150);

  tft.init();
  tft.setRotation(3);
  tft.fillScreen(TFT_BLACK);

  loadWifiConfig();
  loadCityConfig();

  if (wifiSsid.length() > 0) {
    drawBootStatus("正在连接", UI_TITLE, wifiSsid);

    WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
    Serial.println("Connecting to: " + wifiSsid);
    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 40) {
      delay(500);
      Serial.print(".");
      attempts++;
    }
    Serial.println();
    Serial.println("WiFi status: " + String(WiFi.status()));

    if (WiFi.status() == WL_CONNECTED) {
      drawBootStatus("连接成功", UI_VALUE, wifiSsid);
      delay(600);

      configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
      currentState = STATE_WEATHER;
      fetchAllWeather();
      showWeather();
    } else {
      drawBootStatus("连接失败", TFT_RED, wifiSsid);
      delay(1200);

      currentState = STATE_AP_CONFIG;
      startAPConfig();
      showAPConfigPage();
    }
  } else {
    tft.fillScreen(TFT_BLACK);
    drawPageHeader("天气屏");
    drawCenteredCN(42, "首次使用", UI_TEMP, TFT_BLACK, 2);
    drawCenteredCN(82, "请先配网", TFT_WHITE, TFT_BLACK, 2);
    delay(1500);

    currentState = STATE_AP_CONFIG;
    startAPConfig();
    showAPConfigPage();
  }
}

// ========== loop ==========
void loop() {
  // 5分钟后关闭板载LED（如果用户没有手动控制过）
  if (!ledOff && !ledManualControl && (millis() - bootTime > LED_OFF_DELAY)) {
    digitalWrite(LED_PIN, LOW);
    ledOff = true;
    Serial.println("[LED] Off after 5 minutes");
  }

  if (currentState == STATE_GAME) {
    handleGameInput();
    if (currentState == STATE_GAME) updateTetris();
    delay(5);
  } else {
    handleButtons();
  }

  if (currentState == STATE_AP_CONFIG || currentState == STATE_CITY_HOTSPOT) {
    handleClient();
  }

  // WiFi断线自动重连（仅STA相关页面）
  bool staState = (currentState == STATE_MENU || currentState == STATE_WEATHER || currentState == STATE_WIFI_INFO);
  if (staState && wifiSsid.length() > 0 && WiFi.status() != WL_CONNECTED &&
      millis() - lastWifiReconnectAttempt > WIFI_RECONNECT_INTERVAL) {
    lastWifiReconnectAttempt = millis();
    Serial.println("[WiFi] Reconnecting...");
    WiFi.disconnect();
    WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
  }

  // 天气自动刷新：每10分钟一轮，每次loop只取一个城市，避免长时间阻塞按键
  if (currentState == STATE_WEATHER) {
    bool due = weatherDirty || (millis() - lastRefresh >= REFRESH_INTERVAL);
    if (weatherRefreshDone < 0 && due && WiFi.status() == WL_CONNECTED && cityCount > 0) {
      weatherRefreshStart = currentCity;
      weatherRefreshDone = 0;
      Serial.println("[Weather] Auto refresh start");
    }
    if (weatherRefreshDone >= 0 && WiFi.status() == WL_CONNECTED) {
      int idx = (weatherRefreshStart + weatherRefreshDone) % cityCount;
      fetchWeather(userCities[idx].c_str(), idx);
      if (idx == currentCity) {
        showWeather();
        lastTimeRefresh = millis();
      }
      weatherRefreshDone++;
      if (weatherRefreshDone >= cityCount) {
        weatherRefreshDone = -1;
        weatherDirty = false;
        lastRefresh = millis();
        Serial.println("[Weather] Auto refresh done");
        if (!weatherCache[currentCity].valid) showWeather();
      }
    }
  }

  if (currentState == STATE_WIFI_INFO && millis() - lastWifiRefresh > WIFI_REFRESH_INTERVAL) {
    drawWifiInfoClock();
    lastWifiRefresh = millis();
  }

  if (currentState == STATE_WEATHER && millis() - lastTimeRefresh > TIME_REFRESH_INTERVAL) {
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 10)) {
      drawWeatherClock(timeinfo);
    }
    lastTimeRefresh = millis();
  }

  // 背光亮度控制
  if (!isDimmed && (millis() - lastActivityTime > DIM_TIMEOUT)) {
    ledcWrite(TFT_BLK, BRIGHTNESS_LOW);
    isDimmed = true;
    Serial.println("[Backlight] Dimmed");
  }
}

// ========== 按钮处理 ==========
void handleButtons() {
  // K1：菜单下移 / 天气下一个城市 / 游戏右移
  if (digitalRead(BTN_UP) == LOW) {
    delay(50);
    if (digitalRead(BTN_UP) == LOW) {
      // 恢复亮度
      if (isDimmed) {
        ledcWrite(TFT_BLK, BRIGHTNESS_HIGH);
        isDimmed = false;
        Serial.println("[Backlight] Restored");
      }
      lastActivityTime = millis();
      Serial.println("[Button] K1 pressed");
      if (currentState == STATE_MENU) {
        menuIndex = (menuIndex + 1) % menuCount;
        Serial.print("[Menu] Index: ");
        Serial.println(menuIndex);
        showMenu();
      } else if (currentState == STATE_WEATHER) {
        currentCity = (currentCity + 1) % cityCount;
        Serial.print("[Weather] City: ");
        Serial.println(userCities[currentCity]);
        showWeather();
      }
      while (digitalRead(BTN_UP) == LOW) delay(10);
    }
  }

  // K2：菜单上移 / 天气上一个城市 / 游戏左移
  if (digitalRead(BTN_DOWN) == LOW) {
    delay(50);
    if (digitalRead(BTN_DOWN) == LOW) {
      // 恢复亮度
      if (isDimmed) {
        ledcWrite(TFT_BLK, BRIGHTNESS_HIGH);
        isDimmed = false;
        Serial.println("[Backlight] Restored");
      }
      lastActivityTime = millis();
      Serial.println("[Button] K2 pressed");
      if (currentState == STATE_MENU) {
        menuIndex = (menuIndex - 1 + menuCount) % menuCount;
        Serial.print("[Menu] Index: ");
        Serial.println(menuIndex);
        showMenu();
      } else if (currentState == STATE_WEATHER) {
        currentCity = (currentCity - 1 + cityCount) % cityCount;
        Serial.print("[Weather] City: ");
        Serial.println(userCities[currentCity]);
        showWeather();
      }
      while (digitalRead(BTN_DOWN) == LOW) delay(10);
    }
  }

  // K3 确定 / 长按控制
  if (digitalRead(BTN_OK) == LOW) {
    delay(50);
    if (digitalRead(BTN_OK) == LOW) {
      unsigned long pressStart = millis();
      while (digitalRead(BTN_OK) == LOW) {
        if (millis() - pressStart > 2000) {
          // 长按2秒
          if (currentState == STATE_WEATHER) {
            // 天气页：开启城市选择热点
            Serial.println("[Weather] Long press K3: start city hotspot");
            currentState = STATE_CITY_HOTSPOT;
            WiFi.mode(WIFI_AP);
            WiFi.softAP("ESP32-City", "");
            server.begin();
            showCityHotspotPage();
            return;
          } else {
            // 其他页面：切换LED状态
            ledOff = !ledOff;
            ledManualControl = true;
            digitalWrite(LED_PIN, ledOff ? LOW : HIGH);
            Serial.print("[LED] ");
            Serial.println(ledOff ? "OFF" : "ON");
            tft.fillScreen(TFT_BLACK);
            drawCenteredCN(48, ledOff ? "灯已关闭" : "灯已开启",
                           ledOff ? TFT_RED : UI_VALUE, TFT_BLACK, 2);
            delay(1000);
            if (currentState == STATE_MENU) showMenu();
            else if (currentState == STATE_WIFI_INFO) showWifiInfo();
            else if (currentState == STATE_AP_CONFIG) showAPConfigPage();
            return;
          }
        }
        delay(10);
      }
      
      // 短按，执行原功能
      // 恢复亮度
      if (isDimmed) {
        ledcWrite(TFT_BLK, BRIGHTNESS_HIGH);
        isDimmed = false;
        Serial.println("[Backlight] Restored");
      }
      lastActivityTime = millis();
      Serial.println("[Button] K3 OK pressed");
      if (currentState == STATE_MENU) {
        if (menuIndex == 0) {
          Serial.println("[Menu] Enter Weather");
          currentState = STATE_WEATHER;
          if (weatherDirty || !weatherCache[currentCity].valid) {
            fetchAllWeather();
          }
          showWeather();
        } else if (menuIndex == 1) {
          Serial.println("[Menu] Enter WiFi Info");
          currentState = STATE_WIFI_INFO;
          showWifiInfo();
          lastWifiRefresh = millis();
        } else if (menuIndex == 2) {
          Serial.println("[Menu] Enter AP Config");
          currentState = STATE_AP_CONFIG;
          startAPConfig();
          showAPConfigPage();
        } else if (menuIndex == 3) {
          Serial.println("[Menu] Enter Tetris");
          resetTetrisKeys();
          startTetris();
        }
      }
      while (digitalRead(BTN_OK) == LOW) delay(10);
    }
  }

  // K4 返回
  if (digitalRead(BTN_BACK) == LOW) {
    delay(50);
    if (digitalRead(BTN_BACK) == LOW) {
      // 恢复亮度
      if (isDimmed) {
        ledcWrite(TFT_BLK, BRIGHTNESS_HIGH);
        isDimmed = false;
        Serial.println("[Backlight] Restored");
      }
      lastActivityTime = millis();
      Serial.println("[Button] K4 BACK pressed");
      if (currentState == STATE_CITY_HOTSPOT) {
        // 返回天气页面
        Serial.println("[City] Back to weather");
        server.stop();
        WiFi.mode(WIFI_STA);
        WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
        lastWifiReconnectAttempt = millis();
        int retry = 0;
        while (WiFi.status() != WL_CONNECTED && retry < 20) {
          delay(500); retry++;
        }
        currentState = STATE_WEATHER;
        showWeather();
      } else if (currentState == STATE_AP_CONFIG) {
        unsigned long pressStart = millis();
        while (digitalRead(BTN_BACK) == LOW) {
          if (millis() - pressStart > 2000) {
            Serial.println("[System] Clearing WiFi config...");
            clearWifiConfig();
            tft.fillScreen(TFT_BLACK);
            drawCenteredCN(48, "清除成功", UI_VALUE, TFT_BLACK, 2);
            delay(1000);
            ESP.restart();
          }
          delay(10);
        }
        Serial.println("[Menu] Back to menu from AP config");
        currentState = STATE_MENU;
        server.stop();
        WiFi.mode(WIFI_STA);
        if (wifiSsid.length() > 0) {
          WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
          lastWifiReconnectAttempt = millis();
        }
        showMenu();
      } else if (currentState != STATE_MENU) {
        Serial.println("[Menu] Back to menu");
        currentState = STATE_MENU;
        showMenu();
      } else {
        unsigned long pressStart = millis();
        while (digitalRead(BTN_BACK) == LOW) {
          if (millis() - pressStart > 2000) {
            Serial.println("[System] Restarting...");
            tft.fillScreen(TFT_BLACK);
            drawCenteredCN(48, "重启中", UI_TEMP, TFT_BLACK, 2);
            delay(500);
            ESP.restart();
          }
          delay(10);
        }
      }
      while (digitalRead(BTN_BACK) == LOW) delay(10);
    }
  }
}