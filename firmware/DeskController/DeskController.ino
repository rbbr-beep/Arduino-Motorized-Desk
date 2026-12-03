#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <math.h>

// ======================================================
// ARDUINO UNO - MOTORIZED DESK CONTROLLER
// Joystick + IBT-2 + ACS712 + OLED + MOSFET cooling fan
// ======================================================

// ---------------- PIN ASSIGNMENTS ----------------
const byte JOYSTICK_PIN     = A0;
const byte CURRENT_PIN      = A1;

const byte BOTTOM_LIMIT_PIN = 2;
const byte TOP_LIMIT_PIN    = 3;
const byte JOYSTICK_SW_PIN  = 4;

const byte RPWM_PIN         = 5;  // Motor DOWN
const byte LPWM_PIN         = 6;  // Motor UP
const byte R_EN_PIN         = 7;
const byte L_EN_PIN         = 8;

const byte FAN_PIN          = 9;  // MOSFET fan control
const byte LED_RELAY_PIN    = 10; // Optional LED output

// ---------------- JOYSTICK ----------------
const int JOYSTICK_CENTER   = 514;
const int JOYSTICK_DEADBAND = 50;

// Joystick UP = approximately 0
// Joystick DOWN = approximately 1023

const int MIN_PWM_UP   = 110;
const int MIN_PWM_DOWN = 110;
const int MAX_PWM      = 255;

// ---------------- SOFT START / STOP ----------------
const int PWM_ACCEL_STEP = 3;
const int PWM_DECEL_STEP = 5;
const unsigned long PWM_INTERVAL = 20;

// ---------------- CURRENT SENSOR ----------------
// ACS712 30A version: nominal 66 mV/A
const float ACS712_SENSITIVITY = 0.066;
const float ADC_REFERENCE      = 5.0;

const float CURRENT_LIMIT_A = 20.0;
const unsigned long OVERCURRENT_DELAY = 250;

// ---------------- FAN ----------------
const unsigned long FAN_COOLDOWN_MS = 60000;

// Change to false if your MOSFET module is active LOW
const bool FAN_ACTIVE_HIGH = true;

// ---------------- OLED ----------------
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1

Adafruit_SSD1306 display(
  SCREEN_WIDTH,
  SCREEN_HEIGHT,
  &Wire,
  OLED_RESET
);

const unsigned long DISPLAY_INTERVAL = 150;

// OLED automatic sleep
const unsigned long OLED_TIMEOUT_MS = 30000;

// ---------------- MOTOR STATE ----------------
enum MotorDirection {
  STOPPED = 0,
  MOVING_UP = 1,
  MOVING_DOWN = -1
};

MotorDirection motorDirection = STOPPED;
MotorDirection requestedDirection = STOPPED;

int currentPWM = 0;
int targetPWM = 0;

bool faultActive = false;
bool topLimit = false;
bool bottomLimit = false;

// ---------------- CURRENT MONITORING ----------------
float currentZeroVoltage = 2.5;
float motorCurrent = 0.0;

unsigned long overcurrentStart = 0;

// ---------------- TIMERS ----------------
unsigned long lastPWMUpdate = 0;
unsigned long lastDisplayUpdate = 0;
unsigned long lastActivityTime = 0;
unsigned long lastMotorActivity = 0;

// ---------------- FAN STATE ----------------
bool fanOn = false;

// ---------------- OLED STATE ----------------
bool oledSleeping = false;

// ---------------- OPTIONAL LED STATE ----------------
bool ledOn = false;
bool previousButtonState = HIGH;
unsigned long lastButtonChange = 0;
const unsigned long BUTTON_DEBOUNCE_MS = 40;


// ======================================================
// FAN CONTROL
// ======================================================

void setFan(bool on) {
  fanOn = on;

  digitalWrite(
    FAN_PIN,
    (on == FAN_ACTIVE_HIGH) ? HIGH : LOW
  );
}

