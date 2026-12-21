// ZwackESP32 - a simulated BLE smart trainer for Zwift and other training apps.
//
// Exposes three standard Bluetooth SIG services:
//   * Fitness Machine Service (FTMS, 0x1826): Indoor Bike Data + Control Point
//   * Cycling Power Service   (CPS,  0x1818): power + crank (cadence) + wheel data
//   * Device Information      (DIS,  0x180A)
//
// Simulated power / cadence / speed are set from the USB serial console
// (type "h" + Enter for help). When the app sends an ERG target power and
// ERG-follow is on, the reported power tracks that target like a real trainer.
//
// Default target: Waveshare ESP32-S3-Touch-AMOLED-1.75C (see platformio.ini);
// also builds for classic ESP32 dev boards (env:esp32dev).

#include <Arduino.h>
#include <NimBLEDevice.h>

#include "power.h"
#include "ui.h"

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------
static const char* DEVICE_NAME      = "ZwackESP32";
static const char* MANUFACTURER     = "Zwack DIY";
static const char* MODEL_NUMBER     = "ZwackESP32-1";
// Set from the latest git tag at build time by scripts/version.py.
#ifndef ZWACK_VERSION
#define ZWACK_VERSION "0.0.0-dev"
#endif
static const char* FIRMWARE_VERSION = ZWACK_VERSION;

static const uint32_t NOTIFY_INTERVAL_MS = 1000;  // FTMS + CPS notification period
static const uint32_t SIM_TICK_MS        = 50;    // crank/wheel simulation step

// Ranges advertised to the app (FTMS Supported Power / Resistance Range).
static const int16_t  POWER_MIN_W       = 0;
static const int16_t  POWER_MAX_W       = 2000;
static const uint16_t POWER_INC_W       = 1;
static const int16_t  RESIST_MIN        = 0;     // 0.1 units -> 0.0
static const int16_t  RESIST_MAX        = 1000;  // 0.1 units -> 100.0
static const uint16_t RESIST_INC        = 10;    // 0.1 units -> 1.0

static const float WHEEL_CIRCUMFERENCE_M = 2.096f;  // 700x23c

// ---------------------------------------------------------------------------
// BLE UUIDs (16-bit SIG assigned numbers)
// ---------------------------------------------------------------------------
// Services
#define UUID_FTMS_SERVICE              (uint16_t)0x1826
#define UUID_CPS_SERVICE               (uint16_t)0x1818
#define UUID_DIS_SERVICE               (uint16_t)0x180A
// FTMS characteristics
#define UUID_FTMS_FEATURE              (uint16_t)0x2ACC
#define UUID_INDOOR_BIKE_DATA          (uint16_t)0x2AD2
#define UUID_TRAINING_STATUS           (uint16_t)0x2AD3
#define UUID_SUPPORTED_RESISTANCE      (uint16_t)0x2AD6
#define UUID_SUPPORTED_POWER           (uint16_t)0x2AD8
#define UUID_FTMS_CONTROL_POINT        (uint16_t)0x2AD9
#define UUID_FTMS_STATUS               (uint16_t)0x2ADA
// CPS characteristics
#define UUID_CP_MEASUREMENT            (uint16_t)0x2A63
#define UUID_CP_FEATURE                (uint16_t)0x2A65
#define UUID_SENSOR_LOCATION           (uint16_t)0x2A5D
// DIS characteristics
#define UUID_MANUFACTURER_NAME         (uint16_t)0x2A29
#define UUID_MODEL_NUMBER              (uint16_t)0x2A24
#define UUID_FIRMWARE_REVISION         (uint16_t)0x2A26

