// config.h — MagicWand v2: pins and defaults (docs/MagicWand-v2.md).
#pragma once

#define FW_VERSION "2.0.32-test"
#define NAME_PREFIX "Wand"

// Pins (XIAO MG24 Sense). D0..D7 = PC0..PC7, D8 = PA3, D9 = PA4, D10 = PA5. Never use D1.
#define PIN_BUZZER D0      // PC0, passive buzzer
#define PIN_MOTOR D2       // PC2, vibration motor driver
#define PIN_IR_RX D3       // PC3, TSMP98000 output (one pulse per carrier cycle)
#define PIN_IR_LED D6      // PC6, TSAL6100 driver input, HIGH = on
#define PIN_IR_RX_PWR D7   // PC7, TSMP98000 power
#define PIN_RING_DATA D8   // PA3, WS2812B DIN
#define PIN_SWITCH D9      // PA4, microswitch to GND
#define PIN_RING_PWR D10   // PA5, WS2812B 5V/VCC from the pin
#define PIN_IMU_PWR PD5
#define PIN_VBAT PD4
#define PIN_VBAT_EN PD3
#define PIN_USER_LED PA7   // yellow, active LOW (kept off)
#define PIN_MIC_EN PC8
#define PIN_RF_SW PB5

#define SAMPLE_HZ 100
#define RING_LEDS 8         // default; test build: SET leds <n>
#define RING_MAX_LEDS 16
#define RING_MAX_LIT 2      // the ring is powered from a pin: never more than 2 LEDs on
#define RING_MAX_LEVEL 40   // per channel, of 255 (at light 100 %), as v1

#define IR_SLOTS 12
#define IR_MAX_DUR 600      // durations per code
#define IR_DUTY 33          // % carrier duty
#define IR_CHAIN_GAP_MS 60
#define IR_LEARN_MS 10000
#define IR_JOIN_US 120      // TSMP98000 pulses closer than this = one mark
#define IR_END_US 15000     // silence that ends a captured frame

#define COOLDOWN_MS 700
#define SWITCH_RESET_MS 5000
#define LOW_BAT_V 3.40f
#define FLAT_BAT_V 3.30f

// Defaults (first boot / factory reset)
#define DEF_AXIS_X 0.0f     // wand axis (handle -> tip) in sensor axes: set it with the calibration page
#define DEF_AXIS_Y 1.0f
#define DEF_AXIS_Z 0.0f
#define DEF_SENS 5          // 1..10
#define DEF_SLEEP_S 120     // idle seconds before sleep: no motion, no command from the page (connected or not)
#define DEF_VOLUME 80
#define DEF_LIGHT 60
#define DEF_POLL_MS 750     // asleep: how often the chip checks the motion sensor. The sensor latches a pick-up, so a
                            // slower check only delays the wake (<= 0.75 s); 250 ms clicked 4 times a second (Dec 12)
#define DEF_MOTOR 1
