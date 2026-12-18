// ESP32 rental timer over MQTT (EMQX Cloud, TLS)
// Built-in LED (GPIO 2) stands in for the relay. When the relay works,
// change OUTPUT_PIN and the two LEVEL constants (STEP 5).
//
// Library needed: "PubSubClient" by Nick O'Leary (Arduino Library Manager)

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>

// =====================================================================
// STEP 1: WiFi (2.4 GHz only)
// =====================================================================
const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

// =====================================================================
// STEP 2: EMQX broker details (from the EMQX console / web team)
// =====================================================================

const char* MQTT_HOST = "t066619f.ala.asia-southeast1.emqxsl.com";  // <-- your host
const int   MQTT_PORT = 8883;                                    // TLS port
const char* MQTT_USER = "YOUR_DEVICE_USER";                                 // <-- device user
const char* MQTT_PASS = "YOUR_DEVICE_PASSWORD";                       // <-- device password

// =====================================================================
// STEP 3: TLS certificate
// 1 = skip certificate check (TEST ONLY).  0 = verify using EMQX_CA below.
// =====================================================================
#define USE_INSECURE_FOR_TEST 1

const char* EMQX_CA = R"EOF(
-----BEGIN CERTIFICATE-----
PASTE THE FULL TEXT OF THE EMQX CA CERTIFICATE FILE HERE
-----END CERTIFICATE-----
)EOF";

// =====================================================================
// STEP 4: Topics and payload (exactly as the web team defined them)
// Expected command payloads:
//   {"action":"start","duration":600}
//   {"action":"stop"}
// =====================================================================
//const char* TOPIC_CMD    = "rental/car01/cmd";      // web app -> ESP32
//const char* TOPIC_STATUS = "rental/car01/status";   // ESP32 -> web app
//const char* TOPIC_ONLINE = "rental/car01/online";   // "online"/"offline"

const char* TOPIC_CMD    = "carmana/vehicle/CM-2FE12D09/command";   // web app -> ESP32
const char* TOPIC_STATUS = "carmana/vehicle/CM-2FE12D09/status";    // ESP32 -> web app
const char* TOPIC_ONLINE = "carmana/vehicle/CM-2FE12D09/online";    // "online"/"offline"

// If the web app sends duration in MINUTES, set this to 60.
// If it sends SECONDS, keep it at 1.
#define DURATION_MULTIPLIER 1

const unsigned long MAX_DURATION_S = 43200;   // 12 hours
// =====================================================================
// STEP 5: Output pin (LED now, relay later)
// =====================================================================

//Back on C3 Super Mini (LED GPIO8, active LOW):
#define OUTPUT_PIN 4
const int LEVEL_ON  = LOW;
const int LEVEL_OFF = HIGH;

//Classic ESP32 (blue LED on GPIO2, active HIGH):

//#define OUTPUT_PIN 2
//const int LEVEL_ON  = HIGH;
//const int LEVEL_OFF = LOW;
// ---------------------------------------------------------------------
// Nothing below needs editing
// ---------------------------------------------------------------------
WiFiClientSecure net;
PubSubClient mqtt(net);

bool running = false;
unsigned long endAtMs = 0;
unsigned long lastReconnectMs = 0;
unsigned long lastStatusMs = 0;

void setOutput(bool on) {
  digitalWrite(OUTPUT_PIN, on ? LEVEL_ON : LEVEL_OFF);
}

void publishStatus() {
  if (!mqtt.connected()) return;
  String s;
  if (running) {
    unsigned long remaining = (endAtMs - millis()) / 1000;
    s = "{\"state\":\"on\",\"remaining\":" + String(remaining) + "}";
  } else {
    s = "{\"state\":\"off\"}";
  }
  mqtt.publish(TOPIC_STATUS, s.c_str(), true);   // retained
  lastStatusMs = millis();
}

void startSession(unsigned long seconds) {
  if (seconds == 0) seconds = 10;
  if (seconds > MAX_DURATION_S) seconds = MAX_DURATION_S;
  endAtMs = millis() + seconds * 1000UL;
  running = true;
  setOutput(true);
  Serial.printf("START for %lu s\n", seconds);
  publishStatus();
}