void updateFan() {

  // Fan ON whenever motor is actually powered
  if (currentPWM > 0) {
    lastMotorActivity = millis();

    if (!fanOn) {
      setFan(true);
    }

    return;
  }

  // Motor stopped: keep cooling for 60 seconds
  if (fanOn &&
      millis() - lastMotorActivity >= FAN_COOLDOWN_MS) {
    setFan(false);
  }
}


// ======================================================
// CURRENT SENSOR
// ======================================================

void calibrateCurrentSensor() {

  const int samples = 300;
  unsigned long total = 0;

  // Motor must be OFF during calibration
  for (int i = 0; i < samples; i++) {
    total += analogRead(CURRENT_PIN);
    delay(2);
  }

  float averageADC = (float)total / samples;

  currentZeroVoltage =
    averageADC * ADC_REFERENCE / 1023.0;
}

float readCurrent() {

  const int samples = 12;
  unsigned long total = 0;

  for (int i = 0; i < samples; i++) {
    total += analogRead(CURRENT_PIN);
  }

  float averageADC = (float)total / samples;
  float voltage = averageADC * ADC_REFERENCE / 1023.0;

  float amps =
    (voltage - currentZeroVoltage) /
    ACS712_SENSITIVITY;

  return fabs(amps);
}


// ======================================================
// MOTOR CONTROL
// ======================================================

void writeMotorOutputs() {

  // Reversed physical wiring:
  // LPWM = UP
  // RPWM = DOWN

  if (faultActive || currentPWM == 0) {
    analogWrite(LPWM_PIN, 0);
    analogWrite(RPWM_PIN, 0);
    return;
  }

  if (motorDirection == MOVING_UP) {
    analogWrite(RPWM_PIN, 0);
    analogWrite(LPWM_PIN, currentPWM);
  }
  else if (motorDirection == MOVING_DOWN) {
    analogWrite(LPWM_PIN, 0);
    analogWrite(RPWM_PIN, currentPWM);
  }
  else {
    analogWrite(LPWM_PIN, 0);
    analogWrite(RPWM_PIN, 0);
  }
}

void stopMotorImmediately() {

  currentPWM = 0;
  targetPWM = 0;

  motorDirection = STOPPED;
  requestedDirection = STOPPED;

  analogWrite(LPWM_PIN, 0);
  analogWrite(RPWM_PIN, 0);
}


// ======================================================
// LIMIT SWITCHES
// NC SWITCH + INPUT_PULLUP
//
// LOW  = normal, switch closed
// HIGH = limit reached or wire disconnected
// ======================================================

void readLimitSwitches() {

  topLimit =
    digitalRead(TOP_LIMIT_PIN) == HIGH;

  bottomLimit =
    digitalRead(BOTTOM_LIMIT_PIN) == HIGH;
}


// ======================================================
// JOYSTICK CONTROL
// ======================================================

void readJoystick() {

  int joystickValue = analogRead(JOYSTICK_PIN);

  int difference =
    joystickValue - JOYSTICK_CENTER;

  if (abs(difference) <= JOYSTICK_DEADBAND) {

    requestedDirection = STOPPED;
    targetPWM = 0;
    return;
  }

  int magnitude = abs(difference);

  int maximumTravel =
    (difference < 0)
    ? JOYSTICK_CENTER
    : 1023 - JOYSTICK_CENTER;

  magnitude = constrain(
    magnitude,
    JOYSTICK_DEADBAND,
    maximumTravel
  );

  int minimumPWM =
    (difference < 0)
    ? MIN_PWM_UP
    : MIN_PWM_DOWN;

  targetPWM = map(
    magnitude,
    JOYSTICK_DEADBAND,
    maximumTravel,
    minimumPWM,
    MAX_PWM
  );

  targetPWM = constrain(
    targetPWM,
    minimumPWM,
    MAX_PWM
  );

  if (difference < 0) {
    requestedDirection = MOVING_UP;
  }
  else {
    requestedDirection = MOVING_DOWN;
  }

  // Stop movement into an activated limit
  if (requestedDirection == MOVING_UP && topLimit) {
    requestedDirection = STOPPED;
    targetPWM = 0;
  }

  if (requestedDirection == MOVING_DOWN && bottomLimit) {
    requestedDirection = STOPPED;
    targetPWM = 0;
  }
}


