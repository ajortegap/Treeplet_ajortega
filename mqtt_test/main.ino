#include <Arduino.h>

#define XPOWERS_CHIP_AXP2101
#include "XPowersLib.h"
#include "utilities.h"

#define TINY_GSM_MODEM_SIM7080
#define TINY_GSM_RX_BUFFER 1024
#define DUMP_AT_COMMANDS

#include <TinyGsmClient.h>
#include <PubSubClient.h>

XPowersPMU PMU;

#ifdef DUMP_AT_COMMANDS
#include <StreamDebugger.h>
StreamDebugger debugger(Serial1, Serial);
TinyGsm modem(debugger);
#else
TinyGsm modem(SerialAT);
#endif

enum {
  MODEM_CATM = 1,
  MODEM_NB_IOT,
  MODEM_CATM_NBIOT,
};

// ===== Cellular config =====
const char *apn = "internet.keepgo.com";
const char gprsUser[] = "";
const char gprsPass[] = "";

// ===== MQTT config =====
const char *mqttHost = "mqtt.treeplet.com";
const int mqttPort = 8883;  // standard MQTT over TLS
const char *mqttUser = "treePletUser";
const char *mqttPass = "treePlet2025";

const char *mqttTopic = "upcAgroTech/sensor1234/soil/humidity";
const char *mqttPayload = "23";

// Secure socket over the SIM7080
TinyGsmClientSecure secureClient(modem, 1);
PubSubClient mqtt(secureClient);

bool waitForNetworkRegistration() {
  Serial.println("Waiting for network registration...");
  unsigned long start = millis();

  while (millis() - start < 120000UL) {
    SIM70xxRegStatus s = modem.getRegistrationStatus();
    if (s == REG_OK_HOME || s == REG_OK_ROAMING) {
      Serial.println("Network registered");
      return true;
    }
    Serial.print(".");
    delay(1000);
  }

  Serial.println("\nNetwork registration timeout");
  return false;
}

bool startModem() {
  Serial.println("Initializing PMU...");

  if (!PMU.begin(Wire, AXP2101_SLAVE_ADDRESS, I2C_SDA, I2C_SCL)) {
    Serial.println("Failed to initialize PMU");
    return false;
  }

  // Same basic power sequence as LilyGO example
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_UNDEFINED) {
    PMU.disableDC3();
    delay(200);
  }

  PMU.setDC3Voltage(3000);   // modem main power
  PMU.enableDC3();

  PMU.setBLDO2Voltage(3300); // antenna/GNSS related rail used by examples
  PMU.enableBLDO2();

  PMU.disableTSPinMeasure();

  Serial1.begin(115200, SERIAL_8N1, BOARD_MODEM_RXD_PIN, BOARD_MODEM_TXD_PIN);
  pinMode(BOARD_MODEM_PWR_PIN, OUTPUT);
  pinMode(BOARD_MODEM_DTR_PIN, OUTPUT);
  pinMode(BOARD_MODEM_RI_PIN, INPUT);

  int retry = 0;
  while (!modem.testAT(1000)) {
    Serial.print(".");
    if (retry++ > 6) {
      digitalWrite(BOARD_MODEM_PWR_PIN, LOW);
      delay(100);
      digitalWrite(BOARD_MODEM_PWR_PIN, HIGH);
      delay(1000);
      digitalWrite(BOARD_MODEM_PWR_PIN, LOW);
      retry = 0;
      Serial.println("\nRetry start modem");
    }
  }

  Serial.println("\nModem started");

  if (modem.getSimStatus() != SIM_READY) {
    Serial.println("SIM not ready");
    return false;
  }

  // Disable RF before changing mode/APN
  modem.sendAT("+CFUN=0");
  if (modem.waitResponse(20000UL) != 1) {
    Serial.println("Failed to disable RF");
    return false;
  }

  // Automatic network mode, force Cat-M because that is what worked for you
  modem.setNetworkMode(2);
  modem.setPreferredMode(MODEM_CATM);

  // APN setup
  modem.sendAT("+CGDCONT=1,\"IP\",\"", apn, "\"");
  if (modem.waitResponse() != 1) {
    Serial.println("Failed to set CGDCONT");
    return false;
  }

  modem.sendAT("+CNCFG=0,1,\"", apn, "\"");
  if (modem.waitResponse() != 1) {
    Serial.println("Failed to set CNCFG");
    return false;
  }

  // Enable RF
  modem.sendAT("+CFUN=1");
  if (modem.waitResponse(20000UL) != 1) {
    Serial.println("Failed to enable RF");
    return false;
  }

  if (!waitForNetworkRegistration()) {
    return false;
  }

  // Activate bearer
  modem.sendAT("+CNACT=0,1");
  if (modem.waitResponse(30000UL) != 1) {
    Serial.println("Failed to activate bearer");
    return false;
  }

  if (!modem.isGprsConnected()) {
    Serial.println("GPRS/data bearer not connected");
    return false;
  }

  Serial.print("Operator: ");
  Serial.println(modem.getOperator());

  Serial.print("Local IP: ");
  Serial.println(modem.localIP());

  Serial.print("Signal quality: ");
  Serial.println(modem.getSignalQuality());

  return true;
}

bool connectMqtt() {
  mqtt.setServer(mqttHost, mqttPort);

  Serial.print("Connecting to MQTT broker ");
  Serial.print(mqttHost);
  Serial.print(":");
  Serial.println(mqttPort);

  // Client ID should be unique per device
  String clientId = "tsim7080-" + modem.getIMEI();

  bool ok = mqtt.connect(clientId.c_str(), mqttUser, mqttPass);

  if (!ok) {
    Serial.print("MQTT connect failed, state=");
    Serial.println(mqtt.state());
    return false;
  }

  Serial.println("MQTT connected");
  return true;
}

void setup() {
  Serial.begin(115200);
  while (!Serial) {}
  delay(3000);

  Serial.println();
  Serial.println("=== MQTT over TLS test ===");

  if (!startModem()) {
    Serial.println("Modem/network setup failed");
    return;
  }

  if (!connectMqtt()) {
    Serial.println("MQTT setup failed");
    return;
  }

  Serial.print("Publishing topic: ");
  Serial.println(mqttTopic);
  Serial.print("Payload: ");
  Serial.println(mqttPayload);

  bool pubOk = mqtt.publish(mqttTopic, mqttPayload);

  if (pubOk) {
    Serial.println("Publish OK");
  } else {
    Serial.println("Publish FAILED");
  }

  mqtt.loop();
  delay(1000);

  mqtt.disconnect();
  secureClient.stop();

  Serial.println("Done");
}

void loop() {
  // Keep empty for the first one-shot publish test
}