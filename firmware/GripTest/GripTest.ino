// GripTest.ino — a stand-alone test sketch for the wand's orientation (no Bluetooth, no app).
//
// Open the Serial Monitor (115200) and follow the prompts:
//   1. Hold the wand at rest, as you normally do, pointing forward.  -> where is DOWN for the sensor
//   2. Point the tip straight at the ceiling.                         -> which sensor axis is the wand
//   3. Move the tip. Every move is printed as UP / DOWN / LEFT / RIGHT legs with their size,
//      plus how much you have rolled the wand in your hand since step 1.
// Roll the wand in your hand and do the same move: the words must not change. That is
// exactly what the real firmware needs, and step 2 prints the WAND_AXIS_* lines for config.h.
//
// Type in the Serial Monitor:  r = start again   a = print the axis lines again
//
// Board: Seeed Studio XIAO MG24 (Sense), "Silicon Labs" core. Protocol stack: any (no BLE used).
// Library: "Seeed Arduino LSM6DS3" (the same as the wand).

#include <Arduino.h>
#include <LSM6DS3.h>
#include <Wire.h>
#include <math.h>

#define PIN_IMU_PWR PD5   // the IMU is powered from this pin on the XIAO MG24 Sense
#define IMU_ADDR 0x6A
#define HZ 100

static LSM6DS3 imu(I2C_MODE, IMU_ADDR);

