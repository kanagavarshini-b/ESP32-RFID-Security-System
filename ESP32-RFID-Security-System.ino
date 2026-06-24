#define BLYNK_TEMPLATE_ID "TMPLXXX"
#define BLYNK_TEMPLATE_NAME "Security System"
#define BLYNK_AUTH_TOKEN "XXXX"

#include <SPI.h>
#include <MFRC522.h>
#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <Keypad.h>
#include <ESPAsyncWebServer.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// WiFi credentials
const char* ssid = "YOUR_WIFI";
const char* password = "YOUR_PASSWORD";

// RGB LED pins
const int redPin = 14;
const int greenPin = 4;
const int bluePin = 21;

// Create instances of servers
AsyncWebServer securityServer(80);  // Security server on port 80
AsyncWebServer lightingServer(81);  // Lighting server on port 81

// RFID pins
#define SS_PIN 5
#define RST_PIN 22
MFRC522 rfid(SS_PIN, RST_PIN);

// Blynk virtual pins
#define VIRTUAL_PIN V0
#define SECURITY_PIN V1
#define SCREEN_WIDTH 128 // OLED display width, in pixels
#define SCREEN_HEIGHT 32 // OLED display height, in pixels
#define OLED_RESET    -1 // Reset pin # (or -1 if sharing Arduino reset pin)
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// Known RFID tag
const String knownTag = "5377341C";

// Attempt counters
int iA = 0;
const int mA = 5;

// Keypad configuration
const byte ROWS = 4;
const byte COLS = 4;

byte rowPins[ROWS] = {13, 12, 15, 27};
byte colPins[COLS] = {26, 25, 33, 32};

char keys[ROWS][COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};

Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

// Password settings
String inputPassword = "";
const int passwordLength = 4;
String correctPassword = "9177";

// Incorrect password attempts
int incorrectAttempts = 0;
const int maxAttempts = 5;
unsigned long lockoutStartTime = 0;
const unsigned long lockoutDuration = 15000;
bool lockoutActive = false;

// LED pin
const int ledPin = 2;

// Password mode flag
bool passwordMode = false;

// System reset time after unlocking (30 seconds)
const unsigned long resetDelay = 30000;
unsigned long unlockTime = 0;
bool systemUnlocked = false;

// Asynchronous data handling
String sensorData1 = "Place the Card"; // Data for Web1
String sensorData2 = "SYSTEM LOCKED";  // Data for Web2

void setup() {
  Serial.begin(115200);
  SPI.begin();
  Wire.begin(3, 1); 
  rfid.PCD_Init();
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) { 
    Serial.println(F("SSD1306 allocation failed"));
    for(;;);
  }
  display.clearDisplay();
  display.setTextSize(1); 
  display.setTextColor(SSD1306_WHITE);  
  display.setCursor(0,0);
  display.print("System Initializing...");
  display.display();

  // Connect to Wi-Fi
  Serial.println("Connecting to WiFi...");
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected to WiFi");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());

  // Initialize Blynk
  Serial.println("Initializing Blynk...");
  Blynk.config(BLYNK_AUTH_TOKEN);
  Blynk.connect();

  if (Blynk.connected()) {
    Serial.println("Blynk connected");
  } else {
    Serial.println("Blynk connection failed, running offline");
  }

  Blynk.virtualWrite(SECURITY_PIN, "SYSTEM LOCKED");
  Blynk.virtualWrite(VIRTUAL_PIN, "Place the Card");
  display.clearDisplay();
  display.setCursor(0, 0);
  display.println("SYSTEM LOCKED");
  display.display();

  // Set up the security server
  securityServer.on("/update1", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(200, "text/plain", sensorData1);
  });

  securityServer.on("/update2", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(200, "text/plain", sensorData2);
  });

  securityServer.on("/setdata1", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("value")) {
      sensorData1 = request->getParam("value")->value();
      Blynk.virtualWrite(VIRTUAL_PIN, sensorData1);
    }
    request->send(200, "text/plain", "Data for Web1 received");
  });

  securityServer.on("/setdata2", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("value")) {
      sensorData2 = request->getParam("value")->value();
      Blynk.virtualWrite(SECURITY_PIN, sensorData2);
    }
    request->send(200, "text/plain", "Data for Web2 received");
  });

  securityServer.begin();

  // Set up the lighting server
  lightingServer.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
    String response = "RGB Controller<br>";
    response += "Set RGB values using the following URL format:<br>";
    response += "/set?red=<value>&green=<value>&blue=<value><br>";
    response += "Values should be between 0 and 255.";
    request->send(200, "text/html", response);
  });

  lightingServer.on("/set", HTTP_GET, [](AsyncWebServerRequest *request) {
    if (request->hasParam("red") && request->hasParam("green") && request->hasParam("blue")) {
      int redBrightness = 255 - (request->getParam("red")->value().toInt());
      int greenBrightness = 255 - (request->getParam("green")->value().toInt());
      int blueBrightness = 255 - (request->getParam("blue")->value().toInt());

      // Update LED colors
      analogWrite(redPin, redBrightness);
      analogWrite(greenPin, greenBrightness);
      analogWrite(bluePin, blueBrightness);

      String response = "RGB values updated:<br>";
      response += "Red: " + String(redBrightness) + "<br>";
      response += "Green: " + String(greenBrightness) + "<br>";
      response += "Blue: " + String(blueBrightness) + "<br>";
      request->send(200, "text/html", response);
    } else {
      request->send(400, "text/html", "Missing parameters. Use /set?red=<value>&green=<value>&blue=<value>");
    }
  });

  lightingServer.begin();

  // Initialize keypad
  for (int i = 0; i < ROWS; i++) {
    pinMode(rowPins[i], INPUT);
  }
  for (int i = 0; i < COLS; i++) {
    pinMode(colPins[i], OUTPUT);
    digitalWrite(colPins[i], HIGH);
  }

  pinMode(ledPin, OUTPUT);
  digitalWrite(ledPin, LOW);
}

