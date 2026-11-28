#include <SoftwareSerial.h>
#include <EEPROM.h>

SoftwareSerial btSerial(2, 3); // Uno RX = D2 (HC-05 TX), Uno TX = D3 (HC-05 RX)

const int pirPin = 4;
const int buzzerPin = 8;
const int statusLedPin = LED_BUILTIN;

enum SystemState { DISARMED, EXIT_DELAY, ARMED, TRIGGERED };
SystemState currentState = DISARMED;
bool stealthMode = false;

// Timers
unsigned long stateTimer = 0;
unsigned long lastSirenToggle = 0;
unsigned long lastAlertSent = 0;
unsigned long lastBlink = 0;
bool sirenHighState = false;

const unsigned long EXIT_DELAY_MS = 10000;
const unsigned long ALERT_COOLDOWN_MS = 5000;

// Software Clock (synced via Bluetooth "TIME HH:MM:SS")
bool timeSynced = false;
unsigned long syncMillis = 0;
unsigned long syncSecondsOfDay = 0;

// EEPROM Layout (1024 bytes available on Uno R3)
const byte EEPROM_MAGIC = 0xA7;
const int ADDR_MAGIC = 0;
const int ADDR_TOTAL = 2;       // uint32_t (4 bytes)
const int ADDR_LOG_IDX = 6;     // uint8_t  (1 byte)
const int ADDR_LOG_COUNT = 7;   // uint8_t  (1 byte)
const int ADDR_HOURLY = 10;     // 24 * uint16_t = 48 bytes (10..57)
const int ADDR_LOGS = 60;       // 50 entries * 4 bytes = 200 bytes (60..259)
const int MAX_LOGS = 50;

struct LogEntry {
  uint8_t hour;
  uint8_t minute;
  uint8_t second;
  uint8_t synced; // 1 = real clock, 0 = uptime since boot
};

void setup() {
  pinMode(pirPin, INPUT);
  pinMode(buzzerPin, OUTPUT);
  pinMode(statusLedPin, OUTPUT);
  noTone(buzzerPin);

  Serial.begin(9600);
  btSerial.begin(9600);

  initEEPROM();

  playChirp(1400, 100);
  btSerial.println("=== UNO INTRUDER GUARD v3.1 (Passive Buzzer + EEPROM) ===");
  btSerial.println("Tip: Send 'TIME HH:MM:SS' to sync clock. Type HELP (?) for commands.");
}

void loop() {
  unsigned long now = millis();
  handleBluetooth(now);

  switch (currentState) {
    case DISARMED:
      digitalWrite(statusLedPin, LOW);
      break;

    case EXIT_DELAY:
      if (now - lastBlink >= 250) {
        lastBlink = now;
        digitalWrite(statusLedPin, !digitalRead(statusLedPin));
      }
      if (now - stateTimer >= EXIT_DELAY_MS) {
        currentState = ARMED;
        digitalWrite(statusLedPin, HIGH);
        if (!stealthMode) playChirp(1800, 150);
        btSerial.println("[SYSTEM] Exit delay complete -> ARMED");
      }
      break;

    case ARMED:
      digitalWrite(statusLedPin, HIGH);
      if (digitalRead(pirPin) == HIGH) {
        currentState = TRIGGERED;
        lastAlertSent = now;
        recordTriggerEvent();
      }
      break;

    case TRIGGERED:
      if (now - lastBlink >= 100) {
        lastBlink = now;
        digitalWrite(statusLedPin, !digitalRead(statusLedPin));
      }
      if (!stealthMode && (now - lastSirenToggle >= 200)) {
        lastSirenToggle = now;
        sirenHighState = !sirenHighState;
        tone(buzzerPin, sirenHighState ? 1600 : 1050);
      }
      if (digitalRead(pirPin) == HIGH && (now - lastAlertSent >= ALERT_COOLDOWN_MS)) {
        lastAlertSent = now;
        btSerial.println("!!! ALERT: Motion still active !!!");
      }
      break;
  }
}

// --- TIME & EEPROM PERSISTENCE ---

void initEEPROM() {
  if (EEPROM.read(ADDR_MAGIC) != EEPROM_MAGIC) {
    clearStats();
  }
}

void clearStats() {
  EEPROM.update(ADDR_MAGIC, EEPROM_MAGIC);
  uint32_t zero32 = 0;
  EEPROM.put(ADDR_TOTAL, zero32);
  EEPROM.update(ADDR_LOG_IDX, 0);
  EEPROM.update(ADDR_LOG_COUNT, 0);

  uint16_t zero16 = 0;
  for (int h = 0; h < 24; h++) {
    EEPROM.put(ADDR_HOURLY + (h * 2), zero16);
  }
}