// ---------------------------------------------------------------- small vector maths
struct V { float x, y, z; };
static V add(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V sub(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V mul(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
static float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static float len(V a) { return sqrtf(dot(a, a)); }
static V unit(V a, V fb) { float n = len(a); return n > 1e-6f ? mul(a, 1.0f / n) : fb; }

// ---------------------------------------------------------------- printing (no %f on this core)
static char out[160];
static void say(const char* s) { Serial.print(s); Serial.print("\n"); }
static const char* num(float v, int dec = 2) {   // a float as text, with `dec` decimals
  static char b[4][16];
  static int k = 0;
  k = (k + 1) & 3;
  long scale = dec == 3 ? 1000 : dec == 2 ? 100 : dec == 1 ? 10 : 1;
  long q = lroundf(fabsf(v) * scale);
  if (dec == 0) snprintf(b[k], 16, "%s%ld", v < 0 && q ? "-" : "", q);
  else snprintf(b[k], 16, "%s%ld.%0*ld", v < 0 && q ? "-" : "", q / scale, dec, q % scale);
  return b[k];
}
static const char* axisName(V a) {   // nearest sensor axis, e.g. "+Y"
  float ax = fabsf(a.x), ay = fabsf(a.y), az = fabsf(a.z);
  if (ax >= ay && ax >= az) return a.x > 0 ? "+X" : "-X";
  if (ay >= az) return a.y > 0 ? "+Y" : "-Y";
  return a.z > 0 ? "+Z" : "-Z";
}
static int offAxisDeg(V a) {   // how far from that sensor axis
  float m = fmaxf(fabsf(a.x), fmaxf(fabsf(a.y), fabsf(a.z)));
  return (int)lroundf(acosf(fminf(1.0f, m)) * 57.2958f);
}

// ---------------------------------------------------------------- IMU
static bool imuBegin() {
  pinMode(PIN_IMU_PWR, OUTPUT);
  digitalWrite(PIN_IMU_PWR, HIGH);
  delay(15);
  if (imu.begin() != 0) return false;
  imu.writeRegister(0x12, 0x44);  // CTRL3_C: BDU + auto-increment
  imu.writeRegister(0x10, 0x48);  // CTRL1_XL: 104 Hz, ±4 g
  imu.writeRegister(0x11, 0x4C);  // CTRL2_G: 104 Hz, ±2000 dps
  delay(50);
  return true;
}
static bool imuRead(V& acc, V& gyro) {   // acc in g, gyro in deg/s, sensor axes
  uint8_t b[12];
  if (imu.readRegisterRegion(b, 0x22, 12) != 0) return false;
  auto s16 = [&](int i) { return (int16_t)(b[i] | (b[i + 1] << 8)); };
  gyro = {s16(0) * 0.070f, s16(2) * 0.070f, s16(4) * 0.070f};
  acc = {s16(6) * 0.000122f, s16(8) * 0.000122f, s16(10) * 0.000122f};
  return true;
}

// ---------------------------------------------------------------- state
enum Phase { WAIT_REST, WAIT_TIPUP, LIVE };
static Phase phase = WAIT_REST;
static V gyroBias = {0, 0, 0};
static V restUp = {0, 0, 1};     // "up" in sensor axes, at rest (DOWN = the opposite)
static V tip = {1, 0, 0};        // handle -> tip, in sensor axes
static V up = {0, 0, 1};         // live gravity "up" (tracked)
static V side = {0, -1, 0};      // live "right" = tip x up
static uint32_t nextAt = 0;

// still detection, used by both calibration steps
static V stillAcc = {0, 0, 0}, stillGyro = {0, 0, 0};
static int stillN = 0;
static uint32_t promptAt = 0;

static void prompt() {
  say("");
  if (phase == WAIT_REST) {
    say("=== Step 1 of 2: hold the wand AT REST, as you normally hold it, pointing forward. Keep still... ===");
  } else if (phase == WAIT_TIPUP) {
    say("=== Step 2 of 2: point the TIP STRAIGHT AT THE CEILING and keep still... ===");
  }
  stillN = 0; stillAcc = stillGyro = {0, 0, 0};
  promptAt = millis();
}

static void printAxisLines() {
  snprintf(out, sizeof(out), "  The wand points %s in the sensor's axes (%d deg off that axis): [%s, %s, %s]",
           axisName(tip), offAxisDeg(tip), num(tip.x, 3), num(tip.y, 3), num(tip.z, 3));
  say(out);
  say("  Put this in firmware/MagicWand/config.h:");
  snprintf(out, sizeof(out), "    #define WAND_AXIS_X %sf\n    #define WAND_AXIS_Y %sf\n    #define WAND_AXIS_Z %sf",
           num(tip.x, 3), num(tip.y, 3), num(tip.z, 3));
  say(out);
  say("  (or on a wand with firmware 0.7.6, send over Bluetooth/USB:)");
  snprintf(out, sizeof(out), "    SET axis %s %s %s", num(tip.x, 3), num(tip.y, 3), num(tip.z, 3));
  say(out);
}

// returns true once the wand has been still for 1.5 s; the averages are in stillAcc / stillGyro
static bool stillStep(V acc, V gyro) {
  bool still = len(sub(gyro, gyroBias)) < 6.0f && fabsf(len(acc) - 1.0f) < 0.06f;
  if (phase == WAIT_REST) still = len(gyro) < 8.0f && fabsf(len(acc) - 1.0f) < 0.06f;  // bias not known yet
  if (!still) {
    if (stillN > 20) say("  ...moved, keep still");
    stillN = 0; stillAcc = stillGyro = {0, 0, 0};
    if (millis() - promptAt > 8000) prompt();
    return false;
  }
  stillAcc = add(stillAcc, acc);
  stillGyro = add(stillGyro, gyro);
  return ++stillN >= HZ * 3 / 2;
}

// ---------------------------------------------------------------- moves
// A move = the tip moving faster than START_DPS until it has been slower than STOP_DPS for a while.
// It is cut into legs: stretches where the tip goes mainly one way (UP/DOWN/LEFT/RIGHT).
#define START_DPS 60.0f
#define STOP_DPS 25.0f
#define STOP_SAMPLES 15
#define MIN_LEG_DEG 8.0f
static bool moving = false;
static int quiet = 0, moveNo = 0;
static float legDeg = 0, twistDeg = 0;
static char legDir = 0, candDir = 0;
static int candN = 0;
static char legsTxt[120];
static float sumRight = 0, sumUp = 0;

static float rollDeg() {   // roll in the hand since step 1, around the wand's own axis
  V a = sub(restUp, mul(tip, dot(restUp, tip)));
  V b = sub(up, mul(tip, dot(up, tip)));
  if (len(a) < 0.3f || len(b) < 0.3f) return NAN;   // pointing (nearly) straight up/down
  a = unit(a, a); b = unit(b, b);
  return atan2f(dot(cross(a, b), tip), dot(a, b)) * 57.2958f;
}
static const char* dirWord(char d) {
  return d == 'U' ? "UP" : d == 'D' ? "DOWN" : d == 'L' ? "LEFT" : d == 'R' ? "RIGHT" : "?";
}
static void closeLeg() {
  if (legDir && legDeg >= MIN_LEG_DEG) {
    char b[24];
    snprintf(b, sizeof(b), "%s%s %d deg", legsTxt[0] ? " -> " : "", dirWord(legDir), (int)lroundf(legDeg));
    strncat(legsTxt, b, sizeof(legsTxt) - strlen(legsTxt) - 1);
  }
  legDeg = 0;
}
static void moveStep(float right, float upv, float twist) {   // tip speed, deg/s
  float speed = sqrtf(right * right + upv * upv);
  const float dt = 1.0f / HZ;
  if (!moving) {
    if (speed < START_DPS) return;
    moving = true; quiet = 0; legDir = 0; legDeg = 0; twistDeg = 0; candDir = 0; candN = 0;
    legsTxt[0] = 0; sumRight = sumUp = 0;
  }
  twistDeg += twist * dt;
  sumRight += right * dt; sumUp += upv * dt;
  if (speed > STOP_DPS) {
    quiet = 0;
    char d = fabsf(upv) >= fabsf(right) ? (upv > 0 ? 'U' : 'D') : (right > 0 ? 'R' : 'L');
    if (d == legDir) { candN = 0; }
    else if (d == candDir) { if (++candN >= 4) { closeLeg(); legDir = d; candN = 0; } }
    else { candDir = d; candN = 1; }
    if (!legDir) legDir = d;
    legDeg += speed * dt;
  } else if (++quiet >= STOP_SAMPLES) {
    closeLeg();
    moving = false;
    moveNo++;
    float r = rollDeg();
    char rollTxt[24];
    if (isnan(r)) snprintf(rollTxt, sizeof(rollTxt), "roll ?");
    else snprintf(rollTxt, sizeof(rollTxt), "roll %+d deg", (int)lroundf(r));
    snprintf(out, sizeof(out), "Move %d: %s   [twist %d deg, %s]", moveNo, legsTxt[0] ? legsTxt : "(too small)",
             (int)lroundf(twistDeg), rollTxt);
    say(out);
  }
}

// ---------------------------------------------------------------- Arduino
void setup() {
  Serial.begin(115200);
  uint32_t t = millis();
  while (!Serial && millis() - t < 3000) {}
  say("");
  say("GripTest: does the wand know which way is up, down, left and right in any grip?");
  if (!imuBegin()) { say("ERROR: the IMU did not answer. Is this a XIAO MG24 *Sense*?"); while (true) delay(1000); }
  prompt();
  nextAt = millis();
}

void loop() {
  while (Serial.available()) {
    int c = Serial.read();
    if (c == 'r' || c == 'R') { phase = WAIT_REST; prompt(); }
    if ((c == 'a' || c == 'A') && phase == LIVE) printAxisLines();
  }
  if ((int32_t)(millis() - nextAt) < 0) return;
  nextAt += 1000 / HZ;
  V acc, gyro;
  if (!imuRead(acc, gyro)) return;

  if (phase == WAIT_REST) {
    if (stillStep(acc, gyro)) {
      restUp = unit(stillAcc, restUp);
      gyroBias = mul(stillGyro, 1.0f / stillN);
      V down = mul(restUp, -1);
      snprintf(out, sizeof(out), "  DOWN is sensor %s (%d deg off that axis): [%s, %s, %s]", axisName(down), offAxisDeg(down),
               num(down.x), num(down.y), num(down.z));
      say(out);
      phase = WAIT_TIPUP;
      prompt();
    }
    return;
  }
  if (phase == WAIT_TIPUP) {
    // wait until the tip has really been raised (gravity moved by > 45 deg from the rest pose)
    if (dot(unit(acc, restUp), restUp) > 0.7f) { stillN = 0; promptAt = millis(); return; }
    if (stillStep(acc, gyro)) {
      tip = unit(stillAcc, tip);
      int restPitch = (int)lroundf(asinf(fmaxf(-1, fminf(1, dot(tip, restUp)))) * 57.2958f);
      snprintf(out, sizeof(out), "  At rest the tip was %d deg %s the horizon.", abs(restPitch), restPitch >= 0 ? "above" : "below");
      say(out);
      printAxisLines();
      say("");
      say("=== Now move the tip: up, down, left, right, circles... Then roll the wand in your hand");
      say("    (a quarter turn, upside down) and do the same moves: the words must stay the same. ===");
      say("    Type r to start again, a to print the axis lines again.");
      up = restUp;
      side = unit(cross(tip, up), side);
      phase = LIVE;
    }
    return;
  }

  // LIVE: track gravity (gyro + a little accelerometer, as the wand's firmware does)
  V g = sub(gyro, gyroBias);
  const float dt = 1.0f / HZ;
  V w = mul(g, 0.0174533f);
  up = sub(up, mul(cross(w, up), dt));
  float an = len(acc), trust = 1.0f - fabsf(an - 1.0f) * 4.0f;
  if (trust > 0 && an > 1e-3f) up = add(mul(up, 1 - 0.02f * trust), mul(acc, 0.02f * trust / an));
  up = unit(up, up);
  V s = cross(tip, up);
  if (len(s) > 0.2f) side = unit(s, side);               // pointing straight up/down: keep the last "right"
  V tipVel = cross(g, tip);                              // how the tip moves, deg/s
  moveStep(dot(tipVel, side), dot(tipVel, up), dot(g, tip));
  // a still wand slowly re-learns the gyro's drift
  if (len(g) < 3.0f) gyroBias = add(gyroBias, mul(g, 0.002f));
}
