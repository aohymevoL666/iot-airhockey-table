#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <WiFi.h>
#include <PubSubClient.h>

// === CẤU HÌNH WI-FI & MQTT ===
const char* WIFI_SSID = "Lazyguitare";
const char* WIFI_PASS = "tintin1234";

const char* MQTT_BROKER = "broker.hivemq.com";
const int MQTT_PORT = 1883;
const char* TOPIC_LIVE = "hcmus/23127531/airhockey/live";
const char* TOPIC_RESULT = "hcmus/23127531/airhockey/result";

WiFiClient espClient;
PubSubClient mqtt(espClient);

// === CẤU HÌNH PHẦN CỨNG ===
LiquidCrystal_I2C lcd(0x27, 16, 2); // Đổi thành 0x3F nếu LCD không hiện chữ
const int PIN_BTN = 4;
const int PIN_SENSOR_A = 18;
const int PIN_SENSOR_B = 19;

const int MATCH_DURATION_SEC = 30; 
const unsigned long GOAL_COOLDOWN = 1500;
const unsigned long BTN_DEBOUNCE = 250;

enum GameState { IDLE, PLAYING, FINISHED };
GameState currentState = IDLE;

int scoreP1 = 0;
int scoreP2 = 0;
int remainingSec = MATCH_DURATION_SEC;

unsigned long lastTickTime = 0;
unsigned long lastBtnTime = 0;
unsigned long lastGoalATime = 0;
unsigned long lastGoalBTime = 0;
unsigned long lastMqttRetry = 0;

// Gửi trạng thái & tỉ số dạng JSON lên MQTT
void publishLiveState() {
  if (!mqtt.connected()) return;

  const char* statusStr = (currentState == PLAYING) ? "PLAYING" : "IDLE";
  char payload[128];
  //{status:__, p1:__, p2:__, remaining:__}
  snprintf(payload, sizeof(payload),
           "{\"status\":\"%s\",\"p1\":%d,\"p2\":%d,\"remaining\":%d}",
           statusStr, scoreP1, scoreP2, remainingSec);

  mqtt.publish(TOPIC_LIVE, payload, true); // retain = true để Web mới mở vẫn thấy trạng thái
  Serial.printf("[MQTT] Da gui: %s\n", payload);
}

void publishResult(){
  if (!mqtt.connected()) return;

  char resultPayload[64];
  //{p1:__,p2:__}
  snprintf(resultPayload, sizeof(resultPayload), "{\"p1\":%d,\"p2\":%d}", scoreP1, scoreP2);
  mqtt.publish(TOPIC_RESULT, resultPayload);
  Serial.printf("[MQTT] Da gui ket qua: %s\n", resultPayload);
}

void connectWiFi() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi");
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("[WIFI] Dang ket noi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.printf("\n[WIFI] Thanh cong! IP: %s\n", WiFi.localIP().toString().c_str());
}

void reconnectMQTT() { 
  if (mqtt.connected()) return;
  if (millis() - lastMqttRetry < 3000) return;
  lastMqttRetry = millis();

  String clientId = "ESP32_AirHockey_" + String(random(1000, 9999));
  Serial.print("[MQTT] Dang ket noi broker...");
  if (mqtt.connect(clientId.c_str())) {
    Serial.println(" Thanh cong!");
    publishLiveState();
  } else {
    Serial.printf(" Loi (rc=%d), thu lai sau 3s\n", mqtt.state());
  }
}

void updateLCD_Idle() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("AIR HOCKEY READY");
  lcd.setCursor(0, 1);
  lcd.print("Press Btn Start ");
}

void updateLCD_Playing() {
  int mins = remainingSec / 60;
  int secs = remainingSec % 60;
  char line1[17], line2[17];

  lcd.setCursor(0, 0);
  snprintf(line1, sizeof(line1), "P1:%-2d      P2:%-2d", scoreP1, scoreP2);
  lcd.print(line1);

  lcd.setCursor(0, 1);
  snprintf(line2, sizeof(line2), "Time: %02d:%02d     ", mins, secs);
  lcd.print(line2);
}

void updateLCD_Finished() {
  lcd.clear();
  char line1[17];
  lcd.setCursor(0, 0);
  snprintf(line1, sizeof(line1), "END! P1:%d - P2:%d", scoreP1, scoreP2);
  lcd.print(line1);
  lcd.setCursor(0, 1);
  lcd.print("Btn: New Match  ");
}

void startNewMatch() {
  scoreP1 = 0;
  scoreP2 = 0;
  remainingSec = MATCH_DURATION_SEC;
  currentState = PLAYING;
  lastTickTime = millis();
  lcd.clear();
  updateLCD_Playing();
  publishLiveState();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BTN, INPUT_PULLUP);
  pinMode(PIN_SENSOR_A, INPUT);
  pinMode(PIN_SENSOR_B, INPUT);

  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();

  connectWiFi();
  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  reconnectMQTT();

  updateLCD_Idle();
}

void loop() {
  if (!mqtt.connected()) {
    reconnectMQTT();
  }
  mqtt.loop();

  unsigned long now = millis();

  // 1. Nút nhấn bắt đầu trận mới
  if (digitalRead(PIN_BTN) == LOW && (now - lastBtnTime > BTN_DEBOUNCE)) {
    lastBtnTime = now;
    if (currentState == IDLE || currentState == FINISHED) {
      startNewMatch();
    }
  }

  // 2. Xử lý trong trận đấu
  if (currentState == PLAYING) {
    if (digitalRead(PIN_SENSOR_A) == LOW && (now - lastGoalATime > GOAL_COOLDOWN)) {
      lastGoalATime = now;
      scoreP2++;
      updateLCD_Playing();
      publishLiveState();
    }

    if (digitalRead(PIN_SENSOR_B) == LOW && (now - lastGoalBTime > GOAL_COOLDOWN)) {
      lastGoalBTime = now;
      scoreP1++;
      updateLCD_Playing();
      publishLiveState();
    }
    // xử lý mỗi giây, làm mới lcd, thời gian còn lại giảm 1 giây
    if (now - lastTickTime >= 1000) {
      lastTickTime = now;
      remainingSec--;
      if (remainingSec <= 0) { //hết trận
        remainingSec = 0;
        currentState = FINISHED;
        updateLCD_Finished();
        publishLiveState();
        publishResult();
        
      } else {
        updateLCD_Playing();
      }
    }
  }
}