void getCurrentTime(uint8_t &h, uint8_t &m, uint8_t &s) {
  unsigned long elapsedSec = (millis() - syncMillis) / 1000;
  unsigned long totalSec = timeSynced ? (syncSecondsOfDay + elapsedSec) : (millis() / 1000);
  totalSec %= 86400UL; // Wrap at 24 hours

  h = totalSec / 3600;
  m = (totalSec % 3600) / 60;
  s = totalSec % 60;
}

void recordTriggerEvent() {
  uint8_t h, m, s;
  getCurrentTime(h, m, s);

  // 1. Increment total count
  uint32_t total = 0;
  EEPROM.get(ADDR_TOTAL, total);
  total++;
  EEPROM.put(ADDR_TOTAL, total);

  // 2. Increment hourly bucket (0..23)
  uint16_t hourCount = 0;
  int hourAddr = ADDR_HOURLY + (h * 2);
  EEPROM.get(hourAddr, hourCount);
  hourCount++;
  EEPROM.put(hourAddr, hourCount);

  // 3. Append timestamp to circular log buffer
  uint8_t idx = EEPROM.read(ADDR_LOG_IDX);
  uint8_t count = EEPROM.read(ADDR_LOG_COUNT);

  LogEntry entry = { h, m, s, (uint8_t)(timeSynced ? 1 : 0) };
  EEPROM.put(ADDR_LOGS + (idx * sizeof(LogEntry)), entry);

  idx = (idx + 1) % MAX_LOGS;
  if (count < MAX_LOGS) count++;

  EEPROM.update(ADDR_LOG_IDX, idx);
  EEPROM.update(ADDR_LOG_COUNT, count);

  // 4. Push alert with timestamp to phone
  btSerial.print("!!! INTRUDER ALERT (#");
  btSerial.print(total);
  btSerial.print(") at ");
  printFormattedTime(h, m, s, timeSynced);
  btSerial.println(" !!!");
}

void printFormattedTime(uint8_t h, uint8_t m, uint8_t s, bool isSynced) {
  if (!isSynced) btSerial.print("+");
  if (h < 10) btSerial.print("0");
  btSerial.print(h);
  btSerial.print(":");
  if (m < 10) btSerial.print("0");
  btSerial.print(m);
  btSerial.print(":");
  if (s < 10) btSerial.print("0");
  btSerial.print(s);
}

// --- COMMAND PARSER & REPORTS ---

void handleBluetooth(unsigned long now) {
  if (!btSerial.available()) return;

  String input = btSerial.readStringUntil('\n');
  input.trim();
  input.toUpperCase();
  if (input.length() == 0) return;

  if (input.startsWith("TIME ")) {
    // Format: TIME HH:MM:SS
    int h = input.substring(5, 7).toInt();
    int m = input.substring(8, 10).toInt();
    int s = input.substring(11, 13).toInt();
    if (h >= 0 && h < 24 && m >= 0 && m < 60 && s >= 0 && s < 60) {
      syncSecondsOfDay = (unsigned long)h * 3600UL + (unsigned long)m * 60UL + (unsigned long)s;
      syncMillis = now;
      timeSynced = true;
      btSerial.print("[CLOCK] Synced to ");
      printFormattedTime(h, m, s, true);
      btSerial.println();
    } else {
      btSerial.println("[ERROR] Use format: TIME HH:MM:SS (e.g. TIME 14:30:00)");
    }
  }
  else if (input == "ARM" || input == "A") {
    noTone(buzzerPin);
    currentState = EXIT_DELAY;
    stateTimer = now;
    if (!stealthMode) playChirp(1200, 100);
    btSerial.println("[SYSTEM] Arming in 10 seconds...");
  }
  else if (input == "DISARM" || input == "D") {
    currentState = DISARMED;
    noTone(buzzerPin);
    if (!stealthMode) {
      playChirp(900, 80);
      delay(60);
      playChirp(600, 120);
    }
    btSerial.println("[SYSTEM] DISARMED.");
  }
  else if (input == "SILENCE" || input == "S") {
    noTone(buzzerPin);
    if (currentState == TRIGGERED) {
      currentState = ARMED;
      btSerial.println("[SYSTEM] Siren muted. Still ARMED.");
    } else {
      btSerial.println("[SYSTEM] Already quiet.");
    }
  }
  else if (input == "STEALTH" || input == "M") {
    stealthMode = !stealthMode;
    noTone(buzzerPin);
    if (!stealthMode) playChirp(1400, 80);
    btSerial.print("[CONFIG] Stealth Mode: ");
    btSerial.println(stealthMode ? "ON" : "OFF");
  }
  else if (input == "TEST" || input == "T") {
    btSerial.println("[TEST] Running buzzer & alert check...");
    playChirp(1500, 250);
    btSerial.println("[TEST] Check complete!");
  }
  else if (input == "HOURLY" || input == "B") {
    printHourlyBreakdown();
  }
  else if (input == "LOGS" || input == "L") {
    printLogs();
  }
  else if (input == "CLEAR" || input == "C") {
    clearStats();
    btSerial.println("[EEPROM] All logs and hourly stats wiped.");
  }
  else if (input == "STATUS" || input == "?") {
    printStatus();
  }
  else if (input == "HELP" || input == "H") {
    printHelp();
  }
  else {
    btSerial.println("[ERROR] Unknown command. Type HELP (?)");
  }
}