// ---------------------------------------------------------------------------
// FTMS protocol constants
// ---------------------------------------------------------------------------
// Fitness Machine Feature field (bit numbers from FTMS 1.0, 4.3.1.1)
static const uint32_t FM_FEATURE_CADENCE          = 1u << 1;
static const uint32_t FM_FEATURE_RESISTANCE_LEVEL = 1u << 7;
static const uint32_t FM_FEATURE_POWER            = 1u << 14;
// Target Setting Features field (4.3.1.2)
static const uint32_t TS_RESISTANCE_TARGET        = 1u << 2;
static const uint32_t TS_POWER_TARGET             = 1u << 3;
static const uint32_t TS_INDOOR_BIKE_SIMULATION   = 1u << 13;
static const uint32_t TS_WHEEL_CIRCUMFERENCE      = 1u << 14;

// Indoor Bike Data flags (4.9.1.1). Bit 0 = 0 means Instantaneous Speed IS present.
static const uint16_t IBD_INST_CADENCE   = 1u << 2;
static const uint16_t IBD_RESISTANCE     = 1u << 5;
static const uint16_t IBD_INST_POWER     = 1u << 6;

// Control Point op codes (4.16.1)
enum : uint8_t {
  CP_REQUEST_CONTROL        = 0x00,
  CP_RESET                  = 0x01,
  CP_SET_TARGET_SPEED       = 0x02,
  CP_SET_TARGET_INCLINATION = 0x03,
  CP_SET_TARGET_RESISTANCE  = 0x04,
  CP_SET_TARGET_POWER       = 0x05,
  CP_START_RESUME           = 0x07,
  CP_STOP_PAUSE             = 0x08,
  CP_SET_SIM_PARAMS         = 0x11,
  CP_SET_WHEEL_CIRCUMF      = 0x12,
  CP_RESPONSE_CODE          = 0x80,
};
// Control Point result codes (4.16.2.22)
enum : uint8_t {
  CP_RESULT_SUCCESS          = 0x01,
  CP_RESULT_NOT_SUPPORTED    = 0x02,
  CP_RESULT_INVALID_PARAM    = 0x03,
  CP_RESULT_FAILED           = 0x04,
  CP_RESULT_NOT_PERMITTED    = 0x05,
};
// Fitness Machine Status op codes (4.17)
enum : uint8_t {
  ST_RESET                  = 0x01,
  ST_STOPPED_PAUSED_BY_USER = 0x02,
  ST_STARTED_BY_USER        = 0x04,
  ST_TARGET_RESISTANCE      = 0x07,
  ST_TARGET_POWER           = 0x08,
  ST_SIM_PARAMS_CHANGED     = 0x12,
  ST_WHEEL_CIRCUMF_CHANGED  = 0x13,
  ST_CONTROL_PERMISSION_LOST = 0xFF,
};
// Training Status values (4.10)
static const uint8_t TRAINING_STATUS_IDLE = 0x01;

// FTMS advertising Service Data: Flags (machine available) + Fitness Machine
// Type (bit 5 = Indoor Bike supported).
static const uint8_t FTMS_ADV_SERVICE_DATA[] = {0x01, 0x20, 0x00};

// ---------------------------------------------------------------------------
// CPS protocol constants
// ---------------------------------------------------------------------------
// Cycling Power Feature (bit 2 = wheel revs, bit 3 = crank revs)
static const uint32_t CP_FEATURE = (1u << 2) | (1u << 3);
// Cycling Power Measurement flags: bit 4 wheel rev data, bit 5 crank rev data
static const uint16_t CPM_WHEEL_DATA = 1u << 4;
static const uint16_t CPM_CRANK_DATA = 1u << 5;
static const uint8_t  SENSOR_LOCATION_REAR_HUB = 13;

// ---------------------------------------------------------------------------
// Simulator state
// ---------------------------------------------------------------------------
struct SimState {
  // Values the rider "produces"; set from Serial.
  int   manualPowerW  = 150;
  float cadenceRpm    = 80.0f;
  float speedKph      = 25.0f;
  bool  ergFollow     = true;   // report the app's ERG target instead of manualPowerW
  bool  paused        = false;  // all zeros while paused (simulates stopping)

  // What the app asked for via the Control Point.
  bool    hasTargetPower    = false;
  int16_t targetPowerW      = 0;
  int16_t targetResistance  = 0;      // 0.1 units
  int16_t simGradePct100    = 0;      // grade in 0.01 %
  int16_t simWindMps1000    = 0;      // wind in 0.001 m/s
  uint8_t simCrr10000       = 0;
  uint8_t simCw100          = 0;

