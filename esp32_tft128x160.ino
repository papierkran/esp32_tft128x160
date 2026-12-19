#include <SPI.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include "cn_font.h"

TFT_eSPI tft = TFT_eSPI();
Preferences preferences;
WiFiServer server(80);  // 使用WiFiServer代替WebServer

// WiFi配置（从Preferences读取）
String wifiSsid = "";
String wifiPassword = "";

// 按钮
#define BTN_UP    32
#define BTN_DOWN  33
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
  STATE_CITY_HOTSPOT  // 城市选择热点模式
};

AppState currentState = STATE_MENU;
int menuIndex = 0;
const int menuCount = 3;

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

// 用户选择的城市（最多8个）
String userCities[8] = {"长沙", "邵东", "深圳", "桂林"};
int cityCount = 8;
int currentCity = 0;

struct WeatherData {
  String weather;
  String temperature;
  String humidity;
  String windDir;
  String windPower;
  bool valid;
};

WeatherData weatherCache[8];
unsigned long lastRefresh = 0;
const unsigned long REFRESH_INTERVAL = 600000;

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
const char* menuItems[] = {"天气", "WiFi信息", "WiFi配网"};

// ========== 中文16x16绘制（支持缩放） ==========
void drawCN(int x, int y, const char* str, uint16_t fg, uint16_t bg, int scale = 1) {
  while (*str) {
    uint8_t c = *str;
    if (c < 0x80) {
      tft.setTextColor(fg, bg);
      tft.setTextSize(1);
      tft.drawChar(x, y, c, fg, bg, 1);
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

// 默认配置（首次使用）
  if (wifiSsid.length() == 0) {
    wifiSsid = "YOUR_WIFI_SSID";
    wifiPassword = "YOUR_WIFI_PASSWORD";
    saveWifiConfig(wifiSsid, wifiPassword);
  }

  Serial.println("Loaded: SSID=" + wifiSsid);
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
  cityCount = preferences.getInt("count", 8);
  for (int i = 0; i < cityCount && i < 8; i++) {
    String key = "city" + String(i);
    userCities[i] = preferences.getString(key.c_str(), "");
    if (userCities[i].length() == 0) {
      // 默认城市
      const char* defaults[] = {"长沙", "邵东", "深圳", "桂林", "武汉", "上海", "广州", "海口"};
      userCities[i] = defaults[i];
    }
  }
  preferences.end();
  Serial.println("[City] Loaded " + String(cityCount) + " cities");
}

void saveCityConfig() {
  preferences.begin("city-config", false);
  preferences.putInt("count", cityCount);
  for (int i = 0; i < cityCount && i < 8; i++) {
    String key = "city" + String(i);
    preferences.putString(key.c_str(), userCities[i]);
  }
  preferences.end();
  Serial.println("[City] Saved " + String(cityCount) + " cities");
}

// ========== AP配网网页 ==========
String scanNetworksHtml() {
  String html = "";
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    html += "<option value='" + WiFi.SSID(i) + "'>" + WiFi.SSID(i) + " (" + String(WiFi.RSSI(i)) + "dBm)</option>";
  }
  return html;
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
        // 检查是否到达header末尾
        if (request.endsWith("\r\n\r\n")) {
          // 提取Content-Length
          int clIdx = request.indexOf("Content-Length:");
          if (clIdx >= 0) {
            int start = clIdx + 15;
            int end = request.indexOf("\r\n", start);
            contentLength = request.substring(start, end).toInt();
            Serial.println("Content-Length: " + String(contentLength));
          }
          isBody = true;
        }
      } else {
        body += c;
        if (body.length() >= contentLength) {
          break;  // 已经读取完所有数据
        }
      }
    }
  }
  
  Serial.println("Request: " + request.substring(0, 50));
  Serial.println("Body: " + body);
  
  // 处理GET请求（主页）
  if (request.indexOf("GET / ") >= 0 && request.indexOf("GET / ") < 10) {
    String networks = scanNetworksHtml();
    String citiesOptions = "";
    for (int i = 0; i < allCitiesCount; i++) {
      citiesOptions += "<option value='" + String(allCities[i]) + "'>" + String(allCities[i]) + "</option>";
    }
    String citySelects = "";
    for (int i = 0; i < 8; i++) {
      String selected = "";
      for (int j = 0; j < allCitiesCount; j++) {
        if (userCities[i] == allCities[j]) { selected = " selected"; break; }
      }
      citySelects += "<label>城市" + String(i + 1) + ":</label><select name='city" + String(i) + "'>" + citiesOptions + "</select>";
    }
    String html = R"(
<!DOCTYPE html>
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
<div class='info'>IP: )" + WiFi.softAPIP().toString() + R"(</div>
<form action='/save' method='POST'>
<div class='section'>
<h3>WiFi设置</h3>
<label>WiFi网络:</label>
<select name='ssid'>)" + networks + R"(</select>
<label>密码:</label>
<input type='password' name='password' placeholder='WiFi密码'>
</div>
<div class='section'>
<h3>城市设置</h3>
<label>城市1:</label><select name='city0'>)" + citiesOptions + R"(</select>
<label>城市2:</label><select name='city1'>)" + citiesOptions + R"(</select>
<label>城市3:</label><select name='city2'>)" + citiesOptions + R"(</select>
<label>城市4:</label><select name='city3'>)" + citiesOptions + R"(</select>
<label>城市5:</label><select name='city4'>)" + citiesOptions + R"(</select>
<label>城市6:</label><select name='city5'>)" + citiesOptions + R"(</select>
<label>城市7:</label><select name='city6'>)" + citiesOptions + R"(</select>
<label>城市8:</label><select name='city7'>)" + citiesOptions + R"(</select>
</div>
<button type='submit'>保存并重启</button>
</form>
<form action='/clear' method='POST'>
<button type='submit' class='btn-danger'>清除WiFi配置</button>
</form>
</div>
</body>
</html>
)";
    client.println("HTTP/1.1 200 OK");
    client.println("Content-type:text/html");
    client.println("Connection:close");
    client.println();
    client.print(html);
  }
  // 处理POST /save请求
  else if (request.indexOf("POST /save") >= 0 && body.length() > 0) {
    Serial.println("=== Processing POST /save ===");
    Serial.println("Body: [" + body + "]");
    
    String ssid = "";
    String password = "";
    
    // 解析参数
    // 格式: ssid=xxx&manual_ssid=xxx&password=xxx
    
    // 提取ssid
    int ssidStart = body.indexOf("ssid=");
    if (ssidStart >= 0) {
      ssidStart += 5;
      int ssidEnd = body.indexOf("&", ssidStart);
      if (ssidEnd < 0) ssidEnd = body.length();
      ssid = body.substring(ssidStart, ssidEnd);
    }
    
    // 提取manual_ssid
    int manualStart = body.indexOf("manual_ssid=");
    if (manualStart >= 0) {
      manualStart += 12;
      int manualEnd = body.indexOf("&", manualStart);
      if (manualEnd < 0) manualEnd = body.length();
      String manual = body.substring(manualStart, manualEnd);
      if (ssid == "__manual__" || ssid.length() == 0) {
        ssid = manual;
      }
    }
    
    // 提取password
    int passStart = body.indexOf("password=");
    if (passStart >= 0) {
      passStart += 9;
      int passEnd = body.indexOf("&", passStart);
      if (passEnd < 0) passEnd = body.length();
      password = body.substring(passStart, passEnd);
    }
    
    // URL解码
    urlDecode(ssid);
    urlDecode(password);
    
    Serial.println("Parsed SSID: [" + ssid + "]");
    Serial.println("Parsed Pass: [" + password + "]");
    
    if (ssid.length() > 0) {
      saveWifiConfig(ssid, password);
      
      String html = R"(
<!DOCTYPE html>
<html><head><meta charset='UTF-8'>
<title>保存成功</title>
<style>body{font-family:Arial;text-align:center;padding:50px}
h2{color:#4CAF50}p{font-size:18px}</style>
</head><body>
<h2>配置已保存!</h2>
<p>SSID: )" + ssid + R"(</p>
<p>ESP32正在重启...</p>
</body></html>
)";
      client.println("HTTP/1.1 200 OK");
      client.println("Content-type:text/html");
      client.println("Connection:close");
      client.println();
      client.print(html);
      delay(1000);
      ESP.restart();
    } else {
      client.println("HTTP/1.1 200 OK");
      client.println("Content-type:text/html");
      client.println("Connection:close");
      client.println();
      client.print("<html><body><h2>错误: WiFi名称为空</h2><a href='/'>返回</a></body></html>");
    }
  }
  // 处理POST /clear请求
  else if (request.indexOf("POST /clear") >= 0) {
    clearWifiConfig();
    String html = R"(
<!DOCTYPE html>
<html><head><meta charset='UTF-8'>
<title>已清除</title>
<style>body{font-family:Arial;text-align:center;padding:50px}
h2{color:#f44336}</style>
</head><body>
<h2>配置已清除!</h2>
<p>ESP32正在重启...</p>
</body></html>
)";
    client.println("HTTP/1.1 200 OK");
    client.println("Content-type:text/html");
    client.println("Connection:close");
    client.println();
    client.print(html);
    delay(1000);
    ESP.restart();
  }
  // 处理GET /cities请求
  else if (request.indexOf("GET /cities") >= 0) {
    String options = "";
    for (int i = 0; i < allCitiesCount; i++) {
      options += "<option value='" + String(allCities[i]) + "'>" + String(allCities[i]) + "</option>";
    }
    
    String selects = "";
    for (int i = 0; i < 4; i++) {
      selects += "<div class='form-group'>";
      selects += "<label>城市" + String(i + 1) + ":</label>";
      selects += "<select name='city" + String(i) + "'>";
      for (int j = 0; j < allCitiesCount; j++) {
        String selected = (userCities[i] == allCities[j]) ? " selected" : "";
        selects += "<option value='" + String(allCities[j]) + "'" + selected + ">" + String(allCities[j]) + "</option>";
      }
      selects += "</select></div>";
    }
    
    String html = R"(
<!DOCTYPE html>
<html>
<head>
<meta charset='UTF-8'>
<meta name='viewport' content='width=device-width, initial-scale=1'>
<title>城市设置</title>
<style>
body{font-family:Arial;margin:20px;background:#f0f0f0}
.container{max-width:400px;margin:0 auto;background:white;padding:20px;border-radius:10px;box-shadow:0 2px 10px rgba(0,0,0,0.1)}
h2{color:#333;text-align:center}
.form-group{margin:15px 0}
label{display:block;margin-bottom:5px;font-weight:bold}
select{width:100%;padding:10px;border:1px solid #ddd;border-radius:5px;box-sizing:border-box;font-size:16px}
button{width:100%;padding:12px;background:#4CAF50;color:white;border:none;border-radius:5px;font-size:16px;cursor:pointer;margin-top:10px}
button:hover{background:#45a049}
.btn-back{background:#2196F3;margin-top:10px}
.btn-back:hover{background:#0b7dda}
</style>
</head>
<body>
<div class='container'>
<h2>城市设置</h2>
<form action='/save-cities' method='POST'>
)" + selects + R"(
<button type='submit'>保存</button>
</form>
<a href='/' class='btn-back' style='display:block;text-align:center;padding:12px;color:white;text-decoration:none;border-radius:5px;font-size:16px'>返回WiFi配置</a>
</div>
</body>
</html>
)";
    client.println("HTTP/1.1 200 OK");
    client.println("Content-type:text/html");
    client.println("Connection:close");
    client.println();
    client.print(html);
  }
  // 处理POST /save-cities请求
  else if (request.indexOf("POST /save-cities") >= 0 && body.length() > 0) {
    Serial.println("=== Processing POST /save-cities ===");
    Serial.println("Body: [" + body + "]");
    
    // 解析表单数据中的city0, city1, city2, city3
    for (int i = 0; i < 4; i++) {
      String key = "city" + String(i) + "=";
      int start = body.indexOf(key);
      if (start >= 0) {
        start += key.length();
        int end = body.indexOf("&", start);
        if (end < 0) end = body.length();
        String city = body.substring(start, end);
        urlDecode(city);
        if (city.length() > 0) {
          userCities[i] = city;
          Serial.println("City " + String(i) + ": " + city);
        }
      }
    }
    
    saveCityConfig();
    
    String html = R"(
<!DOCTYPE html>
<html><head><meta charset='UTF-8'>
<title>保存成功</title>
<style>body{font-family:Arial;text-align:center;padding:50px}
h2{color:#4CAF50}p{font-size:18px}</style>
</head><body>
<h2>城市配置已保存!</h2>
<p>请返回设备，按K4键回到天气页面</p>
</body></html>
)";
    client.println("HTTP/1.1 200 OK");
    client.println("Content-type:text/html");
    client.println("Connection:close");
    client.println();
    client.print(html);
  }
  
  delay(10);
  client.stop();
  Serial.println("Client disconnected");
}

// URL解码函数
void urlDecode(String &str) {
  str.replace("+", " ");
  str.replace("%20", " ");
  str.replace("%21", "!");
  str.replace("%22", "\"");
  str.replace("%23", "#");
  str.replace("%24", "$");
  str.replace("%25", "%");
  str.replace("%26", "&");
  str.replace("%27", "'");
  str.replace("%28", "(");
  str.replace("%29", ")");
  str.replace("%2A", "*");
  str.replace("%2B", "+");
  str.replace("%2C", ",");
  str.replace("%2F", "/");
  str.replace("%3A", ":");
  str.replace("%3B", ";");
  str.replace("%3C", "<");
  str.replace("%3D", "=");
  str.replace("%3E", ">");
  str.replace("%3F", "?");
  str.replace("%40", "@");
  str.trim();
}

// ========== 主菜单 ==========
void showMenu() {
  tft.fillScreen(TFT_BLACK);
  drawCN(50, 5, "功能", TFT_CYAN, TFT_BLACK);

  for (int i = 0; i < menuCount; i++) {
    int y = 35 + i * 30;
    if (i == menuIndex) {
      tft.fillRect(0, y - 2, 160, 22, TFT_DARKGREY);
      drawCN(40, y, menuItems[i], TFT_YELLOW, TFT_DARKGREY);
    } else {
      drawCN(40, y, menuItems[i], TFT_WHITE, TFT_BLACK);
    }
  }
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
  http.begin("https://uapis.cn/api/v1/misc/weather?city=" + String(city));
  int httpCode = http.GET();

  Serial.print("[Weather] HTTP Code: ");
  Serial.println(httpCode);

  if (httpCode == 200) {
    String payload = http.getString();
    http.end();
    Serial.print("[Weather] Response: ");
    Serial.println(payload);

    StaticJsonDocument<1024> doc;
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
  weatherCache[index].valid = false;
  return false;
}

void fetchAllWeather() {
  tft.fillScreen(TFT_BLACK);
  drawCN(5, 5, "正在获取", TFT_YELLOW, TFT_BLACK);

  for (int i = 0; i < cityCount; i++) {
    drawCN(5, 25 + i * 16, userCities[i].c_str(), TFT_WHITE, TFT_BLACK);
    if (fetchWeather(userCities[i].c_str(), i)) {
      tft.setCursor(40, 27 + i * 16);
      tft.setTextColor(TFT_GREEN, TFT_BLACK);
      tft.setTextSize(1);
      tft.print("OK");
    }
    delay(300);
  }
  lastRefresh = millis();
}

void showWeather() {
  tft.fillScreen(TFT_BLACK);

  if (!weatherCache[currentCity].valid) {
    drawCN(30, 50, "获取失败", TFT_RED, TFT_BLACK);
    return;
  }

  // === 顶部标题栏 ===
  tft.fillRect(0, 0, 160, 38, TFT_BLACK);
  drawCN(4, 5, userCities[currentCity].c_str(), TFT_CYAN, TFT_BLACK, 2);

  struct tm timeinfo;
  if (getLocalTime(&timeinfo)) {
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(1);
    // 时间（上行）
    tft.setCursor(130, 5);
    tft.printf("%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
    // 日期（下行）
    tft.setCursor(130, 17);
    tft.printf("%02d/%02d", timeinfo.tm_mon + 1, timeinfo.tm_mday);
  }

  // === 分隔线 ===
  tft.drawFastHLine(0, 38, 160, TFT_WHITE);

  // === 左侧区域：天气描述(放大) + 风力 ===
  String weatherStr = weatherCache[currentCity].weather;
  // 计算中文字符数（UTF-8编码，每个中文字符3字节）
  int charCount = 0;
  for (int i = 0; i < weatherStr.length(); i++) {
    if ((weatherStr[i] & 0xC0) != 0x80) charCount++;
  }
  Serial.print("[Weather] Str: ");
  Serial.print(weatherStr);
  Serial.print(" Length: ");
  Serial.print(weatherStr.length());
  Serial.print(" Chars: ");
  Serial.println(charCount);
  int weatherScale = (charCount > 3) ? 1 : 2;
  Serial.print("[Weather] Scale: ");
  Serial.println(weatherScale);
  drawCN(4, 44, weatherStr.c_str(), TFT_WHITE, TFT_BLACK, weatherScale);

// 风力
  drawCN(4, 84, "风力", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(36, 86);
  tft.print(weatherCache[currentCity].windPower);

  // 风向
  drawCN(4, 100, "风向", TFT_WHITE, TFT_BLACK);
  drawCN(36, 100, weatherCache[currentCity].windDir.c_str(), TFT_GREEN, TFT_BLACK);

  // === 右侧区域：温度大字 + 湿度(温度下方) ===
  tft.drawFastVLine(85, 40, 80, TFT_WHITE);

  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setTextSize(3);
  tft.setCursor(90, 50);
  tft.print(weatherCache[currentCity].temperature);
  int tempX = tft.getCursorX();
  tft.drawCircle(tempX + 2, 52, 3, TFT_YELLOW);
  tft.setCursor(tempX + 8, 50);
  tft.print("C");

// 湿度（温度下方）
  tft.drawFastHLine(90, 80, 60, TFT_WHITE);
  drawCN(90, 84, "湿度", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(90, 102);
  tft.print(weatherCache[currentCity].humidity);
  tft.print("%");

  }

void showWifiInfo() {
  tft.fillScreen(TFT_BLACK);

  drawCN(50, 3, "WiFi", TFT_CYAN, TFT_BLACK);
  drawCN(98, 3, "信息", TFT_CYAN, TFT_BLACK);
  tft.drawFastHLine(0, 22, 160, TFT_DARKGREY);

  drawCN(2, 28, "名称", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(36, 30);
  tft.print(WiFi.SSID().c_str());

  drawCN(2, 44, "密码", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(36, 46);
  tft.print(wifiPassword);

  drawCN(2, 60, "地址", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(36, 62);
  tft.print(WiFi.localIP().toString());

  drawCN(2, 76, "信号", TFT_WHITE, TFT_BLACK);
  int rssi = WiFi.RSSI();
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(36, 78);
  tft.print(rssi);
  tft.print("dBm ");
  if (rssi > -50) { drawCN(100, 76, "强", TFT_GREEN, TFT_BLACK); }
  else if (rssi > -70) { drawCN(100, 76, "中", TFT_YELLOW, TFT_BLACK); }
  else { drawCN(100, 76, "弱", TFT_RED, TFT_BLACK); }

  tft.drawFastHLine(0, 92, 160, TFT_DARKGREY);

  drawCN(2, 96, "时间", TFT_WHITE, TFT_BLACK);
  struct tm timeinfo;
  if (getLocalTime(&timeinfo)) {
    tft.setTextColor(TFT_YELLOW, TFT_BLACK);
    tft.setTextSize(2);
    tft.setCursor(36, 96);
    tft.printf("%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  }

  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(2, 128);
  tft.print("K4:Back");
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

void showAPConfigPage() {
  tft.fillScreen(TFT_BLACK);
  drawCN(50, 3, "WiFi", TFT_CYAN, TFT_BLACK);
  drawCN(98, 3, "配网", TFT_CYAN, TFT_BLACK);
  tft.drawFastHLine(0, 22, 160, TFT_DARKGREY);

  drawCN(2, 28, "连接", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(36, 30);
  tft.print("ESP32");

  drawCN(2, 48, "地址", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(36, 50);
  tft.print(WiFi.softAPIP().toString());

  tft.drawFastHLine(0, 70, 160, TFT_DARKGREY);

  drawCN(2, 76, "功能", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(2, 92);
  tft.print("1. Phone connect ESP32");
  tft.setCursor(2, 104);
  tft.print("2. Open browser, visit:");
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(2, 116);
  tft.print("http://192.168.4.1");

  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setCursor(2, 128);
  tft.print("K4:Back");
}

// ========== 城市选择热点页面 ==========
void showCityHotspotPage() {
  tft.fillScreen(TFT_BLACK);
  drawCN(30, 3, "城市", TFT_CYAN, TFT_BLACK);
  drawCN(78, 3, "选择", TFT_CYAN, TFT_BLACK);
  tft.drawFastHLine(0, 22, 160, TFT_DARKGREY);

  drawCN(2, 28, "连接", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(36, 30);
  tft.print("ESP32-City");

  drawCN(2, 48, "地址", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.setCursor(36, 50);
  tft.print(WiFi.softAPIP().toString());

  tft.drawFastHLine(0, 70, 160, TFT_DARKGREY);

  drawCN(2, 76, "功能", TFT_WHITE, TFT_BLACK);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setTextSize(1);
  tft.setCursor(2, 92);
  tft.print("1. Phone connect ESP32-City");
  tft.setCursor(2, 102);
  tft.print("2. Open browser, visit:");
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setCursor(2, 112);
  tft.print("http://192.168.4.1/cities");

  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.setCursor(2, 128);
  tft.print("K4:Back");
}

// ========== setup ==========
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== ESP32 ===");

  for (int i = 0; i < 4; i++) pinMode(btnPins[i], INPUT_PULLUP);
  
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
    drawCN(5, 10, "正在连接", TFT_WHITE, TFT_BLACK);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.setTextSize(1);
    tft.setCursor(5, 30);
    tft.print(wifiSsid);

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
      drawCN(5, 50, "WiFi", TFT_GREEN, TFT_BLACK);
      tft.setCursor(37, 52);
      tft.print("OK!");
      delay(500);

      configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
      currentState = STATE_WEATHER;
      fetchAllWeather();
      showWeather();
    } else {
      drawCN(5, 50, "连接", TFT_RED, TFT_BLACK);
      drawCN(37, 50, "失败", TFT_RED, TFT_BLACK);
      delay(1000);

      currentState = STATE_AP_CONFIG;
      startAPConfig();
      showAPConfigPage();
    }
  } else {
    drawCN(5, 20, "首次", TFT_YELLOW, TFT_BLACK);
    drawCN(37, 20, "使用", TFT_YELLOW, TFT_BLACK);
    drawCN(5, 40, "请先", TFT_WHITE, TFT_BLACK);
    drawCN(37, 40, "配网", TFT_WHITE, TFT_BLACK);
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

  handleButtons();

if (currentState == STATE_AP_CONFIG || currentState == STATE_CITY_HOTSPOT) {
    handleClient();
  }

  if (currentState == STATE_WIFI_INFO && millis() - lastWifiRefresh > WIFI_REFRESH_INTERVAL) {
    showWifiInfo();
    lastWifiRefresh = millis();
  }

  if (currentState == STATE_WEATHER && millis() - lastTimeRefresh > TIME_REFRESH_INTERVAL) {
    struct tm timeinfo;
    if (getLocalTime(&timeinfo)) {
      tft.setTextColor(TFT_WHITE, TFT_BLACK);
      tft.setTextSize(1);
      // 时间（上行）
      tft.setCursor(130, 5);
      tft.printf("%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
      // 日期（下行）
      tft.setCursor(130, 17);
      tft.printf("%02d/%02d", timeinfo.tm_mon + 1, timeinfo.tm_mday);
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
  // K1 上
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
      Serial.println("[Button] K1 UP pressed");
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
      while (digitalRead(BTN_UP) == LOW) delay(10);
    }
  }

  // K2 下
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
      Serial.println("[Button] K2 DOWN pressed");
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
            drawCN(30, 50, ledOff ? "灯已关闭" : "灯已开启", ledOff ? TFT_RED : TFT_GREEN, TFT_BLACK);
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
          fetchAllWeather();
          showWeather();
        } else if (menuIndex == 1) {
          Serial.println("[Menu] Enter WiFi Info");
          currentState = STATE_WIFI_INFO;
          showWifiInfo();
        } else if (menuIndex == 2) {
          Serial.println("[Menu] Enter AP Config");
          currentState = STATE_AP_CONFIG;
          startAPConfig();
          showAPConfigPage();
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
            tft.fillScreen(TFT_RED);
            drawCN(10, 50, "清除", TFT_WHITE, TFT_RED);
            drawCN(42, 50, "成功", TFT_WHITE, TFT_RED);
            delay(1000);
            ESP.restart();
          }
          delay(10);
        }
        Serial.println("[Menu] Back to menu from AP config");
        currentState = STATE_MENU;
        server.stop();
        WiFi.mode(WIFI_STA);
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
            tft.fillScreen(TFT_RED);
            drawCN(20, 50, "重启中", TFT_WHITE, TFT_RED);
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