void printHourlyBreakdown() {
  uint32_t total = 0;
  EEPROM.get(ADDR_TOTAL, total);

  btSerial.println("=== 24-HOUR TRIGGER BREAKDOWN ===");
  for (int h = 0; h < 24; h++) {
    uint16_t cnt = 0;
    EEPROM.get(ADDR_HOURLY + (h * 2), cnt);
    if (cnt > 0) {
      if (h < 10) btSerial.print("0");
      btSerial.print(h);
      btSerial.print(":00 - ");
      if (h < 10) btSerial.print("0");
      btSerial.print(h);
      btSerial.print(":59 | ");
      btSerial.print(cnt);
      btSerial.print(" ");
      int bars = min((int)cnt, 15);
      for (int b = 0; b < bars; b++) btSerial.print("#");
      btSerial.println();
    }
  }
  btSerial.print("Total Lifetime Triggers: ");
  btSerial.println(total);
  btSerial.println("=================================");
}

void printLogs() {
  uint8_t idx = EEPROM.read(ADDR_LOG_IDX);
  uint8_t count = EEPROM.read(ADDR_LOG_COUNT);

  btSerial.print("=== RECENT EVENTS (Last ");
  btSerial.print(count);
  btSerial.println(") ===");

  if (count == 0) {
    btSerial.println("No events recorded.");
  } else {
    int start = (count < MAX_LOGS) ? 0 : idx;
    for (int i = 0; i < count; i++) {
      int slot = (start + i) % MAX_LOGS;
      LogEntry entry;
      EEPROM.get(ADDR_LOGS + (slot * sizeof(LogEntry)), entry);

      btSerial.print(i + 1);
      btSerial.print(". ");
      printFormattedTime(entry.hour, entry.minute, entry.second, entry.synced == 1);
      btSerial.println(entry.synced ? "" : " (uptime)");
    }
  }
  btSerial.println("================================");
}

void printStatus() {
  uint32_t total = 0;
  EEPROM.get(ADDR_TOTAL, total);
  uint8_t h, m, s;
  getCurrentTime(h, m, s);

  btSerial.println("--- SYSTEM STATUS ---");
  btSerial.print("Clock: ");
  printFormattedTime(h, m, s, timeSynced);
  btSerial.println(timeSynced ? " (Synced)" : " (Unsynced - send TIME HH:MM:SS)");

  btSerial.print("State: ");
  if (currentState == DISARMED) btSerial.println("DISARMED");
  else if (currentState == EXIT_DELAY) btSerial.println("EXIT DELAY");
  else if (currentState == ARMED) btSerial.println("ARMED");
  else if (currentState == TRIGGERED) btSerial.println("TRIGGERED!");

  btSerial.print("Stealth: ");
  btSerial.println(stealthMode ? "ON" : "OFF");
  btSerial.print("Lifetime Triggers: ");
  btSerial.println(total);
  btSerial.println("---------------------");
}

void printHelp() {
  btSerial.println("--- COMMANDS ---");
  btSerial.println("TIME HH:MM:SS - Sync real clock");
  btSerial.println("ARM (A)       - Arm (10s exit delay)");
  btSerial.println("DISARM (D)    - Disarm & mute");
  btSerial.println("SILENCE (S)   - Mute siren, stay armed");
  btSerial.println("STEALTH (M)   - Toggle silent alerts");
  btSerial.println("TEST (T)      - Test buzzer & connection");
  btSerial.println("HOURLY (B)    - 24-hour trigger chart");
  btSerial.println("LOGS (L)      - Last 50 timestamps");
  btSerial.println("CLEAR (C)     - Wipe EEPROM stats");
  btSerial.println("STATUS (?)    - View current status");
  btSerial.println("----------------");
}

void playChirp(int freq, int duration) {
  tone(buzzerPin, freq);
  delay(duration);
  noTone(buzzerPin);
}
    