  // Cumulative counters for CPS.
  double   crankRevs        = 0;      // fractional
  uint16_t lastCrankEvent   = 0;      // 1/1024 s
  double   wheelRevs        = 0;
  uint16_t lastWheelEvent   = 0;      // 1/2048 s
};

static SimState sim;

static int currentPowerW() {
  if (sim.paused) return 0;
  if (sim.ergFollow && sim.hasTargetPower) return sim.targetPowerW;
  return sim.manualPowerW;
}
static float currentCadence() { return sim.paused ? 0.0f : sim.cadenceRpm; }
static float currentSpeed()   { return sim.paused ? 0.0f : sim.speedKph; }

// ---------------------------------------------------------------------------
// BLE objects
// ---------------------------------------------------------------------------
static NimBLEServer*         server            = nullptr;
static NimBLECharacteristic* indoorBikeData    = nullptr;
static NimBLECharacteristic* trainingStatus    = nullptr;
static NimBLECharacteristic* ftmsControlPoint  = nullptr;
static NimBLECharacteristic* ftmsStatus        = nullptr;
static NimBLECharacteristic* cpMeasurement     = nullptr;

// FTMS control belongs to one connection at a time (the one that asked
// first). Writes from any other connection get "Control Not Permitted".
static const uint16_t NO_CONTROL_OWNER = 0xFFFF;  // not a valid conn handle
static uint16_t controlOwner = NO_CONTROL_OWNER;

// ---------------------------------------------------------------------------
// Little-endian packing helpers
// ---------------------------------------------------------------------------
struct Packet {
  uint8_t data[32];
  size_t  len = 0;
  void u8(uint8_t v)   { data[len++] = v; }
  void u16(uint16_t v) { data[len++] = v & 0xFF; data[len++] = v >> 8; }
  void s16(int16_t v)  { u16(static_cast<uint16_t>(v)); }
  void u32(uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); }
};

static int16_t readS16(const uint8_t* p) { return static_cast<int16_t>(p[0] | (p[1] << 8)); }
static uint16_t readU16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

// ---------------------------------------------------------------------------
// FTMS Control Point handling
// ---------------------------------------------------------------------------
static void sendControlPointResponse(uint8_t requestOpCode, uint8_t result) {
  uint8_t resp[3] = {CP_RESPONSE_CODE, requestOpCode, result};
  ftmsControlPoint->setValue(resp, sizeof(resp));
  ftmsControlPoint->indicate();
}

static void sendStatus(const uint8_t* payload, size_t len) {
  ftmsStatus->setValue(payload, len);
  ftmsStatus->notify();
}