// ======================================================
// SOFT START / STOP AND DIRECTION REVERSAL
// ======================================================

void updateMotor() {

  if (faultActive) {
    stopMotorImmediately();
    return;
  }

  // Immediate cutoff at a limit in the travel direction
  if ((motorDirection == MOVING_UP && topLimit) ||
      (motorDirection == MOVING_DOWN && bottomLimit)) {
    stopMotorImmediately();
    return;
  }

  unsigned long now = millis();

  if (now - lastPWMUpdate < PWM_INTERVAL) {
    return;
  }

  lastPWMUpdate = now;

  // Direction reversal: first ramp down to zero
  if (motorDirection != STOPPED &&
      requestedDirection != motorDirection) {

    currentPWM -= PWM_DECEL_STEP;

    if (currentPWM <= 0) {
      currentPWM = 0;
      motorDirection = STOPPED;
    }

    writeMotorOutputs();
    return;
  }

  // Start new direction
  if (motorDirection == STOPPED &&
      requestedDirection != STOPPED) {

    motorDirection = requestedDirection;
    currentPWM = 0;
  }

  if (requestedDirection == STOPPED) {
    targetPWM = 0;
  }

  if (currentPWM < targetPWM) {

    currentPWM += PWM_ACCEL_STEP;

    if (currentPWM > targetPWM) {
      currentPWM = targetPWM;
    }
  }
  else if (currentPWM > targetPWM) {

    currentPWM -= PWM_DECEL_STEP;

    if (currentPWM < targetPWM) {
      currentPWM = targetPWM;
    }
  }

  if (currentPWM <= 0) {
    currentPWM = 0;
    motorDirection = STOPPED;
  }

  writeMotorOutputs();
}


// ======================================================
// OVERCURRENT PROTECTION
// ======================================================

void checkOvercurrent() {

  if (faultActive) {
    return;
  }

  if (currentPWM == 0) {
    overcurrentStart = 0;
    return;
  }

  if (motorCurrent >= CURRENT_LIMIT_A) {

    if (overcurrentStart == 0) {
      overcurrentStart = millis();
    }

    if (millis() - overcurrentStart >=
        OVERCURRENT_DELAY) {

      faultActive = true;
      stopMotorImmediately();
    }
  }
  else {
    overcurrentStart = 0;
  }
}


// ======================================================
// OPTIONAL LED CONTROL
// Joystick pushbutton toggles LED output
// ======================================================

void updateLEDButton() {

  bool buttonState =
    digitalRead(JOYSTICK_SW_PIN);

  if (previousButtonState == HIGH &&
      buttonState == LOW &&
      millis() - lastButtonChange >
      BUTTON_DEBOUNCE_MS) {

    ledOn = !ledOn;
    digitalWrite(
      LED_RELAY_PIN,
      ledOn ? HIGH : LOW
    );

    lastButtonChange = millis();
  }

  previousButtonState = buttonState;
}


// ======================================================
// OLED SLEEP / WAKE
// ======================================================

void updateOledSleep() {

  int joystickValue = analogRead(JOYSTICK_PIN);

  bool joystickActive =
    abs(joystickValue - JOYSTICK_CENTER) >
    JOYSTICK_DEADBAND;

  bool buttonPressed =
    digitalRead(JOYSTICK_SW_PIN) == LOW;

  bool active =
    joystickActive ||
    buttonPressed ||
    currentPWM > 0 ||
    faultActive;

  if (active) {

    lastActivityTime = millis();

    if (oledSleeping) {
      display.ssd1306_command(SSD1306_DISPLAYON);
      oledSleeping = false;
    }
  }
  else if (!oledSleeping &&
           millis() - lastActivityTime >=
           OLED_TIMEOUT_MS) {

    display.ssd1306_command(SSD1306_DISPLAYOFF);
    oledSleeping = true;
  }
}


