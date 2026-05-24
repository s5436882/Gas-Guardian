// Gas-Guardian System to monitor the storage of Liquefied Petroleum Gas (LPG)
// By Joshua Oram

// Testing Conditions
//
// | Temp | Humidity | Gas (ADC) | Approx LPG | Expected State | Reason                             |
// |------|----------|-----------|------------|----------------|------------------------------------|
// | 25   | 50       | 3000      | ~35 ppm    | IDLE           | Normal conditions                  |
// | 35   | 50       | 3000      | ~35 ppm    | WARNING        | Warm environment                   |
// | 25   | 90       | 3000      | ~35 ppm    | WARNING        | High humidity                      |
// | 25   | 10       | 3000      | ~35 ppm    | WARNING        | Low humidity                       |
// | 25   | 50       | 3839      | ~2000 ppm  | WARNING        | Warning LPG threshold              |
// | 45   | 50       | 3839      | ~2000 ppm  | MEDIUM         | Warning gas + elevated temperature |
// | 25   | 50       | 3899      | ~4000 ppm  | MEDIUM         | Medium LPG threshold               |
// | 55   | 50       | 3899      | ~4000 ppm  | CRITICAL       | Medium gas + overheating           |
// | 25   | 50       | 3959      | ~10000 ppm | CRITICAL       | Critical LPG threshold             |
// | NAN  | 50       | 3000      | ~35 ppm    | FAILSAFE       | Temperature sensor failure         |
// | 25   | NAN      | 3000      | ~35 ppm    | FAILSAFE       | Humidity sensor failure            |
// | 25   | 50       | -50      | Invalid    | FAILSAFE       | Invalid gas reading                |
// | -50  | 50       | 3000      | ~35 ppm    | FAILSAFE       | Invalid temperature                |
// | 25   | 120      | 3000      | ~35 ppm    | FAILSAFE       | Invalid humidity                   |

// Import / Include required library for DHT22 Sensor
#include "DHTesp.h"

// Initialise DHT22 Sensor
DHTesp dhtSensor;

// Variables for Sensors
const int DHT_PIN = 26;
const int MQ_PIN = 35;
int mqValue;

// Output Pins for LED, Buzzer, Relay
const int R_PIN = 32;
const int G_PIN = 33;
const int B_PIN = 25;

const int BUZZER_PIN = 27;
const int RELAY_PIN = 14;

int out_pins[] = {R_PIN, G_PIN, B_PIN, BUZZER_PIN, RELAY_PIN};

// Threshold Values based on Liquefied Petroleum Gas (LPG)
const int WARNING_GAS  = 3839;    // ~2000 ppm
const int MEDIUM_GAS   = 3899;    // ~4000 ppm
const int CRITICAL_GAS = 3959;    // ~10000 ppm

const float WARNING_TEMP  = 35;   // Warm environment
const float MEDIUM_TEMP   = 45;   // Elevated temperature
const float CRITICAL_TEMP = 55;   // Potential overheating concern

const float HIGH_HUMIDITY = 85;   // High humidity reduces MQ2 Sensor accuracy due to increased water vapour in the air
const float LOW_HUMIDITY  = 15;   // Very low humidity may cause less stable/noisier sensor readings

// FSM States
enum SystemState {
  IDLE,
  WARNING,
  MEDIUM,
  CRITICAL,
  FAILSAFE
};

SystemState currentState = IDLE;
SystemState previousState = IDLE;

// Delay Logic
unsigned long stateStartMs = 0;
unsigned long lastSensorReadMs = 0;
unsigned long lastFlashMs = 0;
unsigned long lastBeepMs = 0;

// Booleans for LED flash and Buzzer beep
bool flashOn = false;
bool beepOn = false;

// Function to setup DHT22 Sensor and output pins
void setup() {
  Serial.begin(115200);
  dhtSensor.setup(DHT_PIN, DHTesp::DHT22);

  // Configure all output pins
  for (int i = 0; i < sizeof(out_pins) / sizeof(out_pins[0]); i++) {
    pinMode(out_pins[i], OUTPUT);
    Serial.println("Set Pin Mode for " + String(out_pins[i]) + " to OUTPUT...");
  }

  // Setting the start millis value
  stateStartMs = millis();
}

// Main function
void loop() {
  // Setting current millis value
  unsigned long now = millis();

  // Check if the difference between last sensor read and now is greater than the monitoring delay
  if (now - lastSensorReadMs >= getMonitoringInterval(currentState)) {
    // Setting "now" value to the last sensor read
    lastSensorReadMs = now;

    // Retreiving data from DHT22 Sensor (Temp and Humidity) and MQ2 Sensor (Gas Concentration)
    TempAndHumidity data = dhtSensor.getTempAndHumidity();
    mqValue = analogRead(MQ_PIN);

    // Get the current state based on the values provided by the sensors
    currentState = getState(data.temperature, data.humidity, mqValue);

    // Checks if curent state is different to the previous state / Resets timing and outputs only when transitioning states
    if (currentState != previousState) {

      // Resetting required variables to current values
      stateStartMs = now;
      previousState = currentState;

      // Stopping all LED and Buzzer activity
      flashOn = false;
      beepOn = false;
      noTone(BUZZER_PIN);

      // Advising of state change
      Serial.println("STATE CHANGED TO: " + stateToString(currentState));
    }

    // Writing readings to console  
    printReadings(data.temperature, data.humidity, mqValue, currentState);
  }

  // Applies new state
  applyState(currentState, now);
}