void stopSession() {
  running = false;
  setOutput(false);
  Serial.println("STOP");
  publishStatus();
}


void applyCommand(bool run, unsigned long seconds) {
  if (run && seconds > 0) {
    if (seconds > MAX_DURATION_S) seconds = MAX_DURATION_S;
    bool wasRunning = running;
    endAtMs = millis() + seconds * 1000UL;   // syncs to the app's remaining time
    running = true;
    setOutput(true);
    if (!wasRunning) {
      Serial.printf("START, remaining %lu s\n", seconds);
      publishStatus();
    }
  } else if (running) {
    stopSession();
  }
}

void onMessage(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  Serial.println("MQTT: " + msg);

  String compact = msg;
  compact.replace(" ", "");

  bool run = compact.indexOf("\"run\":true") >= 0;
  unsigned long remaining = 0;
  int k = compact.indexOf("\"remainingSeconds\"");
  if (k >= 0) {
    int colon = compact.indexOf(':', k);
    if (colon >= 0) remaining = (unsigned long)compact.substring(colon + 1).toInt();
  }
  applyCommand(run, remaining);
}



void connectWifi() {
  Serial.print("Connecting WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_11dBm);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.print("\nWiFi OK, IP: ");
  Serial.println(WiFi.localIP());
}

void connectMqtt() {
  String clientId = String("esp32-") + String((uint32_t)ESP.getEfuseMac(), HEX);
  Serial.print("Connecting MQTT... ");
  if (mqtt.connect(clientId.c_str(), MQTT_USER, MQTT_PASS,
                   TOPIC_ONLINE, 1, true, "offline")) {   // Last Will
    Serial.println("OK");
    mqtt.subscribe(TOPIC_CMD);
    mqtt.publish(TOPIC_ONLINE, "online", true);
    publishStatus();
  } else {
    // rc: -2 = cannot reach host/port or TLS failed, 4 = bad user/password,
    //      5 = not authorised
    Serial.printf("failed, rc=%d\n", mqtt.state());
  }
}

  void setup() {
  Serial.begin(115200);
  Serial.println("BOOT OK");

  pinMode(OUTPUT_PIN, OUTPUT);
  setOutput(false);

  connectWifi();
  
  IPAddress ip;
  if (WiFi.hostByName(MQTT_HOST, ip)) {
    Serial.println("DNS OK: " + ip.toString());
  } else {
    Serial.println("DNS FAIL");
  }

  net.setHandshakeTimeout(30);
  Serial.print("TLS test... ");
  if (net.connect(MQTT_HOST, MQTT_PORT)) {
    Serial.println("TLS OK");
    net.stop();
  } else {
    char err[100];
    net.lastError(err, sizeof(err));
    Serial.printf("TLS FAIL: %s\n", err);
  }
  
  pinMode(OUTPUT_PIN, OUTPUT);
  setOutput(false);

  connectWifi();

#if USE_INSECURE_FOR_TEST
  net.setInsecure();
#else
  net.setCACert(EMQX_CA);
#endif

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(512);
  mqtt.setCallback(onMessage);
  mqtt.setSocketTimeout(15);
  net.setHandshakeTimeout(30);
  Serial.println(String("Command topic: ") + TOPIC_CMD);
  Serial.println(String("Status topic : ") + TOPIC_STATUS);
}

void loop() {
  // 1) Timer runs locally, so it ends even if WiFi/MQTT is down
  if (running && (long)(millis() - endAtMs) >= 0) {
    stopSession();
  }

  // 2) Keep WiFi and MQTT alive (retry every 5 s)
  if (WiFi.status() != WL_CONNECTED) {
    if (millis() - lastReconnectMs > 5000) {
      lastReconnectMs = millis();
      WiFi.reconnect();
    }
  } else if (!mqtt.connected()) {
    if (millis() - lastReconnectMs > 5000) {
      lastReconnectMs = millis();
      connectMqtt();
    }
  } else {
    mqtt.loop();
    if (running && millis() - lastStatusMs > 10000) publishStatus();
  }
}