// ======================================================
// OLED DISPLAY
// ======================================================

void updateDisplay() {

  if (oledSleeping) {
    return;
  }

  if (millis() - lastDisplayUpdate <
      DISPLAY_INTERVAL) {
    return;
  }

  lastDisplayUpdate = millis();

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("DESK CONTROLLER"));

  display.setCursor(0, 12);

  if (faultActive) {
    display.println(F("FAULT: OVERCURRENT"));
  }
  else if (currentPWM == 0) {
    display.println(F("STOPPED"));
  }
  else if (motorDirection == MOVING_UP) {
    display.println(F("MOVING UP"));
  }
  else if (motorDirection == MOVING_DOWN) {
    display.println(F("MOVING DOWN"));
  }

  display.setCursor(0, 24);
  display.print(F("Current: "));
  display.print(motorCurrent, 1);
  display.println(F(" A"));

  display.setCursor(0, 34);
  display.print(F("PWM: "));
  display.print(currentPWM);
  display.println(F("/255"));

  // PWM progress bar
  display.drawRect(0, 44, 128, 9, SSD1306_WHITE);

  int barWidth = map(
    currentPWM, 0, 255, 0, 126
  );

  if (barWidth > 0) {
    display.fillRect(
      1, 45, barWidth, 7, SSD1306_WHITE
    );
  }

  display.setCursor(0, 56);
  display.print(F("TOP:"));
  display.print(topLimit ? F("LIM") : F("OK"));

  display.print(F(" BOT:"));
  display.print(bottomLimit ? F("LIM") : F("OK"));

  display.display();
}


// ======================================================
// SETUP
// ======================================================

void setup() {

  // Ensure MOSFET starts in OFF state
  digitalWrite(
    FAN_PIN,
    FAN_ACTIVE_HIGH ? LOW : HIGH
  );
  pinMode(FAN_PIN, OUTPUT);

  digitalWrite(LED_RELAY_PIN, LOW);
  pinMode(LED_RELAY_PIN, OUTPUT);

  pinMode(TOP_LIMIT_PIN, INPUT_PULLUP);
  pinMode(BOTTOM_LIMIT_PIN, INPUT_PULLUP);
  pinMode(JOYSTICK_SW_PIN, INPUT_PULLUP);

  pinMode(RPWM_PIN, OUTPUT);
  pinMode(LPWM_PIN, OUTPUT);
  pinMode(R_EN_PIN, OUTPUT);
  pinMode(L_EN_PIN, OUTPUT);

  analogWrite(RPWM_PIN, 0);
  analogWrite(LPWM_PIN, 0);

  digitalWrite(R_EN_PIN, HIGH);
  digitalWrite(L_EN_PIN, HIGH);

  Serial.begin(9600);

  Wire.begin();

  if (!display.begin(
        SSD1306_SWITCHCAPVCC, 0x3C)) {

    Serial.println(F("OLED initialization failed"));
  }
  else {

    // Rotate OLED 180 degrees
    display.setRotation(2);

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    display.setCursor(0, 0);
    display.println(F("DESK CONTROLLER"));
    display.println(F("Initializing..."));
    display.display();
  }

  // Calibrate with motor stopped
  calibrateCurrentSensor();

  readLimitSwitches();

  lastActivityTime = millis();

  // Fan initially OFF
  setFan(false);

  Serial.println(F("Desk controller ready"));
}


// ======================================================
// MAIN LOOP
// ======================================================

void loop() {

  readLimitSwitches();

  motorCurrent = readCurrent();

  // Check protection before updating motor output
  checkOvercurrent();

  readJoystick();

  updateMotor();

  // Fan automatically follows motor activity
  updateFan();

  // Optional LED toggle
  updateLEDButton();

  // OLED auto-off after inactivity
  updateOledSleep();

  // Update display
  updateDisplay();
}