static uint8_t handleControlPoint(const uint8_t* d, size_t len, uint16_t conn) {
  const uint8_t op = d[0];

  // Only the connection that holds control may change anything.
  if (controlOwner != NO_CONTROL_OWNER && controlOwner != conn) {
    Serial.printf("[FTMS] Op 0x%02X refused: another client has control\n", op);
    return CP_RESULT_NOT_PERMITTED;
  }

  if (op == CP_REQUEST_CONTROL) {
    controlOwner = conn;
    Serial.println("[FTMS] Control requested -> granted");
    return CP_RESULT_SUCCESS;
  }

  // The spec requires Request Control first. Zwift always sends it, but some
  // apps skip it, so we grant control implicitly instead of refusing.
  if (controlOwner == NO_CONTROL_OWNER) {
    controlOwner = conn;
    Serial.println("[FTMS] Implicit control grant (app skipped Request Control)");
  }

  switch (op) {
    case CP_RESET: {
      sim.hasTargetPower   = false;
      sim.targetPowerW     = 0;
      sim.targetResistance = 0;
      sim.simGradePct100   = 0;
      Serial.println("[FTMS] Reset");
      uint8_t st[] = {ST_RESET};
      sendStatus(st, sizeof(st));
      return CP_RESULT_SUCCESS;
    }

    case CP_SET_TARGET_POWER: {
      if (len < 3) return CP_RESULT_INVALID_PARAM;
      int16_t w = readS16(&d[1]);
      if (w < POWER_MIN_W || w > POWER_MAX_W) return CP_RESULT_INVALID_PARAM;
      sim.hasTargetPower = true;
      sim.targetPowerW   = w;
      Serial.printf("[FTMS] ERG target power: %d W%s\n", w,
                    sim.ergFollow ? "" : " (ERG-follow off, reporting manual power)");
      uint8_t st[] = {ST_TARGET_POWER, d[1], d[2]};
      sendStatus(st, sizeof(st));
      return CP_RESULT_SUCCESS;
    }

    case CP_SET_TARGET_RESISTANCE: {
      // FTMS 1.0 defines a UINT8 (0.1 resolution); some apps send SINT16.
      int16_t level;
      if (len >= 3)      level = readS16(&d[1]);
      else if (len == 2) level = d[1];
      else               return CP_RESULT_INVALID_PARAM;
      sim.targetResistance = level;
      sim.hasTargetPower   = false;  // leaving ERG mode
      Serial.printf("[FTMS] Target resistance level: %.1f\n", level / 10.0f);
      uint8_t st[] = {ST_TARGET_RESISTANCE, static_cast<uint8_t>(level & 0xFF)};
      sendStatus(st, sizeof(st));
      return CP_RESULT_SUCCESS;
    }

    case CP_SET_SIM_PARAMS: {
      if (len < 7) return CP_RESULT_INVALID_PARAM;
      int16_t wind  = readS16(&d[1]);
      int16_t grade = readS16(&d[3]);
      uint8_t crr   = d[5];
      uint8_t cw    = d[6];
      bool changed = grade != sim.simGradePct100 || wind != sim.simWindMps1000 ||
                     crr != sim.simCrr10000 || cw != sim.simCw100;
      sim.simWindMps1000 = wind;
      sim.simGradePct100 = grade;
      sim.simCrr10000    = crr;
      sim.simCw100       = cw;
      sim.hasTargetPower = false;  // sim mode replaces ERG
      if (changed) {
        // Zwift resends these several times a second; only log changes.
        Serial.printf("[FTMS] Sim: grade %.2f%%  wind %.3f m/s  Crr %.4f  Cw %.2f\n",
                      grade / 100.0f, wind / 1000.0f, crr / 10000.0f, cw / 100.0f);
      }
      uint8_t st[] = {ST_SIM_PARAMS_CHANGED, d[1], d[2], d[3], d[4], d[5], d[6]};
      sendStatus(st, sizeof(st));
      return CP_RESULT_SUCCESS;
    }

    case CP_SET_WHEEL_CIRCUMF: {
      if (len < 3) return CP_RESULT_INVALID_PARAM;
      Serial.printf("[FTMS] Wheel circumference: %.1f mm (ignored)\n", readU16(&d[1]) / 10.0f);
      uint8_t st[] = {ST_WHEEL_CIRCUMF_CHANGED, d[1], d[2]};
      sendStatus(st, sizeof(st));
      return CP_RESULT_SUCCESS;
    }

    case CP_START_RESUME: {
      sim.paused = false;
      Serial.println("[FTMS] Start/resume");
      uint8_t st[] = {ST_STARTED_BY_USER};
      sendStatus(st, sizeof(st));
      return CP_RESULT_SUCCESS;
    }

    case CP_STOP_PAUSE: {
      uint8_t param = len >= 2 ? d[1] : 0x01;
      Serial.printf("[FTMS] %s requested (ignored: the simulator keeps riding)\n",
                    param == 0x02 ? "Pause" : "Stop");
      uint8_t st[] = {ST_STOPPED_PAUSED_BY_USER, param};
      sendStatus(st, sizeof(st));
      return CP_RESULT_SUCCESS;
    }

    default:
      Serial.printf("[FTMS] Unsupported op code 0x%02X\n", op);
      return CP_RESULT_NOT_SUPPORTED;
  }
}

class ControlPointCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& connInfo) override {
    NimBLEAttValue v = c->getValue();
    if (v.size() == 0) return;
    uint8_t opCode = v.data()[0];
    uint8_t result = handleControlPoint(v.data(), v.size(), connInfo.getConnHandle());
    sendControlPointResponse(opCode, result);
  }
};

// ---------------------------------------------------------------------------
// Server callbacks
// ---------------------------------------------------------------------------
class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& connInfo) override {
    // One client at a time. Advertising stops when a client connects and
    // restarts only when no client is left (onDisconnect), so nobody nearby
    // can join alongside Zwift and change the power it records, or fill the
    // connection slots. This drops anything that still slips in. (The
    // prebuilt NimBLE stack allows 3 connections; a build flag can't lower
    // that, so the limit is enforced here.)
    if (s->getConnectedCount() > 1) {
      Serial.printf("[BLE] Refused extra connection from %s\n",
                    connInfo.getAddress().toString().c_str());
      s->disconnect(connInfo.getConnHandle());
      return;
    }
    Serial.printf("[BLE] Connected: %s\n", connInfo.getAddress().toString().c_str());
  }
  void onDisconnect(NimBLEServer* s, NimBLEConnInfo& connInfo, int reason) override {
    Serial.printf("[BLE] Disconnected (reason 0x%02X)\n", reason);
    if (connInfo.getConnHandle() == controlOwner) {
      controlOwner       = NO_CONTROL_OWNER;
      sim.hasTargetPower = false;
    }
    // NimBLE has already dropped this peer from the count. Re-advertise only
    // when nobody is left, so a refused extra client leaving doesn't reopen
    // advertising while Zwift is connected. Not while powering off.
    if (s->getConnectedCount() == 0 && !powerShuttingDown()) {
      NimBLEDevice::startAdvertising();
    }
  }
};

