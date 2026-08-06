# 🤖 Gesture-Controlled AIoT Autonomous Robot

An end-to-end **AIoT (AI + IoT) Robotics System** powered by Computer Vision (OpenCV), Azure IoT Hub, and ESP32 Microcontroller with real-time Edge Safety logic.

---

## 📹 Live Demo
🎬 **[Watch 13-Second Live Robot Demo Video](https://photos.app.goo.gl/EdDTfH27F2PX71148)**


## 🌟 Key Features
* **Computer Vision (Edge AI):** Real-time hand gesture recognition using Python, OpenCV, and MediaPipe.
* **Cloud Connectivity (IoT):** Secure, low-latency C2D & D2C bidirectional communication over **Azure IoT Hub** via **MQTT (Port 8883)**.
* **Embedded Security:** Automated dynamic **HMAC-SHA256 SAS Token** generation on ESP32 using `mbedtls`.
* **Obstacle Avoidance & Edge Safety:** Non-blocking ultrasonic distance measuring with automatic hard-brake safety lock (< 30 cm).
* **Precision Control:** 90° Servo-assisted directional scanning and differential motor driver control.

---

## 🏗️ System Architecture
