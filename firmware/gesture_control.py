import cv2
import time
import base64
import hmac
import hashlib
import urllib.parse
import requests
import threading
import mediapipe as mp

# ------- AZURE DETAILS -------
IOTHUB_NAME = "rajnish-omnisense-hub"
DEVICE_ID = "RajnishRobot"
KEY_NAME = "iothubowner"
SHARED_KEY = "YOUR_AZURE_IOTHUB_SHARED_KEY"

# Dynamic SAS Token Generation Function
def generate_sas_token(uri, key, policy_name, expiry_in_seconds=3600):
    ttl = int(time.time()) + expiry_in_seconds
    sign_key = urllib.parse.quote_plus(uri) + "\n" + str(ttl)
    signature = base64.b64encode(
        hmac.new(base64.b64decode(key), sign_key.encode('utf-8'), hashlib.sha256).digest()
    ).decode('utf-8')
    return f"SharedAccessSignature sr={urllib.parse.quote_plus(uri)}&sig={urllib.parse.quote_plus(signature)}&se={ttl}&skn={policy_name}"

# Fast Persistent HTTP Session
http_session = requests.Session()

last_cmd = ""
last_send_time = 0
is_sending = False

def send_azure_worker(cmd):
    """Background thread to handle Azure API calls without slowing down camera"""
    global last_cmd, last_send_time, is_sending
    try:
        uri = f"{IOTHUB_NAME}.azure-devices.net"
        sas_token = generate_sas_token(uri, SHARED_KEY, KEY_NAME)
        c2d_url = f"https://{IOTHUB_NAME}.azure-devices.net/devices/{DEVICE_ID}/messages/devicebound?api-version=2021-04-12"
        headers = {
            "Authorization": sas_token,
            "Content-Type": "application/json; charset=utf-8",
            "Connection": "keep-alive"
        }
        
        # Optimized timeout (1.5s connect, 3.0s read) to eliminate timeout logs
        response = http_session.post(c2d_url, data=f'"{cmd}"', headers=headers, timeout=(1.5, 3.0))
        if response.status_code in [200, 201, 204]:
            print(f"⚡ SENT TO AZURE -> [{cmd}]")
            last_cmd = cmd
            last_send_time = time.time()
    except requests.exceptions.Timeout:
        # Ignore network timeouts silently to keep terminal clean
        pass
    except Exception as e:
        print(f"⚠️ Network Error: {e}")
    finally:
        is_sending = False

def send_azure_c2d_cmd(cmd):
    global last_cmd, last_send_time, is_sending
    
    if is_sending:
        return
    
    # Send if gesture changes OR send heartbeat every 1.0 second
    if cmd != last_cmd or (time.time() - last_send_time > 1.0):
        is_sending = True
        threading.Thread(target=send_azure_worker, args=(cmd,), daemon=True).start()

# MediaPipe Setup
mp_hands = mp.solutions.hands
mp_draw = mp.solutions.drawing_utils
hands = mp_hands.Hands(
    max_num_hands=1,
    model_complexity=0,  # Fast processing mode
    min_detection_confidence=0.5,
    min_tracking_confidence=0.5
)

# OpenCV Camera Setup (Default built-in webcam)
cap = cv2.VideoCapture(0)
cap.set(cv2.CAP_PROP_FRAME_WIDTH, 640)
cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 480)

print("\n🚀 OMNISENSE AI GLOVE CONTROLLER READY!")
print("🖐️ Open Palm                       --> FORWARD (F)")
print("✊ Fist                            --> STOP (S)")
print("✌️ 2 Fingers (Index + Middle)      --> BACKWARD (B)")
print("👈 Index Left                      --> LEFT (L)")
print("👉 Index Right                     --> RIGHT (R)")
print("Press 'q' in camera window to Quit.\n")

while cap.isOpened():
    ret, frame = cap.read()
    if not ret:
        print("❌ Camera error")
        break

    frame = cv2.flip(frame, 1)
    rgb_frame = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
    results = hands.process(rgb_frame)
    current_cmd = "S"  # Default Safety State

    if results.multi_hand_landmarks:
        for hand_lms in results.multi_hand_landmarks:
            mp_draw.draw_landmarks(frame, hand_lms, mp_hands.HAND_CONNECTIONS)
            landmarks = hand_lms.landmark
            
            # Finger open detection logic
            index_open  = landmarks[8].y  < landmarks[6].y
            middle_open = landmarks[12].y < landmarks[10].y
            ring_open   = landmarks[16].y < landmarks[14].y
            pinky_open  = landmarks[20].y < landmarks[18].y

            open_count = sum([index_open, middle_open, ring_open, pinky_open])

            # Gesture Mapping Rules
            if open_count >= 3:
                current_cmd = "F"  # Forward
            elif open_count == 0:
                current_cmd = "S"  # Stop
            elif index_open and middle_open and not ring_open and not pinky_open:
                current_cmd = "B"  # Backward (Victory / 2 fingers)
            elif index_open and open_count == 1:
                if landmarks[8].x < landmarks[5].x - 0.08:
                    current_cmd = "L"  # Left
                elif landmarks[8].x > landmarks[5].x + 0.08:
                    current_cmd = "R"  # Right

            send_azure_c2d_cmd(current_cmd)
            cv2.putText(frame, f"CMD: {current_cmd}", (20, 50),
                        cv2.FONT_HERSHEY_SIMPLEX, 1, (0, 255, 0), 2)
    else:
        # Safety Override: Stop robot if hand is not visible in frame
        send_azure_c2d_cmd("S")
        cv2.putText(frame, "CMD: S (NO HAND)", (20, 50),
                    cv2.FONT_HERSHEY_SIMPLEX, 1, (0, 0, 255), 2)

    cv2.imshow("OmniSense AI Gesture Controller", frame)
    if cv2.waitKey(1) & 0xFF == ord('q'):
        break

cap.release()
cv2.destroyAllWindows()