// ---------------------------------------------------------------------------
// BLE setup
// ---------------------------------------------------------------------------
static void setupFtms() {
  NimBLEService* svc = server->createService(NimBLEUUID(UUID_FTMS_SERVICE));

  // Fitness Machine Feature: machine features + target setting features.
  Packet feat;
  feat.u32(FM_FEATURE_CADENCE | FM_FEATURE_RESISTANCE_LEVEL | FM_FEATURE_POWER);
  feat.u32(TS_RESISTANCE_TARGET | TS_POWER_TARGET | TS_INDOOR_BIKE_SIMULATION | TS_WHEEL_CIRCUMFERENCE);
  svc->createCharacteristic(NimBLEUUID(UUID_FTMS_FEATURE), NIMBLE_PROPERTY::READ)
     ->setValue(feat.data, feat.len);

  indoorBikeData = svc->createCharacteristic(NimBLEUUID(UUID_INDOOR_BIKE_DATA), NIMBLE_PROPERTY::NOTIFY);

  trainingStatus = svc->createCharacteristic(NimBLEUUID(UUID_TRAINING_STATUS),
                                             NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  uint8_t ts[] = {0x00, TRAINING_STATUS_IDLE};
  trainingStatus->setValue(ts, sizeof(ts));

  Packet resist;
  resist.s16(RESIST_MIN); resist.s16(RESIST_MAX); resist.u16(RESIST_INC);
  svc->createCharacteristic(NimBLEUUID(UUID_SUPPORTED_RESISTANCE), NIMBLE_PROPERTY::READ)
     ->setValue(resist.data, resist.len);

  Packet power;
  power.s16(POWER_MIN_W); power.s16(POWER_MAX_W); power.u16(POWER_INC_W);
  svc->createCharacteristic(NimBLEUUID(UUID_SUPPORTED_POWER), NIMBLE_PROPERTY::READ)
     ->setValue(power.data, power.len);

  ftmsControlPoint = svc->createCharacteristic(NimBLEUUID(UUID_FTMS_CONTROL_POINT),
                                               NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::INDICATE);
  ftmsControlPoint->setCallbacks(new ControlPointCallbacks());

  ftmsStatus = svc->createCharacteristic(NimBLEUUID(UUID_FTMS_STATUS), NIMBLE_PROPERTY::NOTIFY);

  svc->start();
}

static void setupCps() {
  NimBLEService* svc = server->createService(NimBLEUUID(UUID_CPS_SERVICE));

  cpMeasurement = svc->createCharacteristic(NimBLEUUID(UUID_CP_MEASUREMENT), NIMBLE_PROPERTY::NOTIFY);

  Packet feat;
  feat.u32(CP_FEATURE);
  svc->createCharacteristic(NimBLEUUID(UUID_CP_FEATURE), NIMBLE_PROPERTY::READ)
     ->setValue(feat.data, feat.len);

  uint8_t loc = SENSOR_LOCATION_REAR_HUB;
  svc->createCharacteristic(NimBLEUUID(UUID_SENSOR_LOCATION), NIMBLE_PROPERTY::READ)
     ->setValue(&loc, 1);

  svc->start();
}

static void setupDis() {
  NimBLEService* svc = server->createService(NimBLEUUID(UUID_DIS_SERVICE));
  svc->createCharacteristic(NimBLEUUID(UUID_MANUFACTURER_NAME), NIMBLE_PROPERTY::READ)->setValue(MANUFACTURER);
  svc->createCharacteristic(NimBLEUUID(UUID_MODEL_NUMBER), NIMBLE_PROPERTY::READ)->setValue(MODEL_NUMBER);
  svc->createCharacteristic(NimBLEUUID(UUID_FIRMWARE_REVISION), NIMBLE_PROPERTY::READ)->setValue(FIRMWARE_VERSION);
  svc->start();
}

static void setupAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  // Primary advertising packet (31 bytes max):
  //   flags 3 + name 12 + 16-bit UUID list 6 + FTMS service data 7 = 28 bytes.
  adv->setName(DEVICE_NAME);
  adv->addServiceUUID(NimBLEUUID(UUID_FTMS_SERVICE));
  adv->addServiceUUID(NimBLEUUID(UUID_CPS_SERVICE));
  adv->setServiceData(NimBLEUUID(UUID_FTMS_SERVICE), FTMS_ADV_SERVICE_DATA, sizeof(FTMS_ADV_SERVICE_DATA));
  adv->enableScanResponse(false);
  adv->start();
}

// ---------------------------------------------------------------------------
// Simulation + notifications
// ---------------------------------------------------------------------------
static void stepSimulation(float dtSec) {
  uint32_t nowMs = millis();

  // Crank: advance fractional revolutions; when an integer boundary is
  // crossed, back-date the event time to the exact crossing moment.
  float cad = currentCadence();
  if (cad > 0) {
    double revsPerSec = cad / 60.0;
    uint32_t before   = static_cast<uint32_t>(sim.crankRevs);
    sim.crankRevs += revsPerSec * dtSec;
    uint32_t after    = static_cast<uint32_t>(sim.crankRevs);
    if (after != before) {
      double sinceCrossSec = (sim.crankRevs - after) / revsPerSec;
      double eventMs       = nowMs - sinceCrossSec * 1000.0;
      sim.lastCrankEvent   = static_cast<uint16_t>(static_cast<uint32_t>(eventMs * 1024.0 / 1000.0));
    }
  }

  float spd = currentSpeed();
  if (spd > 0) {
    double revsPerSec = (spd / 3.6) / WHEEL_CIRCUMFERENCE_M;
    uint32_t before   = static_cast<uint32_t>(sim.wheelRevs);
    sim.wheelRevs += revsPerSec * dtSec;
    uint32_t after    = static_cast<uint32_t>(sim.wheelRevs);
    if (after != before) {
      double sinceCrossSec = (sim.wheelRevs - after) / revsPerSec;
      double eventMs       = nowMs - sinceCrossSec * 1000.0;
      sim.lastWheelEvent   = static_cast<uint16_t>(static_cast<uint32_t>(eventMs * 2048.0 / 1000.0));
    }
  }
}

