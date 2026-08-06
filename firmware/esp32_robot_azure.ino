#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ESP32Servo.h>
#include <mbedtls/md.h>
#include <mbedtls/base64.h>

// ------- WiFi Configuration -------
const char* ssid     = "iph";
const char* password = "12345678";

// ------- Azure IoT Hub Details -------
const char* mqtt_server = "rajnish-omnisense-hub.azure-devices.net";
const int   mqtt_port   = 8883;
const char* deviceId    = "RajnishRobot";

// 🔑 Primary/Secondary Device Key from Azure IoT Hub Portal
const char* deviceKey   = "device key"; 

String dynamicSasToken = "";

WiFiClientSecure espClient;
PubSubClient client(espClient);

// ------- Motor Pins ------
#define IN1 18
#define IN2 22
#define IN3 21
#define IN4 5

// ------- Servo Motor ------
Servo myservo;
#define SERVO_PIN 27

// ------- Ultrasonic Sensor ------
#define TRIG 4
#define ECHO 15

#define MIN_SAFE_DISTANCE 30 // 🛑 30cm Hard Safety Limit

long frontDist = 400;
unsigned long lastSensorRead = 0;
unsigned long lastTelemetry = 0;
int servoAngle = 90;

// Motor Control Functions
void stopCar() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW); digitalWrite(IN4, LOW);
  Serial.println("🛑 MOTORS STOPPED");
}

void forward() {
  if (frontDist < MIN_SAFE_DISTANCE) {
    Serial.print("🛑 BLOCKED: OBSTACLE INSIDE ");
    Serial.print(MIN_SAFE_DISTANCE);
    Serial.println("cm!");
    stopCar();
    return;
  }
  digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW);  digitalWrite(IN4, HIGH);
  Serial.println("🚗 MOVING FORWARD");
}

void backward() {
  digitalWrite(IN1, LOW);  digitalWrite(IN2, HIGH);
  digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW);
  Serial.println("🚗 MOVING BACKWARD");
}

// Distance Measurement Helper (Optimized Timeout for Fast Response)
long getDistance() {
  digitalWrite(TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG, LOW);

  // Timeout reduced from 25000us to 12000us to avoid blocking the main loop
  long duration = pulseIn(ECHO, HIGH, 12000); 
  if (duration == 0) return 400;
  return (duration * 0.034 / 2);
}

// 📐 90-Degree Precision Turn (Left)
void safeLeftTurn90() {
  Serial.println("📐 SERVO: Scanning Left (180°)...");
  myservo.write(180);
  delay(250);
  
  long leftDist = getDistance();
  Serial.print("🔍 Left Distance: ");
  Serial.print(leftDist);
  Serial.println(" cm");

  if (leftDist < MIN_SAFE_DISTANCE) {
    Serial.print("⚠️ LEFT BLOCKED! Object < ");
    Serial.print(MIN_SAFE_DISTANCE);
    Serial.println("cm. Turn Aborted.");
    stopCar();
  } else {
    Serial.println("🔄 TURNING LEFT ~90°");
    digitalWrite(IN1, LOW);  digitalWrite(IN2, HIGH);
    digitalWrite(IN3, LOW);  digitalWrite(IN4, HIGH);
    delay(450);
    stopCar();
  }
  
  myservo.write(90);
  servoAngle = 90;
}

// 📐 90-Degree Precision Turn (Right)
void safeRightTurn90() {
  Serial.println("📐 SERVO: Scanning Right (0°)...");
  myservo.write(0);
  delay(250);
  
  long rightDist = getDistance();
  Serial.print("🔍 Right Distance: ");
  Serial.print(rightDist);
  Serial.println(" cm");

  if (rightDist < MIN_SAFE_DISTANCE) {
    Serial.print("⚠️ RIGHT BLOCKED! Object < ");
    Serial.print(MIN_SAFE_DISTANCE);
    Serial.println("cm. Turn Aborted.");
    stopCar();
  } else {
    Serial.println("🔄 TURNING RIGHT ~90°");
    digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);
    digitalWrite(IN3, HIGH); digitalWrite(IN4, LOW);
    delay(450);
    stopCar();
  }

  myservo.write(90);
  servoAngle = 90;
}

void forceTimeSync() {
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  struct tm timeinfo;
  int retry = 0;
  Serial.print("⏳ Syncing NTP Time...");
  while (!getLocalTime(&timeinfo) && retry < 20) {
    delay(500);
    Serial.print(".");
    retry++;
  }
  Serial.println("\n⏰ Time Synced!");
}