SystemState getState(float temp, float humidity, int gas) {
  // Sensor failure
  if (isnan(temp) || isnan(humidity)) {
    return FAILSAFE;
  }

  // Invalid readings
  if (temp < -40 || temp > 80 || humidity < 0 || humidity > 100 || gas < 0 || gas > 4095) {
    return FAILSAFE;
  }

  // CRITICAL:
  // - LPG estimate is at/above critical level
  // - OR medium gas level combined with overheating
  if (
    gas >= CRITICAL_GAS ||
    (gas >= MEDIUM_GAS && temp >= CRITICAL_TEMP)
  ) {
    return CRITICAL;
  }

  // MEDIUM:
  // - LPG estimate is at/above medium level
  // - OR warning gas level combined with elevated temperature
  if (
    gas >= MEDIUM_GAS ||
    (gas >= WARNING_GAS && temp >= MEDIUM_TEMP)
  ) {
    return MEDIUM;
  }

  // WARNING:
  // - LPG estimate is at/above warning level
  // - OR warm/high-humidity/low-humidity environment may affect safety/reliability
  if (
    gas >= WARNING_GAS ||
    temp >= WARNING_TEMP ||
    humidity >= HIGH_HUMIDITY ||
    humidity <= LOW_HUMIDITY
  ) {
    return WARNING;
  }

  return IDLE;
}

// Function used to apply the required outputs / actions based on state
void applyState(SystemState state, unsigned long now) {
  switch (state) {
    
    // Set RGB to Green - Set Buzzer to produce no tone - Set Relay to ON / Keep emergency shutoff valve open
    case IDLE:
      setRGB(0, 255, 0);
      noTone(BUZZER_PIN);
      digitalWrite(RELAY_PIN, HIGH);
      break;

    // Set RGB to Yellow - Set Buzzer to produce no tone - Set Relay to ON / Keep emergency shutoff valve open
    case WARNING:
      setRGB(255, 255, 0);
      noTone(BUZZER_PIN);
      digitalWrite(RELAY_PIN, HIGH);
      break;

    // Set RGB to Orange - Set Buzzer to produce a low pitched tone every 500 milliseconds - Set Relay to ON / Keep emergency shutoff valve open
    case MEDIUM:
      if (!flashOn) {
        setRGB(255, 80, 0);
        digitalWrite(RELAY_PIN, HIGH);
        flashOn = true;
      }

      if (now - lastBeepMs >= 500) {
        lastBeepMs = now;
        beepOn = !beepOn;

        if (beepOn) {
          tone(BUZZER_PIN, 1000);
        } else {
          noTone(BUZZER_PIN);
        }
      }
      break;

    // Set RGB to Red - Set Buzzer to produce a constant high pitched tone - Set Relay to OFF / Keep emergency shutoff valve closed
    case CRITICAL:
      setRGB(255, 0, 0);
      digitalWrite(RELAY_PIN, LOW);

      if (!beepOn) {
        tone(BUZZER_PIN, 2000);
        beepOn = true;
      }

      break;

    // Set RGB to flash Red every 250 milliseconds - Set Buzzer to produce a constant high pitched tone - Set Relay to OFF / Keep emergency shutoff valve closed
    case FAILSAFE:
      if (now - lastFlashMs >= 250) {
        lastFlashMs = now;
        flashOn = !flashOn;

        setRGB(flashOn ? 255 : 0, 0, 0);
      }

      if (!beepOn) {
        tone(BUZZER_PIN, 2000);
        beepOn = true;
      }

      digitalWrite(RELAY_PIN, LOW);

      break;
  }
}

// Helper function to easily set values for RGB LED
void setRGB(int red, int green, int blue) {
  analogWrite(R_PIN, red);
  analogWrite(G_PIN, green);
  analogWrite(B_PIN, blue);
}

// Returns monitoring interval for current system state
unsigned long getMonitoringInterval(SystemState state) {
  switch (state) {
    case IDLE:     return 2000;   // low-frequency monitoring
    case WARNING:  return 1000;   // medium-frequency monitoring
    case MEDIUM:   return 500;    // high-frequency monitoring
    case CRITICAL: return 250;    // extreme-frequency monitoring
    case FAILSAFE: return 250;    // extreme-frequency monitoring
  }

  // Defaults to FAILSAFE interval if state is not recognised
  return 250;
}

// Function to return the string value based on state
String stateToString(SystemState state) {
  switch (state) {
    case IDLE:     return "IDLE";
    case WARNING:  return "WARNING";
    case MEDIUM:   return "MEDIUM";
    case CRITICAL: return "CRITICAL";
    case FAILSAFE: return "FAILSAFE";
  }

  // Returns "UNKNOWN" if state is not recognised
  return "UNKNOWN";
}

// Function to print sensor readings and state information
void printReadings(float temp, float humidity, int gas, SystemState state) {
  Serial.println("Temp: " + String(temp, 2) + "°C");
  Serial.println("Humidity: " + String(humidity, 1) + "%");
  Serial.println("Gas Concentration: " + String(gas));
  Serial.println("State: " + stateToString(state));
  Serial.println("Time in state: " + String((millis() - stateStartMs) / 1000.0, 2) + "s");
  Serial.println("---");
  Serial.println("");
}