static void notifyIndoorBikeData() {
  Packet p;
  p.u16(IBD_INST_CADENCE | IBD_RESISTANCE | IBD_INST_POWER);  // bit0 = 0 -> speed present
  p.u16(static_cast<uint16_t>(currentSpeed() * 100.0f + 0.5f));  // 0.01 km/h
  p.u16(static_cast<uint16_t>(currentCadence() * 2.0f + 0.5f));  // 0.5 rpm
  p.s16(sim.targetResistance);                                    // unitless, 0.1 res
  p.s16(static_cast<int16_t>(currentPowerW()));                   // W
  indoorBikeData->setValue(p.data, p.len);
  indoorBikeData->notify();
}

static void notifyCyclingPower() {
  Packet p;
  p.u16(CPM_WHEEL_DATA | CPM_CRANK_DATA);
  p.s16(static_cast<int16_t>(currentPowerW()));
  p.u32(static_cast<uint32_t>(sim.wheelRevs));
  p.u16(sim.lastWheelEvent);
  p.u16(static_cast<uint16_t>(static_cast<uint32_t>(sim.crankRevs) & 0xFFFF));
  p.u16(sim.lastCrankEvent);
  cpMeasurement->setValue(p.data, p.len);
  cpMeasurement->notify();
}

// ---------------------------------------------------------------------------
// Serial console
// ---------------------------------------------------------------------------
static void printHelp() {
  Serial.println();
  Serial.println("ZwackESP32 commands (end each with Enter):");
  Serial.println("  p <watts>   set power, e.g. 'p 250'   (a bare number also sets power)");
  Serial.println("  c <rpm>     set cadence, e.g. 'c 90'");
  Serial.println("  s <km/h>    set speed, e.g. 's 32.5'");
  Serial.println("  e           toggle ERG-follow (report the app's target power)");
  Serial.println("  x           toggle pause (report zeros, like you stopped pedalling)");
  Serial.println("  ?           show current status");
  Serial.println("  h           show this help");
  Serial.println();
}

static void printStatus() {
  Serial.printf("Status: %s | power %d W (manual %d W%s) | cadence %.1f rpm | speed %.1f km/h\n",
                server->getConnectedCount() ? "connected" : "advertising",
                currentPowerW(), sim.manualPowerW,
                sim.hasTargetPower ? (sim.ergFollow ? ", ERG target active" : ", ERG target ignored") : "",
                currentCadence(), currentSpeed());
  Serial.printf("        ERG-follow %s | paused %s | grade %.2f%% | resistance %.1f\n",
                sim.ergFollow ? "on" : "off", sim.paused ? "yes" : "no",
                sim.simGradePct100 / 100.0f, sim.targetResistance / 10.0f);
}

static void handleCommand(String line) {
  line.trim();
  if (line.isEmpty()) return;
  powerNoteActivity();  // any console or touch command restarts the idle timers

  char cmd = tolower(line.charAt(0));
  String arg = line.substring(1);
  arg.trim();

  if (isdigit(cmd)) {  // bare number = power
    cmd = 'p';
    arg = line;
  }

  switch (cmd) {
    case 'p': {
      int w = arg.toInt();
      if (w < 0 || w > POWER_MAX_W) { Serial.println("Power must be 0-2000 W"); return; }
      sim.manualPowerW = w;
      Serial.printf("Power set to %d W\n", w);
      if (sim.ergFollow && sim.hasTargetPower)
        Serial.println("(note: ERG target is active and ERG-follow is on; type 'e' to report manual power)");
      break;
    }
    case 'c': {
      float rpm = arg.toFloat();
      if (rpm < 0 || rpm > 250) { Serial.println("Cadence must be 0-250 rpm"); return; }
      sim.cadenceRpm = rpm;
      Serial.printf("Cadence set to %.1f rpm\n", rpm);
      break;
    }
    case 's': {
      float kph = arg.toFloat();
      if (kph < 0 || kph > 100) { Serial.println("Speed must be 0-100 km/h"); return; }
      sim.speedKph = kph;
      Serial.printf("Speed set to %.1f km/h\n", kph);
      break;
    }
    case 'e':
      sim.ergFollow = !sim.ergFollow;
      Serial.printf("ERG-follow %s\n", sim.ergFollow ? "on" : "off");
      break;
    case 'x':
      sim.paused = !sim.paused;
      Serial.printf("%s\n", sim.paused ? "Paused (reporting zeros)" : "Resumed");
      break;
    case '?':
      printStatus();
      break;
    case 'h':
      printHelp();
      break;
    default:
      Serial.printf("Unknown command '%s' (type h for help)\n", line.c_str());
  }
}