// 🔐 AUTOMATIC SAS TOKEN GENERATOR FUNCTION
String generateSASToken(String resourceUri, String key, unsigned long ttlInSeconds = 31536000) {
  time_t now;
  time(&now);
  unsigned long expiry = (unsigned long)now + ttlInSeconds;

  String stringToSign = resourceUri + "\n" + String(expiry);

  size_t keyLen = key.length();
  size_t decodedKeyLen;
  unsigned char decodedKey[64];
  mbedtls_base64_decode(decodedKey, sizeof(decodedKey), &decodedKeyLen, (const unsigned char*)key.c_str(), keyLen);

  unsigned char hmacResult[32];
  mbedtls_md_context_t ctx;
  mbedtls_md_type_t md_type = MBEDTLS_MD_SHA256;
  
  mbedtls_md_init(&ctx);
  mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(md_type), 1);
  mbedtls_md_hmac_starts(&ctx, decodedKey, decodedKeyLen);
  mbedtls_md_hmac_update(&ctx, (const unsigned char*)stringToSign.c_str(), stringToSign.length());
  mbedtls_md_hmac_finish(&ctx, hmacResult);
  mbedtls_md_free(&ctx);

  unsigned char encodedSig[100];
  size_t encodedSigLen;
  mbedtls_base64_encode(encodedSig, sizeof(encodedSig), &encodedSigLen, hmacResult, 32);
  encodedSig[encodedSigLen] = '\0';

  String signature = String((char*)encodedSig);
  signature.replace("+", "%2B");
  signature.replace("/", "%2F");
  signature.replace("=", "%3D");

  String token = "SharedAccessSignature sr=" + resourceUri + "&sig=" + signature + "&se=" + String(expiry);
  return token;
}

// 🎯 AZURE COMMAND CALLBACK
void callback(char* topic, byte* payload, unsigned int length) {
  if (length == 0) return;

  String msg = "";
  for (int i = 0; i < length; i++) {
    char c = (char)payload[i];
    if (c != '"' && c != ' ' && c != '\r' && c != '\n') {
      msg += c;
    }
  }

  if (msg.length() == 0) return;
  char cmd = toupper(msg.charAt(0));

  Serial.print("\n📩 COMMAND RECEIVED: ");
  Serial.println(cmd);

  switch (cmd) {
    case 'F': forward();         break;
    case 'B': backward();        break;
    case 'L': safeLeftTurn90();  break;
    case 'R': safeRightTurn90(); break;
    case 'S': stopCar();         break;
    case 'U':
      servoAngle = 90;
      myservo.write(servoAngle);
      Serial.println("📐 SERVO: LOOK CENTER (90°)");
      break;
    case 'D':
      servoAngle = 0;
      myservo.write(servoAngle);
      Serial.println("📐 SERVO: LOOK DOWN (0°)");
      break;
    default:  stopCar();         break;
  }
}

void reconnect() {
  String username = String(mqtt_server) + "/" + String(deviceId) + "/?api-version=2021-04-12";

  while (!client.connected()) {
    Serial.print("Connecting to Azure IoT Hub as ");
    Serial.println(deviceId);

    String uri = String(mqtt_server) + "/devices/" + String(deviceId);
    dynamicSasToken = generateSASToken(uri, deviceKey);
    
    if (client.connect(deviceId, username.c_str(), dynamicSasToken.c_str())) {
      Serial.println("🎉 ✅ CONNECTED TO AZURE IOT HUB!");
      String subTopic = "devices/" + String(deviceId) + "/messages/devicebound/#";
      client.subscribe(subTopic.c_str());
    } else {
      Serial.print("❌ Connection Failed, rc=");
      Serial.println(client.state());
      delay(2000);
    }
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);
  pinMode(TRIG, OUTPUT); pinMode(ECHO, INPUT);

  myservo.attach(SERVO_PIN);
  myservo.write(90);
  stopCar();

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\n✅ WiFi Connected!");

  forceTimeSync();

  espClient.setInsecure();
  client.setBufferSize(2048);
  client.setServer(mqtt_server, mqtt_port);
  client.setCallback(callback);
  
  // ⚡ Low Latency MQTT Settings
  client.setKeepAlive(15);
  client.setSocketTimeout(1);
}

void loop() {
  if (!client.connected()) {
    reconnect();
  }
  client.loop();

  unsigned long now = millis();
  if (now - lastSensorRead > 100) { // Checked every 100ms
    lastSensorRead = now;
    frontDist = getDistance();
    
    if (frontDist < MIN_SAFE_DISTANCE) {
      if (digitalRead(IN1) == HIGH || digitalRead(IN4) == HIGH) { // Stop immediately if any motor pin is driven forward
        Serial.print("🚨 EMERGENCY BRAKE: Obstacle within ");
        Serial.print(MIN_SAFE_DISTANCE);
        Serial.println("cm!");
        stopCar();
      }
    }
  }

  if (now - lastTelemetry > 4000) { // Telemetry interval relaxed slightly to prioritize command processing
    lastTelemetry = now;
    String payload = "{\"front\":" + String(frontDist) + "}";
    String pubTopic = "devices/" + String(deviceId) + "/messages/events/";
    client.publish(pubTopic.c_str(), payload.c_str());
  }
}