void loop() {
  if (Blynk.connected()) {
    Blynk.run();
  } else {
    Serial.println("Blynk not connected, skipping Blynk.run()");
  }

  if (systemUnlocked) {
    if (millis() - unlockTime >= resetDelay) {
      systemUnlocked = false;
      Serial.println("System locked.");
      Blynk.virtualWrite(V1, "SYSTEM LOCKED");
      Blynk.virtualWrite(VIRTUAL_PIN, "Place the Card");
      sensorData1 = "Place the Card";  // Update data for Web1
      sensorData2 = "SYSTEM LOCKED";  // Update data for Web2
      passwordMode = false;
      inputPassword = "";  // Clear inputPassword after system reset

      // Ensure LED is off after reset
      digitalWrite(ledPin, LOW);
       display.clearDisplay();
      display.setCursor(0, 0);
      display.println("SYSTEM LOCKED");
      display.display();
    }
    return;  // Skip the rest of the loop while waiting for reset
  }

  if (!passwordMode) {
    // Handle RFID card reading
    if (!rfid.PICC_IsNewCardPresent()) {
      delay(50);  // Small delay to allow time for new card detection
      return;
    }

    if (!rfid.PICC_ReadCardSerial()) {
      Serial.println("Failed to read card");
      return;
    }

    String tag = "";
    for (byte i = 0; i < rfid.uid.size; i++) {
      tag += String(rfid.uid.uidByte[i] < 0x10 ? "0" : "");
      tag += String(rfid.uid.uidByte[i], HEX);
    }
    tag.toUpperCase();

    Serial.print("Tag: ");
    Serial.println(tag);

    if (tag == knownTag) {
      Serial.println("Tag is correct");
      Blynk.virtualWrite(VIRTUAL_PIN, "Tag is correct");
      sensorData1 = "Tag is correct";
      delay(3000);
      Serial.println("Enter the password:");
      Blynk.virtualWrite(VIRTUAL_PIN, "Enter the password");
      sensorData1 = "Enter the password";
      iA = 0;
      passwordMode = true; // Enable password input mode
    } else {
      Serial.println("Tag is incorrect");
      Blynk.virtualWrite(VIRTUAL_PIN, "Tag is incorrect");
      sensorData1 = "Tag is incorrect";
      iA++;

      if (iA >= mA) {
        Serial.println("Too many incorrect attempts. Waiting for 15 seconds...");
        Blynk.virtualWrite(VIRTUAL_PIN, "Too many incorrect attempts. Waiting for 15 seconds...");
        sensorData1 = "Too many incorrect attempts. Waiting for 15 seconds...";
        delay(15000);
        iA = 0;
        Serial.println("System reset. You can try again.");
        Blynk.virtualWrite(VIRTUAL_PIN, "System reset. You can try again.");
        sensorData1 = "System reset. You can try again.";
      }
    }

    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
  } else {
    // Handle password input
    if (!lockoutActive) {
      char key = keypad.getKey();
      if (key) {
        if (inputPassword.length() < passwordLength) {
          inputPassword += key;
          Serial.print(key);  // Print the entered key
          Blynk.virtualWrite(V0, inputPassword);  // Displaying entered password on Blynk
          sensorData1 = inputPassword;
        }

        if (inputPassword.length() == passwordLength) {
          Serial.println();
          Serial.print("Password entered: ");
          Serial.println(inputPassword);

          if (inputPassword == correctPassword) {
            Serial.println("Password Correct!");
            Blynk.virtualWrite(V0, "Password Correct!");
            Blynk.virtualWrite(V1, "SYSTEM UNLOCKED");
            sensorData1 = "Password Correct!";
            sensorData2 = "SYSTEM UNLOCKED";
            display.clearDisplay();
            display.setCursor(0, 0);
            display.println("SYSTEM UNLOCKED");
            display.display();

            // Turn the LED on
            digitalWrite(ledPin, HIGH);
            delay(5000);  // Keep unlocked for 5 seconds
            // Turn the LED off
            digitalWrite(ledPin, LOW);

            incorrectAttempts = 0;  // Reset attempts
            passwordMode = false;  // Reset password mode after correct entry
            systemUnlocked = true;  // Mark system as unlocked
            unlockTime = millis();  // Record the time of unlocking
          } else {
            Serial.println("Incorrect Password");
            Blynk.virtualWrite(V0, "Incorrect Password");
            sensorData1 = "Incorrect Password";
            incorrectAttempts++;

            if (incorrectAttempts >= maxAttempts) {
              Serial.println("Too many incorrect attempts. Locking system.");
              Blynk.virtualWrite(V0, "Too many incorrect attempts. Locking system.");
              sensorData1 = "Too many incorrect attempts. Locking system.";
              lockoutActive = true;
              lockoutStartTime = millis();
            }
          }

          inputPassword = "";  // Clear inputPassword after attempt (correct or incorrect)
        }
      }
    }

    if (lockoutActive && millis() - lockoutStartTime >= lockoutDuration) {
      lockoutActive = false;
      incorrectAttempts = 0;
      Serial.println("Lockout period ended. You can try again.");
      Blynk.virtualWrite(V0, "Lockout period ended. You can try again.");
      sensorData1 = "Lockout period ended. You can try again.";
    }
  }
}