static void pollSerial() {
  static String buf;
  while (Serial.available()) {
    char ch = static_cast<char>(Serial.read());
    if (ch == '\r' || ch == '\n') {
      if (buf.length()) handleCommand(buf);
      buf = "";
    } else if (buf.length() < 64) {
      buf += ch;
    }
  }
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  // On the ESP32-S3 native USB port, give the host a moment to open the
  // console so the boot banner isn't lost (continues after 2 s regardless).
  for (uint32_t t0 = millis(); !Serial && millis() - t0 < 2000;) delay(10);
  Serial.printf("\nZwackESP32 v%s starting\n", FIRMWARE_VERSION);

  NimBLEDevice::init(DEVICE_NAME);
  NimBLEDevice::setPower(9);  // dBm
  NimBLEDevice::setMTU(64);

  server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  // Re-advertising is done in ServerCallbacks::onDisconnect, and only when
  // no client is left (one client at a time, D-034).
  server->advertiseOnDisconnect(false);

  setupFtms();
  setupCps();
  setupDis();
  setupAdvertising();

  Serial.printf("Advertising as \"%s\" (FTMS 0x1826 + CPS 0x1818)\n", DEVICE_NAME);
  printHelp();
  printStatus();

  // On-board display + touch (Waveshare AMOLED env only; no-op elsewhere).
  // Touch actions arrive as console commands, so they go through handleCommand.
  uiBegin(handleCommand);
  // PWR hold 2 s = power off, BOOT = screen on/off, idle screen-off and
  // power-off (Waveshare env only).
  powerBegin();
}

static void updateUi() {
  UiState s;
  s.connected      = server->getConnectedCount() > 0;
  s.paused         = sim.paused;
  s.powerW         = currentPowerW();
  s.manualPowerW   = sim.manualPowerW;
  s.ergFollow      = sim.ergFollow;
  s.hasTargetPower = sim.hasTargetPower;
  s.targetPowerW   = sim.targetPowerW;
  s.cadenceRpm     = currentCadence();
  s.cadenceSetRpm  = sim.cadenceRpm;
  s.speedKph       = currentSpeed();
  s.gradePct       = sim.simGradePct100 / 100.0f;
  s.batteryPct     = powerBatteryPercent();
  s.charging       = powerIsCharging();
  s.powerOffInSec  = powerOffCountdownSec();
  s.powerOffWarnSec = powerOffWarningSec();
  uiLoop(s);
}

void loop() {
  static uint32_t lastSim    = millis();
  static uint32_t lastNotify = 0;
  static uint32_t lastStatus = 0;

  pollSerial();
  powerLoop(server->getConnectedCount() > 0, sim.paused);
  updateUi();

  uint32_t now = millis();
  if (now - lastSim >= SIM_TICK_MS) {
    stepSimulation((now - lastSim) / 1000.0f);
    lastSim = now;
  }

  if (now - lastNotify >= NOTIFY_INTERVAL_MS) {
    lastNotify = now;
    if (server->getConnectedCount() > 0) {
      notifyIndoorBikeData();
      notifyCyclingPower();
    }
  }

  // Heartbeat line every 10 s so you can see the values Zwift is receiving.
  if (now - lastStatus >= 10000) {
    lastStatus = now;
    printStatus();
  }

  delay(5);
}
