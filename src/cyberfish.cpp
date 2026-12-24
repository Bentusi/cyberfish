// cyberfish.cpp | Version: v0.1 (fork of POWER-PILL/ASCII-Aquarium v2.39)

// Optional manual edit notes: America/Winnipeg (Central Time) — use 12-hour style (e.g. 3:45 PM), not 24-hour.
#include <Arduino.h>
#include <cstring>
#include <FS.h>
#include <SPI.h>
#include <Preferences.h>
#include <SD.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <XPT2046_Touchscreen.h>
#include <time.h>
#include "neon_palette.h"
#include "neon_geometry.h"
#include "neon_render.h"
#include "ui_font_cn.h"

#ifndef CYBERFISH_ASCII_FISH_FULL
#define CYBERFISH_ASCII_FISH_FULL 0  // set 0 when all species are neon (M2)
#endif
/*
  Cyberfish — cyber-neon vector aquarium for ESP32-2432S028R (CYD)
  Display: ILI9341 320x240 with TFT_eSPI
  Touch:   XPT2046

  CYD pin reference (commonly used board mapping):
    TFT_CS   = 15
    TFT_DC   = 2
    TFT_RST  = 4
    TFT_MOSI = 13
    TFT_SCLK = 14
    TFT_MISO = 12
    TFT_BL   = 21

    TOUCH_CS  = 33
    TOUCH_IRQ = 36
    TOUCH_CLK = 25
    TOUCH_MOSI= 32
    TOUCH_MISO= 39

    BOOT button = 0
    SD_CS      = 5
    SD_SCLK    = 18
    SD_MISO    = 19
    SD_MOSI    = 23

  NOTE:
  TFT pins are configured in TFT_eSPI User_Setup / User_Setup_Select.h.
*/

/** Shown run label in HUD title (must match line-1 banner when you release builds). */
static constexpr const char* kSketchVersionLabel = "v0.1";

#if defined(AQUARIUM_BOARD_ST7796U35)
static constexpr const char* kBoardProfileName = "ST7796U 3.5";
#else
static constexpr const char* kBoardProfileName = "CYD 2.8";
#endif
// ------------------------------ Board Touch Pins -----------------------------
static const int TOUCH_CS_PIN = 33;
static const int TOUCH_IRQ_PIN = 36;
#if defined(AQUARIUM_BOARD_ST7796U35)
static const int TOUCH_CLK_PIN = 14;
static const int TOUCH_MISO_PIN = 12;
static const int TOUCH_MOSI_PIN = 13;
#else
static const int TOUCH_CLK_PIN = 25;
static const int TOUCH_MISO_PIN = 39;
static const int TOUCH_MOSI_PIN = 32;
#endif

// Touch calibration (adjust if needed for your panel)
static const int TOUCH_RAW_MIN_X = 250;
static const int TOUCH_RAW_MAX_X = 3850;
static const int TOUCH_RAW_MIN_Y = 220;
static const int TOUCH_RAW_MAX_Y = 3850;

// ------------------------------ Button / SD Capture --------------------------
static const int BOOT_BUTTON_PIN = 0;
static const unsigned long BOOT_BUTTON_DEBOUNCE_MS = 180UL;
#if defined(AQUARIUM_BOARD_ST7796U35)
static const int TFT_BACKLIGHT_PIN = 27;
static const int AMBIENT_LED_RED_PIN = -1;
static const int AMBIENT_LED_GREEN_PIN = -1;
static const int AMBIENT_LED_BLUE_PIN = -1;
#else
static const int TFT_BACKLIGHT_PIN = 21;
static const int AMBIENT_LED_RED_PIN = 4;
static const int AMBIENT_LED_GREEN_PIN = 16;
static const int AMBIENT_LED_BLUE_PIN = 17;
#endif
static const bool AMBIENT_LED_ACTIVE_LOW = true;
static const uint32_t BACKLIGHT_PWM_FREQ = 12000;
static const uint8_t BACKLIGHT_PWM_BITS = 8;

// Arduino ESP32 core 2.x compatibility: pin-based LEDC helpers
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
#define cyberfishLedcAttach(pin, freq, bits) ledcAttach((pin), (freq), (bits))
#define cyberfishLedcWrite(pin, duty) ledcWrite((pin), (duty))
#else
static uint8_t gCfLedcPinChan[40];  // pin -> channel+1, 0 = unattached
static bool cyberfishLedcAttach(uint8_t pin, uint32_t freq, uint8_t bits) {
  static uint8_t nextChan = 0;
  if (pin >= sizeof(gCfLedcPinChan) || nextChan >= 8) return false;
  uint8_t ch = nextChan++;
  ledcSetup(ch, freq, bits);
  ledcAttachPin(pin, ch);
  gCfLedcPinChan[pin] = ch + 1;
  return true;
}
static void cyberfishLedcWrite(uint8_t pin, uint32_t duty) {
  if (pin >= sizeof(gCfLedcPinChan)) return;
  uint8_t c1 = gCfLedcPinChan[pin];
  if (c1) ledcWrite(c1 - 1, duty);
}
#endif
// Common display and microSD wiring. If your board revision differs, adjust these only.
static const int AQUARIUM_TFT_CS_PIN = 15;
static const int AQUARIUM_TFT_SCK_PIN = 14;
static const int AQUARIUM_TFT_MISO_PIN = 12;
static const int AQUARIUM_TFT_MOSI_PIN = 13;
static const int SD_CS_PIN = 5;
static const int SD_SCK_PIN = 18;
static const int SD_MISO_PIN = 19;
static const int SD_MOSI_PIN = 23;
static const uint32_t SD_SPI_FREQUENCY = 1000000UL;
#if defined(SPI_FREQUENCY)
static const uint32_t TFT_SPI_FREQUENCY = SPI_FREQUENCY;
#else
static const uint32_t TFT_SPI_FREQUENCY = 40000000UL;
#endif
static constexpr const char* CAPTURE_DIR = "/AQCAP";
static constexpr const char* SEQUENCE_DIR = "/AQSEQ";
static const unsigned long CAPTURE_RECORD_FRAME_MS = 50UL;  // 20 fps virtual time while recording.

// ------------------------------ Display Geometry -----------------------------
#if defined(AQUARIUM_BOARD_ST7796U35)
static const int PHYSICAL_SCREEN_W = 480;
static const int PHYSICAL_SCREEN_H = 320;
static const int SCREEN_W = 320;
static const int SCREEN_H = 240;
#else
static const int PHYSICAL_SCREEN_W = 320;
static const int PHYSICAL_SCREEN_H = 240;
static const int SCREEN_W = 320;
static const int SCREEN_H = 240;
#endif
static const uint16_t BG_COLOR = TFT_BLACK;  // #000000
static const int SEA_LEVEL_Y = SCREEN_H - 36;
static const int BACKGROUND_GRADIENT_H = (SCREEN_H >= 240) ? 80 : (SCREEN_H / 3);
static const int BACKGROUND_DITHER_AMPLITUDE = 18;
static const int MAIN_RENDER_SURFACE_H = SCREEN_H;
static const int MAIN_SPRITE_COLOR_DEPTH = 16;
static const int CAPTURE_RENDER_STRIP_H = 20;
static const int STRIP_RENDER_SURFACE_H_1 = 160;
static const int STRIP_RENDER_SURFACE_H_2 = 120;
static const int STRIP_RENDER_SURFACE_H_3 = 96;
static const int STRIP_RENDER_SURFACE_H_4 = 80;
static const int STRIP_RENDER_SURFACE_H_5 = 64;
static const int DISPLAY_OFFSET_X = (PHYSICAL_SCREEN_W - SCREEN_W) / 2;
static const int DISPLAY_OFFSET_Y = (PHYSICAL_SCREEN_H - SCREEN_H) / 2;

// ------------------------------ Settings UI ----------------------------------
static const int SETTINGS_PANEL_X = 40;
static const int SETTINGS_PANEL_Y = 24;
static const int SETTINGS_PANEL_W = 240;
static const int SETTINGS_PANEL_H = 208;
static const int SETTINGS_CLOSE_X = SETTINGS_PANEL_X + SETTINGS_PANEL_W - 34;
static const int SETTINGS_CLOSE_Y = SETTINGS_PANEL_Y + 8;
static const int SETTINGS_CLOSE_W = 24;
static const int SETTINGS_CLOSE_H = 24;
static const int SETTINGS_LANG_X = SETTINGS_CLOSE_X - 46;
static const int SETTINGS_LANG_W = 40;
static const int SETTINGS_VALUE_RIGHT_X = SETTINGS_PANEL_X + 156;
static const int SETTINGS_MINUS_X = SETTINGS_PANEL_X + 166;
static const int SETTINGS_PLUS_X = SETTINGS_PANEL_X + 202;
static const int SETTINGS_BUTTON_W = 30;
static const int SETTINGS_BUTTON_H = 24;
static const int SETTINGS_ACTION_X = SETTINGS_PANEL_X + 134;
static const int SETTINGS_ACTION_W = 98;
static const int SETTINGS_ROW_START_Y = SETTINGS_PANEL_Y + 36;
static const int SETTINGS_ROW_GAP = 34;
static const int SETTINGS_TAB_Y = SETTINGS_PANEL_Y + SETTINGS_PANEL_H - 30;
static const int SETTINGS_TAB_H = 22;
static const int SETTINGS_TAB_GAP = 4;
static const int SETTINGS_TANK_TAB_X = SETTINGS_PANEL_X + 5;
static const int SETTINGS_TANK_TAB_W = 48;
static const int SETTINGS_SEAWEED_TAB_X = SETTINGS_TANK_TAB_X + SETTINGS_TANK_TAB_W + SETTINGS_TAB_GAP;
static const int SETTINGS_SEAWEED_TAB_W = 62;
static const int SETTINGS_CLOCK_TAB_X = SETTINGS_SEAWEED_TAB_X + SETTINGS_SEAWEED_TAB_W + SETTINGS_TAB_GAP;
static const int SETTINGS_CLOCK_TAB_W = 50;
static const int SETTINGS_BACKGROUND_TAB_X = SETTINGS_CLOCK_TAB_X + SETTINGS_CLOCK_TAB_W + SETTINGS_TAB_GAP;
static const int SETTINGS_BACKGROUND_TAB_W = 58;
static const int EVENTS_PANEL_X = 36;
static const int EVENTS_PANEL_Y = 46;
static const int EVENTS_PANEL_W = 248;
static const int EVENTS_PANEL_H = 154;
static const int EVENTS_CLOSE_X = EVENTS_PANEL_X + EVENTS_PANEL_W - 32;
static const int EVENTS_CLOSE_Y = EVENTS_PANEL_Y + 8;
static const int EVENTS_CLOSE_W = 24;
static const int EVENTS_CLOSE_H = 22;
static const int EVENTS_ROW_START_Y = EVENTS_PANEL_Y + 40;
static const int EVENTS_ROW_GAP = 31;
static const int EVENTS_LABEL_X = EVENTS_PANEL_X + 14;
static const int EVENTS_VALUE_RIGHT_X = EVENTS_PANEL_X + 154;
static const int EVENTS_MINUS_X = EVENTS_PANEL_X + 166;
static const int EVENTS_PLUS_X = EVENTS_PANEL_X + 202;
static const int EVENTS_BUTTON_W = 30;
static const int EVENTS_BUTTON_H = 24;
static const int EVENTS_ACTION_X = EVENTS_PANEL_X + 142;
static const int EVENTS_ACTION_W = 90;
static const int CREATURES_PANEL_X = 30;
static const int CREATURES_PANEL_Y = 28;
static const int CREATURES_PANEL_W = 260;
static const int CREATURES_PANEL_H = 190;
static const int CREATURES_CLOSE_X = CREATURES_PANEL_X + CREATURES_PANEL_W - 32;
static const int CREATURES_CLOSE_Y = CREATURES_PANEL_Y + 8;
static const int CREATURES_CLOSE_W = 24;
static const int CREATURES_CLOSE_H = 22;
static const int CREATURES_ROW_START_Y = CREATURES_PANEL_Y + 42;
static const int CREATURES_ROW_GAP = 29;
static const int CREATURES_LABEL_X = CREATURES_PANEL_X + 14;
static const int CREATURES_VALUE_RIGHT_X = CREATURES_PANEL_X + 162;
static const int CREATURES_MINUS_X = CREATURES_PANEL_X + 174;
static const int CREATURES_PLUS_X = CREATURES_PANEL_X + 214;
static const int CREATURES_BUTTON_W = 30;
static const int CREATURES_BUTTON_H = 24;
static const int BACKLIGHT_PANEL_X = 40;
static const int BACKLIGHT_PANEL_Y = 30;
static const int BACKLIGHT_PANEL_W = 240;
static const int BACKLIGHT_PANEL_H = 198;
static const int BACKLIGHT_CLOSE_X = BACKLIGHT_PANEL_X + BACKLIGHT_PANEL_W - 34;
static const int BACKLIGHT_CLOSE_Y = BACKLIGHT_PANEL_Y + 8;
static const int BACKLIGHT_CLOSE_W = 24;
static const int BACKLIGHT_CLOSE_H = 24;
static const int BACKLIGHT_ROW_START_Y = BACKLIGHT_PANEL_Y + 36;
static const int BACKLIGHT_ROW_GAP = 30;
static const int BACKLIGHT_LABEL_X = BACKLIGHT_PANEL_X + 12;
static const int BACKLIGHT_VALUE_RIGHT_X = BACKLIGHT_PANEL_X + 156;
static const int BACKLIGHT_MINUS_X = BACKLIGHT_PANEL_X + 166;
static const int BACKLIGHT_PLUS_X = BACKLIGHT_PANEL_X + 202;
static const int BACKLIGHT_BUTTON_W = 30;
static const int BACKLIGHT_BUTTON_H = 24;
static const int BACKLIGHT_ACTION_X = BACKLIGHT_PANEL_X + 134;
static const int BACKLIGHT_ACTION_W = 98;
static const int BACKLIGHT_COLOR_SWATCH_X = BACKLIGHT_PANEL_X + 96;
static const int BACKLIGHT_COLOR_SWATCH_W = 28;
static const int BACKLIGHT_BOTTOM_BUTTON_Y = BACKLIGHT_PANEL_Y + BACKLIGHT_PANEL_H - 34;
static const int BACKLIGHT_COLOUR_MODE_X = BACKLIGHT_PANEL_X + 14;
static const int BACKLIGHT_SCHEDULE_X = BACKLIGHT_PANEL_X + 128;
static const int BACKLIGHT_BOTTOM_BUTTON_W = 98;
static const int LIGHT_COLOR_PANEL_X = BACKLIGHT_PANEL_X;
static const int LIGHT_COLOR_PANEL_Y = 54;
static const int LIGHT_COLOR_PANEL_W = BACKLIGHT_PANEL_W;
static const int LIGHT_COLOR_PANEL_H = 122;
static const int LIGHT_COLOR_CLOSE_X = LIGHT_COLOR_PANEL_X + LIGHT_COLOR_PANEL_W - 34;
static const int LIGHT_COLOR_CLOSE_Y = LIGHT_COLOR_PANEL_Y + 8;
static const int LIGHT_COLOR_CLOSE_W = 24;
static const int LIGHT_COLOR_CLOSE_H = 24;
static const int LIGHT_COLOR_ROW_START_Y = LIGHT_COLOR_PANEL_Y + 40;
static const int LIGHT_COLOR_ROW_GAP = 34;
static const int LIGHT_SCHEDULE_PANEL_X = 28;
static const int LIGHT_SCHEDULE_PANEL_Y = 24;
static const int LIGHT_SCHEDULE_PANEL_W = 264;
static const int LIGHT_SCHEDULE_PANEL_H = 208;
static const int LIGHT_SCHEDULE_CLOSE_X = LIGHT_SCHEDULE_PANEL_X + LIGHT_SCHEDULE_PANEL_W - 34;
static const int LIGHT_SCHEDULE_CLOSE_Y = LIGHT_SCHEDULE_PANEL_Y + 8;
static const int LIGHT_SCHEDULE_CLOSE_W = 24;
static const int LIGHT_SCHEDULE_CLOSE_H = 24;
static const int LIGHT_SCHEDULE_ROW_START_Y = LIGHT_SCHEDULE_PANEL_Y + 38;
static const int LIGHT_SCHEDULE_ROW_GAP = 31;
static const int LIGHT_SCHEDULE_LABEL_X = LIGHT_SCHEDULE_PANEL_X + 12;
static const int LIGHT_SCHEDULE_VALUE_RIGHT_X = LIGHT_SCHEDULE_PANEL_X + 154;
static const int LIGHT_SCHEDULE_MINUS_X = LIGHT_SCHEDULE_PANEL_X + 166;
static const int LIGHT_SCHEDULE_PLUS_X = LIGHT_SCHEDULE_PANEL_X + 202;
static const int LIGHT_SCHEDULE_BUTTON_W = 30;
static const int LIGHT_SCHEDULE_BUTTON_H = 24;
static const int CLOCK_ROW_1_Y = SETTINGS_PANEL_Y + 36;
static const int CLOCK_ROW_2_Y = SETTINGS_PANEL_Y + 60;
static const int CLOCK_ROW_3_Y = SETTINGS_PANEL_Y + 84;
static const int CLOCK_ROW_4_Y = SETTINGS_PANEL_Y + 108;
static const int CLOCK_ROW_5_Y = SETTINGS_PANEL_Y + 132;
static const int CLOCK_FIELD_NAV_Y = SETTINGS_PANEL_Y + 157;
static const int CLOCK_FIELD_PREV_X = SETTINGS_PANEL_X + 12;
static const int CLOCK_FIELD_NEXT_X = SETTINGS_PANEL_X + 76;
static const int CLOCK_FIELD_NAV_W = 56;
static const int CLOCK_FIELD_NAV_H = 18;
static const int CLOCK_STYLE_BUTTON_X = SETTINGS_PANEL_X + 92;
static const int CLOCK_STYLE_BUTTON_W = 66;
static const int CLOCK_STYLE_PANEL_X = 46;
static const int CLOCK_STYLE_PANEL_Y = 54;
static const int CLOCK_STYLE_PANEL_W = 228;
static const int CLOCK_STYLE_PANEL_H = 176;
static const int CLOCK_STYLE_CLOSE_X = CLOCK_STYLE_PANEL_X + CLOCK_STYLE_PANEL_W - 32;
static const int CLOCK_STYLE_CLOSE_Y = CLOCK_STYLE_PANEL_Y + 8;
static const int CLOCK_STYLE_CLOSE_W = 24;
static const int CLOCK_STYLE_CLOSE_H = 22;
static const int CLOCK_STYLE_ROW_1_Y = CLOCK_STYLE_PANEL_Y + 40;
static const int CLOCK_STYLE_ROW_2_Y = CLOCK_STYLE_PANEL_Y + 74;
static const int CLOCK_STYLE_ROW_3_Y = CLOCK_STYLE_PANEL_Y + 104;
static const int CLOCK_STYLE_ROW_4_Y = CLOCK_STYLE_PANEL_Y + 134;
static const int CLOCK_STYLE_LABEL_X = CLOCK_STYLE_PANEL_X + 14;
static const int CLOCK_STYLE_LEFT_X = CLOCK_STYLE_PANEL_X + 104;
static const int CLOCK_STYLE_RIGHT_X = CLOCK_STYLE_PANEL_X + 164;
static const int CLOCK_STYLE_CHOICE_W = 54;
static const int CLOCK_STYLE_SWATCH_X = CLOCK_STYLE_LEFT_X;
static const int CLOCK_STYLE_SWATCH_W = 28;
static const int CLOCK_STYLE_COLOR_BUTTON_X = CLOCK_STYLE_RIGHT_X;
static const int CLOCK_STYLE_COLOR_BUTTON_W = 54;
static const int CLOCK_STYLE_FONT_VALUE_RIGHT_X = CLOCK_STYLE_PANEL_X + 150;
static const int CLOCK_STYLE_FONT_MINUS_X = CLOCK_STYLE_PANEL_X + 156;
static const int CLOCK_STYLE_FONT_PLUS_X = CLOCK_STYLE_PANEL_X + 192;
static const int CLOCK_STYLE_FONT_BUTTON_W = 28;
static const int CLOCK_COLOR_PANEL_X = 20;
static const int CLOCK_COLOR_PANEL_Y = 38;
static const int CLOCK_COLOR_PANEL_W = 280;
static const int CLOCK_COLOR_PANEL_H = 164;
static const int CLOCK_COLOR_CLOSE_X = CLOCK_COLOR_PANEL_X + CLOCK_COLOR_PANEL_W - 32;
static const int CLOCK_COLOR_CLOSE_Y = CLOCK_COLOR_PANEL_Y + 8;
static const int CLOCK_COLOR_CLOSE_W = 24;
static const int CLOCK_COLOR_CLOSE_H = 22;
static const int CLOCK_COLOR_GRID_X = CLOCK_COLOR_PANEL_X + 14;
static const int CLOCK_COLOR_GRID_Y = CLOCK_COLOR_PANEL_Y + 46;
static const int CLOCK_COLOR_SWATCH_W = 26;
static const int CLOCK_COLOR_SWATCH_H = 22;
static const int CLOCK_COLOR_SWATCH_GAP_X = 7;
static const int CLOCK_COLOR_SWATCH_GAP_Y = 10;
static const int CLOCK_COLOR_SWATCH_COLS = 8;
static const int BACKGROUND_COLOR_SWATCH_X = SETTINGS_PANEL_X + 96;
static const int BACKGROUND_COLOR_SWATCH_W = 28;
static const int BACKGROUND_COLOR_BUTTON_X = SETTINGS_ACTION_X;
static const int BACKGROUND_COLOR_BUTTON_W = SETTINGS_ACTION_W;
static const int BACKGROUND_COLOR_PANEL_X = CLOCK_COLOR_PANEL_X;
static const int BACKGROUND_COLOR_PANEL_Y = CLOCK_COLOR_PANEL_Y;
static const int BACKGROUND_COLOR_PANEL_W = CLOCK_COLOR_PANEL_W;
static const int BACKGROUND_COLOR_PANEL_H = CLOCK_COLOR_PANEL_H;
static const int BACKGROUND_COLOR_CLOSE_X = CLOCK_COLOR_CLOSE_X;
static const int BACKGROUND_COLOR_CLOSE_Y = CLOCK_COLOR_CLOSE_Y;
static const int BACKGROUND_COLOR_CLOSE_W = CLOCK_COLOR_CLOSE_W;
static const int BACKGROUND_COLOR_CLOSE_H = CLOCK_COLOR_CLOSE_H;
static const int BACKGROUND_COLOR_GRID_X = CLOCK_COLOR_GRID_X;
static const int BACKGROUND_COLOR_GRID_Y = CLOCK_COLOR_GRID_Y;
static const int BACKGROUND_COLOR_SWATCH_GRID_W = CLOCK_COLOR_SWATCH_W;
static const int BACKGROUND_COLOR_SWATCH_GRID_H = CLOCK_COLOR_SWATCH_H;
static const int BACKGROUND_COLOR_SWATCH_GAP_X = CLOCK_COLOR_SWATCH_GAP_X;
static const int BACKGROUND_COLOR_SWATCH_GAP_Y = CLOCK_COLOR_SWATCH_GAP_Y;
static const int BACKGROUND_COLOR_SWATCH_COLS = CLOCK_COLOR_SWATCH_COLS;
static const int AUTO_SKY_PICK_X = SETTINGS_PANEL_X + 116;
static const int AUTO_SKY_PICK_W = 42;
static const int AUTO_SKY_PANEL_X = 34;
static const int AUTO_SKY_PANEL_Y = 44;
static const int AUTO_SKY_PANEL_W = 252;
static const int AUTO_SKY_PANEL_H = 152;
static const int AUTO_SKY_CLOSE_X = AUTO_SKY_PANEL_X + AUTO_SKY_PANEL_W - 32;
static const int AUTO_SKY_CLOSE_Y = AUTO_SKY_PANEL_Y + 8;
static const int AUTO_SKY_CLOSE_W = 24;
static const int AUTO_SKY_CLOSE_H = 22;
static const int AUTO_SKY_BUTTON_W = 96;
static const int AUTO_SKY_BUTTON_H = 28;
static const int AUTO_SKY_BUTTON_LEFT_X = AUTO_SKY_PANEL_X + 22;
static const int AUTO_SKY_BUTTON_RIGHT_X = AUTO_SKY_PANEL_X + 134;
static const int AUTO_SKY_BUTTON_TOP_Y = AUTO_SKY_PANEL_Y + 58;
static const int AUTO_SKY_BUTTON_BOTTOM_Y = AUTO_SKY_PANEL_Y + 94;
static const int AMBIENT_COLOR_PANEL_X = CLOCK_COLOR_PANEL_X;
static const int AMBIENT_COLOR_PANEL_Y = CLOCK_COLOR_PANEL_Y;
static const int AMBIENT_COLOR_PANEL_W = CLOCK_COLOR_PANEL_W;
static const int AMBIENT_COLOR_PANEL_H = CLOCK_COLOR_PANEL_H;
static const int AMBIENT_COLOR_CLOSE_X = CLOCK_COLOR_CLOSE_X;
static const int AMBIENT_COLOR_CLOSE_Y = CLOCK_COLOR_CLOSE_Y;
static const int AMBIENT_COLOR_CLOSE_W = CLOCK_COLOR_CLOSE_W;
static const int AMBIENT_COLOR_CLOSE_H = CLOCK_COLOR_CLOSE_H;
static const int AMBIENT_COLOR_GRID_X = CLOCK_COLOR_GRID_X;
static const int AMBIENT_COLOR_GRID_Y = CLOCK_COLOR_GRID_Y;
static const int AMBIENT_COLOR_SWATCH_W = CLOCK_COLOR_SWATCH_W;
static const int AMBIENT_COLOR_SWATCH_H = CLOCK_COLOR_SWATCH_H;
static const int AMBIENT_COLOR_SWATCH_GAP_X = CLOCK_COLOR_SWATCH_GAP_X;
static const int AMBIENT_COLOR_SWATCH_GAP_Y = CLOCK_COLOR_SWATCH_GAP_Y;
static const int AMBIENT_COLOR_SWATCH_COLS = CLOCK_COLOR_SWATCH_COLS;
static const int ASCII_CLOCK_ROWS = 11;
static const int ASCII_CLOCK_GLYPH_GAP = 1;
static const int ASCII_CLOCK_CHAR_W = 6;
static const int ASCII_CLOCK_ROW_H = 10;
static const int ASCII_CLOCK_Y = 82;
static const int CLOCK_FLIP_SPRITE_W = 192;
static const int CLOCK_FLIP_SPRITE_H = 20;
static const uint16_t CLOCK_FLIP_TRANSPARENT = 0x0801;  // Dark magenta key colour, outside the clock palette.

static const int CORNER_BUTTON_W = 28;
static const int CORNER_BUTTON_H = 20;
static const int CORNER_BUTTON_Y = 3;
static const int DEBUG_BUTTON_X = 7;
static const int BACKLIGHT_BUTTON_X = DEBUG_BUTTON_X + CORNER_BUTTON_W + 4;
static const int WIFI_BUTTON_X = SCREEN_W - 70;
static const int SETTINGS_CORNER_BUTTON_X = SCREEN_W - 35;
static const int RESPAWN_BUTTON_Y = CORNER_BUTTON_Y + CORNER_BUTTON_H + 4;
static const int SEAHORSE_TEST_BUTTON_X = SETTINGS_CORNER_BUTTON_X;
static const int SEAHORSE_TEST_BUTTON_Y = RESPAWN_BUTTON_Y + CORNER_BUTTON_H + 4;
static const int SUNFISH_TEST_BUTTON_X = SETTINGS_CORNER_BUTTON_X;
static const int SUNFISH_TEST_BUTTON_Y = SEAHORSE_TEST_BUTTON_Y + CORNER_BUTTON_H + 4;
static const int SNAIL_TEST_BUTTON_X = SETTINGS_CORNER_BUTTON_X;
static const int SNAIL_TEST_BUTTON_Y = SUNFISH_TEST_BUTTON_Y + CORNER_BUTTON_H + 4;
static const int CTHULHU_TEST_BUTTON_X = SETTINGS_CORNER_BUTTON_X;
static const int CTHULHU_TEST_BUTTON_Y = SNAIL_TEST_BUTTON_Y + CORNER_BUTTON_H + 4;
static const int JELLYFISH_TEST_BUTTON_X = SETTINGS_CORNER_BUTTON_X;
static const int JELLYFISH_TEST_BUTTON_Y = CTHULHU_TEST_BUTTON_Y + CORNER_BUTTON_H + 4;
static const int SQUID_TEST_BUTTON_X = SETTINGS_CORNER_BUTTON_X;
static const int SQUID_TEST_BUTTON_Y = JELLYFISH_TEST_BUTTON_Y + CORNER_BUTTON_H + 4;

static const int WIFI_PANEL_X = 8;
static const int WIFI_PANEL_Y = 28;
static const int WIFI_PANEL_W = 304;
static const int WIFI_PANEL_H = 208;
static const int WIFI_CLOSE_X = WIFI_PANEL_X + WIFI_PANEL_W - 32;
static const int WIFI_CLOSE_Y = WIFI_PANEL_Y + 8;
static const int WIFI_CLOSE_W = 24;
static const int WIFI_CLOSE_H = 22;
static const int WIFI_ROW_START_Y = WIFI_PANEL_Y + 42;
static const int WIFI_ROW_GAP = 31;
static const int WIFI_ROW_H = 22;
static const int WIFI_LABEL_X = WIFI_PANEL_X + 14;
static const int WIFI_VALUE_RIGHT_X = WIFI_PANEL_X + 198;
static const int WIFI_OFF_X = WIFI_PANEL_X + 214;
static const int WIFI_ON_X = WIFI_PANEL_X + 260;
static const int WIFI_TOGGLE_W = 38;
static const int WIFI_ACTION_X = WIFI_PANEL_X + 228;
static const int WIFI_ACTION_W = 70;
static const int WIFI_LIST_ROW_COUNT = 5;
static const int WIFI_LIST_ROW_Y = WIFI_PANEL_Y + 56;
static const int WIFI_LIST_ROW_H = 23;
static const int WIFI_KEY_START_Y = WIFI_PANEL_Y + 68;
static const int WIFI_KEY_H = 18;
static const int WIFI_KEY_GAP = 3;
static const int WIFI_KEYBOARD_SPECIAL_Y = WIFI_PANEL_Y + 153;
static const int WIFI_KEYBOARD_ACTION_Y = WIFI_PANEL_Y + 179;

static const int CAPTURE_BUTTON_X = SCREEN_W - 105;
static const int CAPTURE_PANEL_X = 36;
static const int CAPTURE_PANEL_Y = 46;
static const int CAPTURE_PANEL_W = 248;
static const int CAPTURE_PANEL_H = 154;
static const int CAPTURE_CLOSE_X = CAPTURE_PANEL_X + CAPTURE_PANEL_W - 32;
static const int CAPTURE_CLOSE_Y = CAPTURE_PANEL_Y + 8;
static const int CAPTURE_CLOSE_W = 24;
static const int CAPTURE_CLOSE_H = 22;
static const int CAPTURE_ROW_START_Y = CAPTURE_PANEL_Y + 40;
static const int CAPTURE_ROW_GAP = 28;
static const int CAPTURE_ROW_H = 22;
static const int CAPTURE_LABEL_X = CAPTURE_PANEL_X + 14;
static const int CAPTURE_VALUE_RIGHT_X = CAPTURE_PANEL_X + 154;
static const int CAPTURE_ACTION_X = CAPTURE_PANEL_X + 162;
static const int CAPTURE_ACTION_W = 70;

enum SettingsTab {
  SETTINGS_TAB_TANK,
  SETTINGS_TAB_SEAWEED,
  SETTINGS_TAB_CLOCK,
  SETTINGS_TAB_BACKGROUND
};

enum AutoSkySlot {
  AUTO_SKY_SUNRISE,
  AUTO_SKY_DAY,
  AUTO_SKY_SUNSET,
  AUTO_SKY_NIGHT,
  AUTO_SKY_SLOT_COUNT,
  AUTO_SKY_SLOT_NONE = 255
};

enum ClockField {
  CLOCK_FIELD_YEAR,
  CLOCK_FIELD_MONTH,
  CLOCK_FIELD_DAY,
  CLOCK_FIELD_HOUR,
  CLOCK_FIELD_MINUTE,
  CLOCK_FIELD_COUNT
};

enum ClockDisplayStyle {
  CLOCK_STYLE_SMALL_TEXT,
  CLOCK_STYLE_ASCII,
  CLOCK_STYLE_COUNT
};

enum ClockSmallPosition {
  CLOCK_SMALL_TOP,
  CLOCK_SMALL_BOTTOM,
  CLOCK_SMALL_POSITION_COUNT
};

enum WifiPanelMode {
  WIFI_PANEL_MAIN,
  WIFI_PANEL_NETWORKS,
  WIFI_PANEL_PASSWORD
};

enum KeyboardMode {
  KEYBOARD_LOWER,
  KEYBOARD_UPPER,
  KEYBOARD_SYMBOLS
};

enum LightScheduleDimmingMode {
  LIGHT_DIM_NONE,
  LIGHT_DIM_LCD,
  LIGHT_DIM_AMBIENT,
  LIGHT_DIM_BOTH,
  LIGHT_DIM_COUNT
};

// ------------------------------ Aquarium Controls ----------------------------
static const int MIN_FISH = 6;
static const int MAX_FISH = 36;
static const int DEFAULT_FISH = 24;

static const int MIN_BUBBLES = 0;
static const int MAX_BUBBLES = 50;
static const int DEFAULT_BUBBLES = 10;

static const int DEFAULT_SUNFISH_FREQUENCY = 12;
static const int SUNFISH_FREQUENCY_OPTIONS[] = {1, 2, 4, 6, 12, 60};
static constexpr int SUNFISH_FREQUENCY_OPTION_COUNT =
    sizeof(SUNFISH_FREQUENCY_OPTIONS) / sizeof(SUNFISH_FREQUENCY_OPTIONS[0]);
static const int DEFAULT_SEAHORSE_FREQUENCY = 2;
static const int SEAHORSE_FREQUENCY_OPTIONS[] = {1, 2, 4, 6, 12, 60};
static constexpr int SEAHORSE_FREQUENCY_OPTION_COUNT =
    sizeof(SEAHORSE_FREQUENCY_OPTIONS) / sizeof(SEAHORSE_FREQUENCY_OPTIONS[0]);
static const int DEFAULT_AUTO_FEED_FREQUENCY = 0;
static const int AUTO_FEED_FREQUENCY_OPTIONS[] = {0, 1, 2, 4, 6, 12, 60};
static constexpr int AUTO_FEED_FREQUENCY_OPTION_COUNT =
    sizeof(AUTO_FEED_FREQUENCY_OPTIONS) / sizeof(AUTO_FEED_FREQUENCY_OPTIONS[0]);
static const int DEFAULT_SNAIL_FREQUENCY = 2;
static const int DEFAULT_JELLYFISH_FREQUENCY = 1;
static const int CREATURE_FREQUENCY_OPTIONS[] = {0, 1, 2, 4, 6, 12, 60};
static constexpr int CREATURE_FREQUENCY_OPTION_COUNT =
    sizeof(CREATURE_FREQUENCY_OPTIONS) / sizeof(CREATURE_FREQUENCY_OPTIONS[0]);
static const int AUTO_FEED_SPRINKLE_COUNT = 9;
static const unsigned long AUTO_FEED_SPRINKLE_MIN_MS = 1200UL;
static const unsigned long AUTO_FEED_SPRINKLE_MAX_MS = 2800UL;
static const unsigned long AUTO_FEED_FIRST_DROP_MS = 2000UL;

static const int MIN_LCD_BACKLIGHT_BRIGHTNESS = 10;
static const int MAX_LCD_BACKLIGHT_BRIGHTNESS = 100;
static const int DEFAULT_LCD_BACKLIGHT_BRIGHTNESS = 100;
static const int LCD_BACKLIGHT_BRIGHTNESS_STEP = 5;
static const int MIN_AMBIENT_BRIGHTNESS = 5;
static const int MAX_AMBIENT_BRIGHTNESS = 100;
static const int DEFAULT_AMBIENT_BRIGHTNESS = 45;
static const int AMBIENT_BRIGHTNESS_STEP = 5;
static const bool DEFAULT_LIGHT_SCHEDULE_ENABLED = false;
static const int DEFAULT_LIGHT_SCHEDULE_START_HOUR = 8;
static const int DEFAULT_LIGHT_SCHEDULE_END_HOUR = 20;
static const int DEFAULT_LIGHT_SCHEDULE_DIM_MINUTES = 60;
static const LightScheduleDimmingMode DEFAULT_LIGHT_SCHEDULE_DIM_MODE = LIGHT_DIM_NONE;
static const int LIGHT_SCHEDULE_DIM_OPTIONS[] = {1, 5, 10, 15, 30, 60};
static constexpr int LIGHT_SCHEDULE_DIM_OPTION_COUNT =
    sizeof(LIGHT_SCHEDULE_DIM_OPTIONS) / sizeof(LIGHT_SCHEDULE_DIM_OPTIONS[0]);
static const unsigned long LIGHT_SCHEDULE_SERVICE_MS = 1000UL;
static const unsigned long LIGHT_SCHEDULE_TOUCH_WAKE_MS = 60000UL;
static const int LIGHT_SCHEDULE_UI_MIN_LCD_BRIGHTNESS = 35;

static const float MIN_SWAY = 0.25f;
static const float MAX_SWAY = 2.5f;
static const float DEFAULT_SWAY = 0.66f;

static const float MIN_SEAWEED_LENGTH = 0.80f;
static const float MAX_SEAWEED_LENGTH = 1.60f;
static const float DEFAULT_SEAWEED_LENGTH = 1.35f;

static const float MIN_SEAWEED_LENGTH_RANDOMNESS = 0.00f;
static const float MAX_SEAWEED_LENGTH_RANDOMNESS = 0.50f;
static const float DEFAULT_SEAWEED_LENGTH_RANDOMNESS = 0.35f;

static const int MAX_FLAKES = 16;
static const int MAX_FISH_POOL = 48;

static const float FISH_SWIM_WAVE_AMPLITUDE = 2.4f;
static const float FISH_SWIM_WAVE_SPEED = 2.6f;
static const float FISH_SWIM_WAVE_SPACING = 0.55f;

static const float FISH_AVOID_RADIUS_X = 52.0f;
static const float FISH_AVOID_RADIUS_Y = 20.0f;
static const float FISH_AVOID_STRENGTH = 3.0f;
static const float FISH_CENTER_Y_OFFSET = 7.0f;

static const float SUNFISH_EXIT_PAD = 52.0f;
static const float SUNFISH_CENTER_Y_OFFSET = 8.0f;
static const float SUNFISH_FISH_AVOID_RADIUS_X = 76.0f;
static const float SUNFISH_FISH_AVOID_RADIUS_Y = 34.0f;
static const float SUNFISH_FISH_AVOID_STRENGTH = 8.0f;
static const float SUNFISH_FISH_CLEAR_RADIUS_X = 46.0f;
static const float SUNFISH_FISH_CLEAR_RADIUS_Y = 22.0f;
static const int CTHULHU_SPAWN_CHANCE_PERCENT = 1;
static const unsigned long CTHULHU_FEED_PELLET_THRESHOLD = 1000UL;
static const float CTHULHU_FISH_AVOID_RADIUS_SCALE = 1.55f;
static const float CTHULHU_FISH_AVOID_STRENGTH_SCALE = 1.85f;
static const float CTHULHU_FISH_CLEAR_RADIUS_SCALE = 1.30f;

static const float SEAHORSE_EXIT_PAD = 48.0f;
static const float SEAHORSE_CENTER_X_OFFSET = 0.0f;
static const float SEAHORSE_CENTER_Y_OFFSET = 0.0f;
static const float SEAHORSE_FISH_AVOID_RADIUS_X = 58.0f;
static const float SEAHORSE_FISH_AVOID_RADIUS_Y = 38.0f;
static const float SEAHORSE_FISH_AVOID_STRENGTH = 6.0f;
static const float SEAHORSE_FISH_CLEAR_RADIUS_X = 34.0f;
static const float SEAHORSE_FISH_CLEAR_RADIUS_Y = 28.0f;
static const float SEAHORSE_SPEED_BOOST = 1.10f;
static const float VISITOR_CLEAR_RADIUS_X = 56.0f;
static const float VISITOR_CLEAR_RADIUS_Y = 38.0f;
static const float SNAIL_EXIT_PAD = 46.0f;
static const float SNAIL_CENTER_X_OFFSET = 9.0f;
static const float SNAIL_CENTER_Y_OFFSET = 7.0f;
static const float SNAIL_FISH_AVOID_RADIUS_X = 30.0f;
static const float SNAIL_FISH_AVOID_RADIUS_Y = 18.0f;
static const float SNAIL_FISH_AVOID_STRENGTH = 4.0f;
static const float SNAIL_FISH_CLEAR_RADIUS_X = 20.0f;
static const float SNAIL_FISH_CLEAR_RADIUS_Y = 12.0f;
static const unsigned long SNAIL_MIN_SPAWN_MS = 900000UL;   // 15 minutes
static const unsigned long SNAIL_MAX_SPAWN_MS = 2100000UL;  // 35 minutes
static const float JELLYFISH_CENTER_X_OFFSET = 12.0f;
static const float JELLYFISH_CENTER_Y_OFFSET = 15.0f;
static const float JELLYFISH_FISH_AVOID_RADIUS_X = 42.0f;
static const float JELLYFISH_FISH_AVOID_RADIUS_Y = 38.0f;
static const float JELLYFISH_FISH_AVOID_STRENGTH = 4.6f;
static const float JELLYFISH_FISH_CLEAR_RADIUS_X = 30.0f;
static const float JELLYFISH_FISH_CLEAR_RADIUS_Y = 26.0f;
static const float SQUID_EXIT_PAD = 34.0f;
static const float SQUID_CENTER_X_OFFSET = 20.0f;
static const float SQUID_CENTER_Y_OFFSET = 6.0f;
static const float SQUID_FISH_AVOID_RADIUS_X = 50.0f;
static const float SQUID_FISH_AVOID_RADIUS_Y = 24.0f;
static const float SQUID_FISH_AVOID_STRENGTH = 5.2f;
static const float SQUID_FISH_CLEAR_RADIUS_X = 32.0f;
static const float SQUID_FISH_CLEAR_RADIUS_Y = 16.0f;
static const bool SQUID_ENABLED = false;  // Prototype parked while the creature roster settles.

enum BackgroundStyle {
  BACKGROUND_STYLE_BLACK,
  BACKGROUND_STYLE_DITHERED,
  BACKGROUND_STYLE_SMOOTH,
  BACKGROUND_STYLE_FLOWERS,
  BACKGROUND_STYLE_COUNT
};
static const BackgroundStyle DEFAULT_BACKGROUND_STYLE = BACKGROUND_STYLE_DITHERED;
static const BackgroundStyle kBackgroundCycleStyles[] = {
    BACKGROUND_STYLE_BLACK,
    BACKGROUND_STYLE_DITHERED,
    BACKGROUND_STYLE_SMOOTH,
    BACKGROUND_STYLE_FLOWERS,
};
static const int BACKGROUND_CYCLE_STYLE_COUNT = sizeof(kBackgroundCycleStyles) / sizeof(kBackgroundCycleStyles[0]);

static const int CLOCK_MIN_YEAR = 2024;
static const int CLOCK_MAX_YEAR = 2099;
static const int DEFAULT_CLOCK_YEAR = 2026;
static const int DEFAULT_CLOCK_MONTH = 1;
static const int DEFAULT_CLOCK_DAY = 1;
static const int DEFAULT_CLOCK_HOUR = 12;
static const int DEFAULT_CLOCK_MINUTE = 0;

static constexpr const char* CLOCK_NTP_1 = "pool.ntp.org";
static constexpr const char* CLOCK_NTP_2 = "time.nist.gov";
static constexpr const char* CLOCK_NTP_3 = "time.google.com";
static const int DEFAULT_TIMEZONE_INDEX = 5;  // Central time, matching the original hard-coded default.

static const int MAX_WIFI_NETWORKS = 12;
static const int WIFI_SSID_MAX_LEN = 32;
static const int WIFI_PASS_MAX_LEN = 64;
static const unsigned long WIFI_CONNECT_TIMEOUT_MS = 18000UL;
static const unsigned long WIFI_RECONNECT_DELAY_MS = 15000UL;
static const unsigned long WIFI_SERVICE_ACTIVE_MS = 250UL;
static const unsigned long WIFI_SERVICE_UNSYNCED_MS = 1000UL;
static const unsigned long WIFI_SERVICE_IDLE_MS = 5000UL;
static const unsigned long WIFI_SERVICE_SYNCED_MS = 10000UL;
static const unsigned long NTP_RETRY_MS = 5000UL;
static const unsigned long NTP_REFRESH_MS = 3600000UL;
static const unsigned long BACKGROUND_RAINBOW_CYCLE_MS = 120000UL;
static const unsigned long BACKGROUND_RAINBOW_UPDATE_MS = 1000UL;

// ------------------------------ Objects --------------------------------------
struct Flake {
  bool active;
  float x, y;
  float vy;
  uint16_t color;
  uint8_t bites;
  unsigned long lastBiteMs;
};

struct Bubble {
  bool active;
  float x, y;
  float baseX;
  float vy;
  float phase;
  float swayAmp;
  float r;
  uint16_t color;
};

struct FishSpecies {
  const char* right;  // ASCII-only, faces right; mirrored at boot for vx < 0 (Font 2 safe)
  uint16_t baseColor;
};

struct Fish {
  bool active;
  int type;
  float x, y;
  float vx, vy;
  float speed;
  float phase;
  float wanderBias;
  int visualWidth;
  uint16_t displayColor;
  uint16_t renderColor;
  float depthBrightness;
};

struct Sunfish {
  bool active;
  bool cthulhu;
  float depth;
  float x;
  float y;
  float baseY;
  float vx;
  float phase;
  float colorPhase;
  unsigned long nextSpawnMs;
};

struct Seahorse {
  bool active;
  bool facingRight;
  float depth;
  float x;
  float y;
  float baseY;
  float vx;
  float phase;
  float finPhase;
  unsigned long nextSpawnMs;
  float targetX;
  float targetY;
  unsigned long dwellUntilMs;
  int8_t coralIdx;
};

struct Snail {
  bool active;
  bool facingRight;
  float depth;
  float x;
  float y;
  float vx;
  float phase;
  unsigned long nextSpawnMs;
};

struct Jellyfish {
  bool active;
  float depth;
  float x;
  float y;
  float baseY;
  float vx;
  float phase;
  unsigned long nextSpawnMs;
};

struct Squid {
  bool active;
  float depth;
  bool facingRight;
  float x;
  float y;
  float baseY;
  float vx;
  float phase;
  float burstPhase;
};

struct TimezoneOption {
  const char* label;
  const char* posix;
};

struct AsciiClockGlyph {
  char c;
  const char* rows[ASCII_CLOCK_ROWS];
};

struct AsciiClockFont {
  const char* label;
  uint8_t rowCount;
  uint8_t glyphGap;
  const AsciiClockGlyph* glyphs;
  uint8_t glyphCount;
};
// ==== clampVal template ====
template <typename T>
T clampVal(T v, T lo, T hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}
static bool cyberfishLedcAttach(uint8_t pin, uint32_t freq, uint8_t bits);
static void cyberfishLedcWrite(uint8_t pin, uint32_t duty);
static constexpr uint16_t RGB565(uint8_t r, uint8_t g, uint8_t b);
uint16_t scaleRgb565(uint16_t color, float brightness);
uint16_t randomBubbleColor();
uint16_t randomFoodColor();
int rgb565B8(uint16_t color);
uint16_t colorWheel565(uint16_t phase);
uint16_t rainbowColorAtMs(unsigned long now);
static char mirrorAsciiBracket(char c);
static bool buildMirroredGlyph(const char* right, char* leftOut, size_t outCap);
static void initFishMirrors();
inline const char* fishGlyphDrawing(const Fish& f);
void beginInternetTimeSync();
void cacheGlyphMetrics(const char* txt, uint8_t& lenOut, int16_t& widthOut, int16_t offsetsOut[]);
void initFishGlyphMetrics();
void copySafe(char* out, size_t outCap, const char* src);
void appendCharSafe(char* out, size_t outCap, char c);
void removeLastChar(char* out);
void formatShortText(char* out, size_t outCap, const char* src, size_t maxChars);
void markSettingsDirty();
int displayRotation();
void applyTouchOrientation();
void applyDisplayOrientation(bool clearScreen);
void setDisplayFlip180(bool flipped);
void invalidateBackgroundGradientCache();
void releaseGradientBandCache();
float aquariumTimeSec();
static inline float wrappedSinf(float radians);
void setCaptureStatus(const char* status, bool toast);
void beginCaptureSdBus();
void restoreTftBus();
void writeLE16(File& file, uint16_t value);
void writeLE32(File& file, uint32_t value);
void writeBmpHeader(File& file);
bool writeBmpSpriteRow(File& file, TFT_eSprite& s, int localY);
void capturePath(char* out, size_t outCap, bool sequence, unsigned long index);
unsigned long findNextCaptureIndex(bool sequence, unsigned long startIndex);
bool ensureCaptureSdReady();
bool checkCaptureSdReady();
void freeRenderBuffersForCaptureSd(bool resetCaptureState);
bool checkCaptureSdReadyLowMemory();
bool beginCaptureSequenceSession();
bool beginCaptureSequenceSessionLowMemory();
bool saveBmpToSd(TFT_eSprite& s, const char* path);
bool saveNextCaptureFrame(TFT_eSprite& s, bool sequence, bool showToast);
void requestSingleCapture();
void stopCaptureRecording(bool showToast);
void setCaptureSequenceEnabled(bool enabled);
float frand(float a, float b);
int fishVisualWidth(const Fish& f);
inline int activeFishLimit();
inline int activeBubbleLimit();
inline bool fishAvoidanceEnabled();
int normalizeSunfishFrequency(int value);
int normalizeSeahorseFrequency(int value);
int normalizeAutoFeedFrequency(int value);
int normalizeCreatureFrequency(int value);
void cycleSunfishFrequency(int delta);
void cycleSeahorseFrequency(int delta);
void cycleAutoFeedFrequency(int delta);
void cycleSnailFrequency(int delta);
void cycleJellyfishFrequency(int delta);
unsigned long sunfishSpawnIntervalMs();
unsigned long seahorseSpawnIntervalMs();
unsigned long autoFeedIntervalMs();
unsigned long snailSpawnIntervalMs();
unsigned long jellyfishSpawnIntervalMs();
inline uint8_t fishGlyphLength(const Fish& f);
inline const int16_t* fishGlyphOffsets(const Fish& f);
int screenMapX(int rawX);
int screenMapY(int rawY);
int physicalMapX(int rawX);
int physicalMapY(int rawY);
int16_t touchBestTwoAverage(int16_t a, int16_t b, int16_t c);
bool initTouchHardware();
bool readSharedSpiTouchPoint(int& sx, int& sy);
bool readTouchPoint(int& sx, int& sy);
bool isLeapYear(int year);
int daysInMonth(int year, int month);
void normalizeClockDate();
void incrementClockDay();
void decrementClockDay();
void addClockMinute(int delta);
void updateClock(unsigned long now);
void resetClockTick();
void selectClockField(int delta);
void adjustClockField(int delta);
const char* clockFieldName();
void formatClockFieldValue(char* out, size_t outCap);
void formatClockDisplay(char* out, size_t outCap);
void formatClockTimeOnly(char* out, size_t outCap, bool includeMeridiem);
const AsciiClockFont& currentAsciiClockFont();
void adjustAsciiClockFont(int delta);
const AsciiClockGlyph& asciiClockGlyphFor(const AsciiClockFont& font, char c);
int asciiClockGlyphWidth(const AsciiClockFont& font, const AsciiClockGlyph& glyph);
int asciiClockTextCols(const char* text, const AsciiClockFont& font);
void appendAsciiClockGlyphRow(char* out, size_t outCap, const AsciiClockFont& font, const AsciiClockGlyph& glyph,                               int row);
void trimTrailingSpaces(char* out);
char mirroredClockChar(char c);
void mirrorClockTextInPlace(char* text);
uint16_t activeRainbowColor();
bool activeClockTextRainbowEnabled();
uint16_t storedActiveClockTextColor();
uint16_t activeClockTextColor();
uint16_t currentAsciiClockTextColor();
uint16_t currentSmallClockTextColor();
void setActiveClockTextColor(uint16_t color);
void setActiveClockTextRainbowEnabled(bool enabled);
const TimezoneOption& currentTimezone();
void cycleTimezone(int delta);
const char* backgroundStyleName();
bool backgroundUsesGradientColor();
const char* autoSkySlotName(AutoSkySlot slot);
uint16_t autoSkySlotColor(AutoSkySlot slot);
uint16_t blendRgb565(uint16_t a, uint16_t b, int t, int span);
uint16_t autoSkyColorForSecond(int secondOfDay);
uint16_t currentAutoSkyColor();
uint16_t activeBackgroundGradientColor();
int backgroundCycleIndex(BackgroundStyle style);
void cycleBackgroundStyle(int delta);
void setBackgroundGradientColor(uint16_t color);
void setBackgroundRainbowEnabled(bool enabled);
void setAutoSkyEnabled(bool enabled);
void setAutoSkySlotColor(AutoSkySlot slot, uint16_t color);
void serviceBackgroundRainbow(unsigned long now);
void serviceAutoSky();
uint16_t activeAmbientLightColor();
bool lightScheduleControlsLcd();
bool lightScheduleControlsAmbient();
int lightScheduleSecondOfDay(unsigned long now);
int lightScheduleBaseScalePercent(unsigned long now);
int lightScheduleWakeScalePercent(unsigned long now);
int lightScheduleScalePercent(unsigned long now);
bool lightScheduleLcdUiGuardActive();
int scheduledLcdBrightness(unsigned long now);
int scheduledAmbientBrightness(unsigned long now);
void writePwmPin(int pin, bool pwmReady, int duty, bool activeLow);
void applyLcdBacklight();
void applyAmbientLight();
void applyLightingOutputs();
bool wakeLightScheduleFromTouch(unsigned long now);
bool attachLightingPin(int pin, bool activeLow);
void initLightingHardware();
void setAmbientLightColor(uint16_t color);
void setAmbientLightRainbowEnabled(bool enabled);
void setAmbientLightEnabled(bool enabled);
void adjustLcdBacklightBrightness(int delta);
void adjustAmbientLightBrightness(int delta);
void setAmbientLightLinkedToBackground(bool linked);
LightScheduleDimmingMode normalizeLightScheduleDimmingMode(int mode);
const char* lightScheduleDimmingName();
int normalizeLightScheduleDimMinutes(int value);
void sanitizeLightingSettings();
void keepLightScheduleLcdAwakeIfNeeded(unsigned long now);
void setLightScheduleEnabled(bool enabled);
void adjustLightScheduleHour(int& hour, int delta);
void cycleLightScheduleDimMinutes(int delta);
void cycleLightScheduleDimmingMode(int delta);
void serviceLightSchedule(unsigned long now);
BackgroundStyle normalizeBackgroundStyle(uint8_t savedStyle);
BackgroundStyle legacyBackgroundStyle(uint8_t savedMode, uint8_t savedVersion);
uint16_t legacyBackgroundColor(uint8_t savedMode, uint8_t savedVersion);
int color6To8(int v6);
int gradientNoiseThreshold(int x, int y);
int gradientBayerThreshold(int x, int y, int scale);
int gradientDitherThreshold(int x, int y, int pattern, int scale);
void gradientRgbAtT(const uint16_t* colors, const uint8_t* stops, int count, int t255, int& r8, int& g8, int& b8);
uint16_t rgb565From888(int r8, int g8, int b8);
void buildGradientColorsFromTop(uint16_t topColor, uint16_t* colorsOut, int count);
uint16_t swap565(uint16_t color);
void applyRenderViewport(TFT_eSprite& s);
void clearRenderSurface(TFT_eSprite& s);
void drawVerticalGradientStops(TFT_eSprite& s, const uint16_t* colors, const uint8_t* stops, int stopCount, int gradientHeight,                                int ditherPattern, int ditherScale, int ditherAmplitude);
void buildGradientBandCache(const uint16_t* colors, const uint8_t* stops, int stopCount, int ditherPattern, int ditherScale,                             int ditherAmplitude);
void drawTopGradientBackground(TFT_eSprite& s, uint16_t topColor, int ditherPattern, int ditherScale, int ditherAmplitude);
void drawCachedTopGradientBackground(TFT_eSprite& s, BackgroundStyle style, uint16_t topColor, int ditherPattern,                                      int ditherScale, int ditherAmplitude);
void allocateGradientBandCache();
bool createMainCanvas(int colorDepth, int renderHeight);
bool allocateMainCanvas();
void savePersistentState();
void loadPersistentState();
void serviceSettingsPersistence(unsigned long now);
void setWifiStatus(const char* text);
const char* internetTimeStatus();
void ensureWifiRadioStarted();
void clearWifiScanResults();
bool wifiSsidAlreadyListed(const char* ssid);
void startWifiScan();
void finishWifiScanIfReady();
bool syncClockFromSystemTime(bool markDirty);
void startWifiConnect(const char* ssid, const char* pass, bool savePendingCredentials);
void setWifiEnabled(bool enabled);
void serviceInternetTime(unsigned long now);
unsigned long wifiServiceIntervalMs();
void serviceWifi(unsigned long now);
uint16_t randomFlowerColor(int index);
void randomizeFlowers();
void drawThickLine(TFT_eSprite& s, int x0, int y0, int x1, int y1, uint16_t color);
void drawActionRow(TFT_eSprite& s, int rowY, const char* label, const char* actionLabel);
void rebuildPixelFlowerGeometry();
void drawPixelFlower(TFT_eSprite& s, int flowerIndex, uint16_t color);
void drawFlowerBackground(TFT_eSprite& s);
void drawBackground(TFT_eSprite& s, float tSec);
void noteFeedPelletSpawned();
void spawnFlake(float x, float y);
float randomFishDepthBrightness();
void refreshFishRenderColor(Fish& f);
void refreshFishDepth(Fish& f);
void activateFish(Fish& f, bool activeNow, int forcedType = -1);
void buildSpeciesSchedule(uint8_t* schedule, int cap);
void applyFishPopulation();
bool fishSpawnClear(int fishIndex, float x, float y, float minGapX, float minGapY);
void spreadInitialFishLayout();
void respawnFishPopulation();
void resetBubble(Bubble& b, bool spreadOut);
void applyBubblePopulation(bool spreadNew);
void updateFlakes(float dt);
void updateBubbles(float dt);
int closestFlakeForFish(const Fish& f, float maxDist);
void steerFishAwayFromSunfish(Fish& f, float fishCenterX, float fishCenterY, float dt);
void steerFishAwayFromSeahorse(Fish& f, float fishCenterX, float fishCenterY, float dt, int si);
void steerFishAwayFromSnail(Fish& f, float fishCenterX, float fishCenterY, float dt);
void steerFishAwayFromJellyfish(Fish& f, float fishCenterX, float fishCenterY, float dt);
void steerFishAwayFromSquid(Fish& f, float fishCenterX, float fishCenterY, float dt);
void keepFishOutsideSunfish(Fish& f);
void keepFishOutsideSeahorse(Fish& f, int si);
void keepFishOutsideSnail(Fish& f);
void keepFishOutsideJellyfish(Fish& f);
void keepFishOutsideSquid(Fish& f);
void updateFish(float dt);
bool timeReached(unsigned long now, unsigned long target);
void startAutoFeedSprinkle(unsigned long now);
void dropNextAutoFeedFlake();
void serviceAutoFeedSprinkle(unsigned long now);
void serviceAutoFeed(unsigned long now);
void scheduleSunfishSpawn(unsigned long now);
bool shouldSpawnCthulhu();
void spawnSunfish(unsigned long now);
void spawnSunfishAtCenter(unsigned long now);
void spawnCthulhuAtCenter(unsigned long now);
void updateSunfish(unsigned long now, float dt);
void scheduleSeahorseSpawn(unsigned long now);
void spawnSeahorse(unsigned long now);
void spawnSeahorseAtCenter(unsigned long now);
void updateSeahorse(unsigned long now, float dt);
void updateSeahorseOne(Seahorse& sh, unsigned long now, float dt, int si);
void scheduleSnailSpawn(unsigned long now);
void spawnSnail(unsigned long now);
void spawnSnailAtCenter(unsigned long now);
void updateSnail(unsigned long now, float dt);
void scheduleJellyfishSpawn(unsigned long now);
void spawnJellyfish(unsigned long now);
void spawnJellyfishAtCenter(unsigned long now);
void spawnDebugJellyfish(unsigned long now);
void updateJellyfish(unsigned long now, float dt);
void spawnSquidAtCenter(unsigned long now);
void updateSquid(unsigned long now, float dt);
void keepVisitorsSeparated();
void seaweedPointAt(float u, float bx, int y0, float bladeHeight, float sway, float tSec, int bladeIndex, float& x, float& y);
void drawSeaweedBranches(TFT_eSprite& s, int bladeIndex, float bladeHeight, float sway, float tSec,                          float bx, int y0);
void drawSeaweed(TFT_eSprite& s, float tSec);
void drawForeReef(TFT_eSprite& s, float tSec);
void drawBackKelp(TFT_eSprite& s, float tSec);
void drawFarTerrain(TFT_eSprite& s);
void drawForeTerrain(TFT_eSprite& s);
void drawFlakes(TFT_eSprite& s);
void drawBubbles(TFT_eSprite& s);
void drawFish(TFT_eSprite& s);
uint16_t sunfishColor(float tSec);
uint16_t cthulhuColor(float tSec);
void drawSunfishGlyph(TFT_eSprite& s, const char* glyph, int x, int y);
void drawCthulhu(TFT_eSprite& s, float t, int cx, int cy);
void drawSunfish(TFT_eSprite& s);
uint16_t seahorseColor(float tSec);
char mirrorSeahorseGlyph(char glyph);
void drawSeahorseGlyph(TFT_eSprite& s, char glyph, int x, int y);
void drawSeahorse(TFT_eSprite& s);
void drawSeahorseOne(TFT_eSprite& s, const Seahorse& sh, float t);
void initResidents(unsigned long now);
void initReef();
void serviceTankReroll(unsigned long now);
uint16_t snailColor(float tSec);
void drawSnail(TFT_eSprite& s);
uint16_t jellyfishColor(float tSec);
void drawJellyfish(TFT_eSprite& s);
uint16_t squidColor(float tSec);
void drawSquid(TFT_eSprite& s);
void drawAsciiClockBackground(TFT_eSprite& s);
void drawMirroredSmallClock(TFT_eSprite& s, const char* line, int y);
void drawClock(TFT_eSprite& s);
bool hudButtonFlashActive(unsigned long untilMs);
void drawHud(TFT_eSprite& s);
void drawButton(TFT_eSprite& s, int x, int y, int w, int h, const char* label, uint16_t fg, uint16_t bg);
void drawSettingRow(TFT_eSprite& s, int rowY, const char* label, const char* value);
void formatHourlyFrequency(char* buf, size_t len, int frequency);
void drawEventFrequencyRow(TFT_eSprite& s, int rowY, const char* label, int frequency);
void drawEventActionRow(TFT_eSprite& s, int rowY, const char* label, const char* actionLabel);
void drawCreatureFrequencyRow(TFT_eSprite& s, int rowY, const char* label, int frequency);
void drawSettingToggleRow(TFT_eSprite& s, int rowY, const char* label, const char* leftLabel, const char* rightLabel,                           bool leftActive, bool rightActive);
void drawSettingStatusRow(TFT_eSprite& s, int rowY, const char* label, const char* value);
void drawWifiPanelBase(TFT_eSprite& s, const char* title);
void drawWifiToggleRow(TFT_eSprite& s, int rowY, const char* label, bool offActive, bool onActive);
void drawWifiStatusRow(TFT_eSprite& s, int rowY, const char* label, const char* value);
void drawWifiActionRow(TFT_eSprite& s, int rowY, const char* label, const char* value, const char* actionLabel);
void drawWifiStepRow(TFT_eSprite& s, int rowY, const char* label, const char* value);
const char* keyboardRowText(int row);
void keyboardKeyBounds(int row, int keyIndex, int& x, int& y, int& w, int& h);
void drawKeyboardKeys(TFT_eSprite& s);
void drawWifiMainPanel(TFT_eSprite& s);
void drawWifiNetworksPanel(TFT_eSprite& s);
void drawWifiPasswordPanel(TFT_eSprite& s);
void drawWifiPanel(TFT_eSprite& s);
void drawCaptureValueRow(TFT_eSprite& s, int rowY, const char* label, const char* value, const char* actionLabel);
void drawCapturePanel(TFT_eSprite& s);
void drawCaptureToast(TFT_eSprite& s);
void drawSettingsTabs(TFT_eSprite& s);
void drawClockEnableStyleRow(TFT_eSprite& s);
void drawClockSettings(TFT_eSprite& s);
void drawClockStyleChoiceRow(TFT_eSprite& s, int rowY, const char* label, const char* leftLabel, const char* rightLabel,                              bool leftActive, bool rightActive);
void drawClockStyleColorRow(TFT_eSprite& s);
void drawClockStyleFontRow(TFT_eSprite& s);
void drawClockColorPanel(TFT_eSprite& s);
void drawRainbowSwatch(TFT_eSprite& s, int x, int y, int w, int h, int radius);
void drawBackgroundColorRow(TFT_eSprite& s, int rowY);
bool backgroundColorPickerEditingAutoSky();
void drawBackgroundAutoSkyRow(TFT_eSprite& s, int rowY);
void drawBackgroundColorPanel(TFT_eSprite& s);
void drawAutoSkyPanel(TFT_eSprite& s);
void drawBacklightValueRow(TFT_eSprite& s, int rowY, const char* label, const char* value);
void drawBacklightToggleRow(TFT_eSprite& s, int rowY, const char* label, const char* leftLabel, const char* rightLabel,                             bool leftActive, bool rightActive);
void formatScheduleHour(char* out, size_t outCap, int hour);
void formatScheduleDimTime(char* out, size_t outCap);
void drawLightScheduleValueRow(TFT_eSprite& s, int rowY, const char* label, const char* value);
void drawLightScheduleToggleRow(TFT_eSprite& s, int rowY);
void drawBacklightColorRow(TFT_eSprite& s, int rowY);
void drawBacklightPanel(TFT_eSprite& s);
void drawLightColorModePanel(TFT_eSprite& s);
void drawLightSchedulePanel(TFT_eSprite& s);
void drawAmbientColorPanel(TFT_eSprite& s);
void drawClockStylePanel(TFT_eSprite& s);
void drawSettingsPanel(TFT_eSprite& s);
void drawEventsPanel(TFT_eSprite& s);
void drawCreaturesPanel(TFT_eSprite& s);
void serviceCaptureAfterDraw(TFT_eSprite& s);
void serviceSerialShot();
void drawSceneLayers(TFT_eSprite& s, bool captureEnabledForSurface, bool drawBackgroundLayer,                      bool drawCaptureUi);
void endCaptureSdSession();
void restoreMainCanvasAfterSlowCapture();
bool saveCaptureFrameSlowBmp(bool sequence, bool showToast);
bool saveSingleCaptureSlowBmp(bool showToast);
void renderFrame();
bool inside(int x, int y, int rx, int ry, int rw, int rh);
void handleWifiPasswordTouch(int x, int y);
void handleWifiNetworksTouch(int x, int y);
void handleWifiMainTouch(int x, int y);
void handleWifiPanelTouch(int x, int y);
void handleCapturePanelTouch(int x, int y);
void handleClockColorPanelTouch(int x, int y);
void handleBackgroundColorPanelTouch(int x, int y);
void openAutoSkyColourPicker(AutoSkySlot slot);
void handleAutoSkyPanelTouch(int x, int y);
void handleAmbientColorPanelTouch(int x, int y);
void handleBacklightPanelTouch(int x, int y);
void handleLightColorModePanelTouch(int x, int y);
void handleLightSchedulePanelTouch(int x, int y);
void handleClockStylePanelTouch(int x, int y);
void serviceBootButton(unsigned long now);
void handleEventsPanelTouch(int x, int y);
void handleCreaturesPanelTouch(int x, int y);
void processTouch();
void setup();
void loop();
// ==== end forward declarations ====

static const TimezoneOption timezoneOptions[] = {
    {"UTC", "UTC0"},
    {"Hawaii", "HST10"},
    {"Alaska", "AKST9AKDT,M3.2.0/2,M11.1.0/2"},
    {"Pacific", "PST8PDT,M3.2.0/2,M11.1.0/2"},
    {"Mountain", "MST7MDT,M3.2.0/2,M11.1.0/2"},
    {"Central", "CST6CDT,M3.2.0/2,M11.1.0/2"},
    {"Eastern", "EST5EDT,M3.2.0/2,M11.1.0/2"},
    {"Atlantic", "AST4ADT,M3.2.0/2,M11.1.0/2"},
    {"Newfound", "NST3:30NDT,M3.2.0/2,M11.1.0/2"},
    {"UTC-3", "UTC3"},
    {"UTC-2", "UTC2"},
    {"UTC-1", "UTC1"},
    {"UK", "GMT0BST,M3.5.0/1,M10.5.0/2"},
    {"Central EU", "CET-1CEST,M3.5.0/2,M10.5.0/3"},
    {"Eastern EU", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"UTC+3", "UTC-3"},
    {"Iran", "IRST-3:30"},
    {"Gulf", "GST-4"},
    {"UTC+5", "UTC-5"},
    {"India", "IST-5:30"},
    {"UTC+6", "UTC-6"},
    {"UTC+7", "UTC-7"},
    {"China", "CST-8"},
    {"Japan", "JST-9"},
    {"Darwin", "ACST-9:30"},
    {"Sydney", "AEST-10AEDT,M10.1.0/2,M4.1.0/3"},
    {"UTC+11", "UTC-11"},
    {"New Zealand", "NZST-12NZDT,M9.5.0/2,M4.1.0/3"},
    {"UTC+13", "UTC-13"},
    {"UTC+14", "UTC-14"},
};
static constexpr int TIMEZONE_COUNT = sizeof(timezoneOptions) / sizeof(timezoneOptions[0]);

// RGB565 theme colours (names match your list)
static constexpr uint16_t RGB565(uint8_t r, uint8_t g, uint8_t b) {
  return uint16_t((r & 0xF8) << 8 | (g & 0xFC) << 3 | (b >> 3));
}

uint16_t scaleRgb565(uint16_t color, float brightness) {
  if (brightness < 0.0f) brightness = 0.0f;
  if (brightness > 1.0f) brightness = 1.0f;
  uint16_t r = (uint16_t)(((color >> 11) & 0x1F) * brightness);
  uint16_t g = (uint16_t)(((color >> 5) & 0x3F) * brightness);
  uint16_t b = (uint16_t)((color & 0x1F) * brightness);
  return (uint16_t)((r << 11) | (g << 5) | b);
}


// --------------------------- UI i18n (EN / 中文) ------------------------------
static uint8_t uiLang = 0;  // 0 = English, 1 = Chinese

struct UiTrEntry { const char* en; const char* cn; };
static const UiTrEntry kUiTranslations[] = {
    {"Settings", "设置"},
    {"Fish Population", "鱼群数量"},
    {"Bubble Amount", "气泡数量"},
    {"Timed Events", "定时事件"},
    {"Events", "事件"},
    {"Flip Display", "画面翻转"},
    {"Neon Glow", "霓虹光晕"},
    {"Off", "关"},
    {"On", "开"},
    {"OFF", "关"},
    {"ON", "开"},
    {"Lite", "弱"},
    {"Full", "强"},
    {"Sway", "摆动"},
    {"Length", "长度"},
    {"Length Rand", "长度随机"},
    {"Style", "风格"},
    {"Flowers", "花朵"},
    {"Randomize", "随机"},
    {"Auto Sky", "自动天空"},
    {"Language", "中文"},
    {"Tank", "鱼缸"},
    {"Seaweed", "水草"},
    {"Clock", "时钟"},
    {"Backgrd", "背景"},
    {"Man", "手动"},
    {"Net", "网络"},
    {"Format", "格式"},
    {"Internet", "联网"},
    {"Timezone", "时区"},
    {"Prev", "上项"},
    {"Next", "下项"},
    {"Time", "时间"},
    {"Clock Style", "时钟样式"},
    {"Clock Colour", "时钟颜色"},
    {"%s Colour", "%s 颜色"},
    {"Colour", "颜色"},
    {"Font", "字体"},
    {"ASCII", "字符"},
    {"Flip Clock", "翻转时钟"},
    {"Position", "位置"},
    {"Top", "顶部"},
    {"Bottom", "底部"},
    {"Small", "小"},
    {"Large", "大"},
    {"Background Colour", "背景颜色"},
    {"BG", "背景"},
    {"BG Linked", "联动"},
    {"Capture", "截图"},
    {"Frames", "帧数"},
    {"Every frame", "每帧"},
    {"Start", "开始"},
    {"End", "结束"},
    {"Save", "保存"},
    {"Cancel", "取消"},
    {"Wait", "稍候"},
    {"List", "列表"},
    {"Last", "上次"},
    {"None", "无"},
    {"WiFi Networks", "网络列表"},
    {"Network", "网络"},
    {"Status", "状态"},
    {"Scanning...", "扫描中..."},
    {"No networks found", "未找到网络"},
    {"(none)", "无"},
    {"open", "开放"},
    {"Back", "返回"},
    {"Scan", "扫描"},
    {"Space", "空格"},
    {"Del", "删"},
    {"SHIFT", "大写"},
    {"lower", "小写"},
    {"SYM", "符号"},
    {"Backlight", "背光"},
    {"LCD Bright", "屏幕亮度"},
    {"Dimming", "自动调光"},
    {"Dim Time", "调光时长"},
    {"Light Schedule", "灯光计划"},
    {"Schedule", "计划"},
    {"Mode", "模式"},
    {"Colour Mode", "颜色模式"},
    {"Ambient", "氛围灯"},
    {"Ambient Colour", "氛围颜色"},
    {"Amb Bright", "氛围亮度"},
    {"Sunrise", "日出"},
    {"Sunset", "日落"},
    {"Day", "白天"},
    {"Night", "夜晚"},
    {"Pick the colours for time of day", "选择各时段颜色"},
    {"Pick", "选择"},
    {"Auto Feed", "自动喂食"},
    {"Creatures", "生物"},
    {"Open", "打开"},
    {"Creature Events", "生物事件"},
    {"Sunfish", "翻车鱼"},
    {"Seadragon", "叶海龙"},
    {"Crab", "螃蟹"},
    {"Jellyfish", "水母"},
    {"Squid", "鱿鱼"},
    {"Year", "年"},
    {"Month", "月"},
    {"Hour", "时"},
    {"Minute", "分"},
    {"Black", "纯黑"},
    {"Dithered", "抖动"},
    {"Smooth", "平滑"},
    {"Background", "背景"},
    {"Manual", "手动"},
    {"WiFi Off", "网络关"},
    {"Connecting", "连接中"},
    {"Waiting WiFi", "等网络"},
    {"Synced", "已同步"},
    {"Syncing", "同步中"},
    {"%d/hr", "每小时%d"},
    {"%dm", "%d分"},
    {"%ds", "%d秒"},
    {"password", "密码"},
    {"Join", "连接"},
    {"Check", "检测"},
};

const char* uiT(const char* txt) {
  if (uiLang == 0 || !txt) return txt;
  for (size_t i = 0; i < sizeof(kUiTranslations) / sizeof(kUiTranslations[0]); ++i)
    if (strcmp(kUiTranslations[i].en, txt) == 0) return kUiTranslations[i].cn;
  return txt;
}

static const UiGlyph* uiFindGlyph(uint32_t cp) {  // kUiCjkFont is sorted by codepoint
  int lo = 0, hi = kUiCjkCount - 1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    if (kUiCjkFont[mid].cp == cp) return &kUiCjkFont[mid];
    if (kUiCjkFont[mid].cp < cp) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}

static uint32_t uiDecodeUtf8(const char* s, int& adv) {
  const uint8_t c = (uint8_t)s[0];
  if (c < 0x80) { adv = 1; return c; }
  if ((c & 0xE0) == 0xC0 && (((uint8_t)s[1]) & 0xC0) == 0x80) {
    adv = 2; return ((c & 0x1F) << 6) | ((uint8_t)s[1] & 0x3F);
  }
  if ((c & 0xF0) == 0xE0 && (((uint8_t)s[1]) & 0xC0) == 0x80 && (((uint8_t)s[2]) & 0xC0) == 0x80) {
    adv = 3; return ((c & 0x0F) << 12) | (((uint8_t)s[1] & 0x3F) << 6) | ((uint8_t)s[2] & 0x3F);
  }
  adv = 1; return c;
}

static int uiGlyphWidth(TFT_eSprite& s, uint32_t cp) {
  if (cp > 0x7F) return 16;
  return (int)s.textWidth(String((char)cp));
}

static int uiTextWidth(TFT_eSprite& s, const char* txt) {
  int w = 0;
  while (*txt) {
    int adv; const uint32_t cp = uiDecodeUtf8(txt, adv);
    w += uiGlyphWidth(s, cp);
    txt += adv;
  }
  return w;
}

static void drawUiCjkGlyph(TFT_eSprite& s, const UiGlyph& g, int x, int y, uint16_t fg, uint16_t bg) {
  const bool tr = (bg == TFT_TRANSPARENT);
  for (int r = 0; r < 16; ++r) {
    const uint16_t row = g.rows[r];
    if (!tr && row == 0x0000) { s.drawFastHLine(x, y + r, 16, bg); continue; }
    if (row == 0xFFFF) { s.drawFastHLine(x, y + r, 16, fg); continue; }
    for (int c = 0; c < 16; ++c) {
      if (row & (0x8000 >> c)) s.drawPixel(x + c, y + r, fg);
      else if (!tr) s.drawPixel(x + c, y + r, bg);
    }
  }
}

// Datum-aware UTF-8 text renderer mixing sprite font 2 ASCII with 16x16 CJK.
void drawUiText(TFT_eSprite& s, const char* txt, int x, int y) {
  if (!txt) return;
  const uint8_t datum = s.getTextDatum();
  int sx = x;
  const int w = uiTextWidth(s, txt);
  if (datum == TC_DATUM || datum == MC_DATUM || datum == BC_DATUM) sx = x - w / 2;
  else if (datum == TR_DATUM || datum == MR_DATUM || datum == BR_DATUM) sx = x - w;
  int top = y;
  if (datum == ML_DATUM || datum == MC_DATUM || datum == MR_DATUM) top = y - 8;
  else if (datum >= BL_DATUM && datum <= BR_DATUM) top = y - 14;

  const uint16_t fg = s.textcolor;
  const uint16_t bg = s.textbgcolor;
  s.setTextDatum(TL_DATUM);
  while (*txt) {
    int adv; const uint32_t cp = uiDecodeUtf8(txt, adv);
    if (cp <= 0x7F) {
      s.setTextColor(fg, bg);
      s.drawChar((uint16_t)cp, sx, top);
      sx += uiGlyphWidth(s, cp);
    } else {
      const UiGlyph* g = uiFindGlyph(cp);
      if (g) drawUiCjkGlyph(s, *g, sx, top, fg, bg);
      sx += 16;
    }
    txt += adv;
  }
  s.setTextDatum(datum);
}

uint16_t randomBubbleColor() {
  if (random(0, 12) == 0) return neon::kBubbleRare;
  return neon::kBubbleCore;
}

uint16_t randomFoodColor() {
  return (random(0, 1) == 0) ? neon::kFlakeA : neon::kFlakeB;
}

int rgb565R8(uint16_t color) { return ((color >> 11) & 0x1F) * 255 / 31; }
int rgb565G8(uint16_t color) { return ((color >> 5) & 0x3F) * 255 / 63; }
int rgb565B8(uint16_t color) { return (color & 0x1F) * 255 / 31; }

uint16_t colorWheel565(uint16_t phase) {
  phase %= 1536;
  uint8_t segment = phase / 256;
  uint8_t offset = phase & 0xFF;
  uint8_t inv = 255 - offset;

  switch (segment) {
    case 0:
      return RGB565(255, offset, 0);
    case 1:
      return RGB565(inv, 255, 0);
    case 2:
      return RGB565(0, 255, offset);
    case 3:
      return RGB565(0, inv, 255);
    case 4:
      return RGB565(offset, 0, 255);
    default:
      return RGB565(255, 0, inv);
  }
}

uint16_t rainbowColorAtMs(unsigned long now) {
  uint32_t phase = ((now % BACKGROUND_RAINBOW_CYCLE_MS) * 1536UL) / BACKGROUND_RAINBOW_CYCLE_MS;
  return colorWheel565((uint16_t)phase);
}

static const uint16_t DEFAULT_ASCII_CLOCK_COLOR = RGB565(0, 20, 95);
static const uint16_t DEFAULT_SMALL_CLOCK_COLOR = TFT_WHITE;
static const uint16_t DEFAULT_BACKGROUND_GRADIENT_COLOR = RGB565(0, 8, 255);
static const uint16_t DEFAULT_BACKGROUND_PURPLE_COLOR = RGB565(108, 6, 220);
static const uint16_t DEFAULT_AUTO_SKY_SUNRISE_COLOR = RGB565(255, 128, 20);
static const uint16_t DEFAULT_AUTO_SKY_DAY_COLOR = DEFAULT_BACKGROUND_GRADIENT_COLOR;
static const uint16_t DEFAULT_AUTO_SKY_SUNSET_COLOR = RGB565(255, 96, 16);
static const uint16_t DEFAULT_AUTO_SKY_NIGHT_COLOR = DEFAULT_BACKGROUND_PURPLE_COLOR;

static const uint16_t kBackgroundColorPalette[] = {
    DEFAULT_BACKGROUND_GRADIENT_COLOR,
    DEFAULT_BACKGROUND_PURPLE_COLOR,
    RGB565(0, 180, 255),
    RGB565(0, 220, 220),
    RGB565(0, 180, 120),
    RGB565(40, 220, 80),
    RGB565(160, 255, 40),
    RGB565(255, 220, 40),
    RGB565(255, 128, 20),
    RGB565(255, 40, 40),
    RGB565(255, 120, 200),
    RGB565(220, 60, 255),
    RGB565(120, 80, 255),
    RGB565(80, 180, 255),
    RGB565(40, 80, 255),
    RGB565(156, 120, 255),
    DEFAULT_ASCII_CLOCK_COLOR,
    RGB565(0, 76, 76),
    RGB565(116, 108, 18),
    RGB565(130, 56, 0),
    RGB565(100, 0, 0),
    RGB565(58, 20, 120),
    TFT_WHITE,
};
static constexpr int BACKGROUND_COLOR_COUNT = sizeof(kBackgroundColorPalette) / sizeof(kBackgroundColorPalette[0]);

static const AsciiClockGlyph kAsciiClockStandardGlyphs[] = {
    {'0', {"  ___", " / _ \\", "| | | |", "| |_| |", " \\___/", ""}},
    {'1', {" _", "/ |", "| |", "| |", "|_|", ""}},
    {'2', {" ____", "|___ \\", "  __) |", " / __/", "|_____|", ""}},
    {'3', {" _____", "|___ /", "  |_ \\", " ___) |", "|____/", ""}},
    {'4', {" _  _", "| || |", "| || |_", "|__   _|", "   |_|", ""}},
    {'5', {" ____", "| ___|", "|___ \\", " ___) |", "|____/", ""}},
    {'6', {"  __", " / /_", "| '_ \\", "| (_) |", " \\___/", ""}},
    {'7', {" _____", "|___  |", "   / /", "  / /", " /_/", ""}},
    {'8', {"  ___", " ( _ )", " / _ \\", "| (_) |", " \\___/", ""}},
    {'9', {"  ___", " / _ \\", "| (_) |", " \\__, |", "  /_/", ""}},
    {':', {" ", " _", "(_)", " _", "(_)", " "}},
    {' ', {" ", " ", " ", " ", " ", " "}},
};

static const AsciiClockGlyph kAsciiClockBulbheadGlyphs[] = {
    {'0', {"  ___", " / _ \\", "( (_) )", " \\___/"}},
    {'1', {" __", "/  )", " )(", "(__)"}},
    {'2', {" ___", "(__ \\", " / _/", "(____)"}},
    {'3', {" ___", "(__ )", " (_ \\", "(___/"}},
    {'4', {"  __", " /. |", "(_  _)", "  (_)"}},
    {'5', {" ___", "| __)", "|__ \\", "(___/"}},
    {'6', {"  _", " / )", "/ _ \\", "\\___/"}},
    {'7', {" ___", "(__ )", " / /", "(_/"}},
    {'8', {" ___", "( _ )", "/ _ \\", "\\___/"}},
    {'9', {" ___", "/ _ \\", "\\_  /", " (_/"}},
    {':', {"", "()", "", "()"}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockDoomGlyphs[] = {
    {'0', {" _____", "|  _  |", "| |/' |", "|  /| |", "\\ |_/ /", " \\___/", "", ""}},
    {'1', {" __", "/  |", "`| |", " | |", "_| |_", "\\___/", "", ""}},
    {'2', {" _____", "/ __  \\", "`' / /'", "  / /", "./ /___", "\\_____/", "", ""}},
    {'3', {" _____", "|____ |", "    / /", "    \\ \\", ".___/ /", "\\____/", "", ""}},
    {'4', {"   ___", "  /   |", " / /| |", "/ /_| |", "\\___  |", "    |_/", "", ""}},
    {'5', {" _____", "|  ___|", "|___ \\", "    \\ \\", "/\\__/ /", "\\____/", "", ""}},
    {'6', {"  ____", " / ___|", "/ /___", "| ___ \\", "| \\_/ |", "\\_____/", "", ""}},
    {'7', {" ______", "|___  /", "   / /", "  / /", "./ /", "\\_/", "", ""}},
    {'8', {" _____", "|  _  |", " \\ V /", " / _ \\", "| |_| |", "\\_____/", "", ""}},
    {'9', {" _____", "|  _  |", "| |_| |", "\\____ |", ".___/ /", "\\____/", "", ""}},
    {':', {"", " _", "(_)", "", " _", "(_)", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockGracefulGlyphs[] = {
    {'0', {"  __", " /  \\", "(  0 )", " \\__/"}},
    {'1', {"  __", " /  \\", "(_/ /", " (__)"}},
    {'2', {" ____", "(___ \\", " / __/", "(____)"}},
    {'3', {" ____", "( __ \\", " (__ (", "(____/"}},
    {'4', {"  ___", " / _ \\", "(__  (", "  (__/"}},
    {'5', {"  ___", " / __)", "(___ \\", "(____/"}},
    {'6', {"  ___", " / __)", "(  _ \\", " \\___/"}},
    {'7', {" ____", "(__  )", "  / /", " (_/"}},
    {'8', {" ____", "/ _  \\", ") _  (", "\\____/"}},
    {'9', {" ___", "/ _ \\", "\\__  )", "(___/"}},
    {':', {" _", "(_)", " _", "(_)"}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockOgreGlyphs[] = {
    {'0', {"  ___", " / _ \\", "| | | |", "| |_| |", " \\___/", ""}},
    {'1', {" _", "/ |", "| |", "| |", "|_|", ""}},
    {'2', {" ____", "|___ \\", "  __) |", " / __/", "|_____|", ""}},
    {'3', {" _____", "|___ /", "  |_ \\", " ___) |", "|____/", ""}},
    {'4', {" _  _", "| || |", "| || |_", "|__   _|", "   |_|", ""}},
    {'5', {" ____", "| ___|", "|___ \\", " ___) |", "|____/", ""}},
    {'6', {"  __", " / /_", "| '_ \\", "| (_) |", " \\___/", ""}},
    {'7', {" _____", "|___  |", "   / /", "  / /", " /_/", ""}},
    {'8', {"  ___", " ( _ )", " / _ \\", "| (_) |", " \\___/", ""}},
    {'9', {"  ___", " / _ \\", "| (_) |", " \\__, |", "   /_/", ""}},
    {':', {"", " _", "(_)", " _", "(_)", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockSmallGlyphs[] = {
    {'0', {"  __", " /  \\", "| () |", " \\__/", ""}},
    {'1', {" _", "/ |", "| |", "|_|", ""}},
    {'2', {" ___", "|_  )", " / /", "/___|", ""}},
    {'3', {" ____", "|__ /", " |_ \\", "|___/", ""}},
    {'4', {" _ _", "| | |", "|_  _|", "  |_|", ""}},
    {'5', {" ___", "| __|", "|__ \\", "|___/", ""}},
    {'6', {"  __", " / /", "/ _ \\", "\\___/", ""}},
    {'7', {" ____", "|__  |", "  / /", " /_/", ""}},
    {'8', {" ___", "( _ )", "/ _ \\", "\\___/", ""}},
    {'9', {" ___", "/ _ \\", "\\_, /", " /_/", ""}},
    {':', {" _", "(_)", " _", "(_)", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockSoftGlyphs[] = {
    {'0', {"", "  ,--.", " /    \\", "|  ()  |", " \\    /", "  `--'", ""}},
    {'1', {"", " ,--.", "/   |", "`|  |", " |  |", " `--'", ""}},
    {'2', {"", " ,---.", "'.-.  \\", " .-' .'", "/   '-.", "'-----'", ""}},
    {'3', {"", ",----.", "'.-.  |", "  .' <", "/'-'  |", "`----'", ""}},
    {'4', {"", "  ,---.", " /    |", "/  '  |", "'--|  |", "   `--'", ""}},
    {'5', {"", ",-----.", "|  .--'", "'--. `\\", ".--'  /", "`----'", ""}},
    {'6', {"", "  ,--.", " /  .'", "|  .-.", "\\   o |", " `---'", ""}},
    {'7', {"", ",-----.", "'--,  /", " .'  /", "/   /", "`--'", ""}},
    {'8', {"", " ,---.", "|  o  |", ".'   '.", "|  o  |", " `---'", ""}},
    {'9', {"", " ,---.", "| o   \\", "`..'  |", " .'  /", " `--'", ""}},
    {':', {"", "", ".--.", "'--'", ".--.", "'--'", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClock3DASCIIGlyphs[] = {
    {'0', {"  ****", " *///**", "/*  */*", "/* * /*", "/**  /*", "/*   /*", "/ ****", " ////"}},
    {'1', {"  **", " ***", "//**", " /**", " /**", " /**", " ****", "////"}},
    {'2', {"  ****", " */// *", "/    /*", "   ***", "  *//", " *", "/******", "//////"}},
    {'3', {"  ****", " */// *", "/    /*", "   ***", "  /// *", " *   /*", "/ ****", " ////"}},
    {'4', {"    **", "   */*", "  * /*", " ******", "/////*", "    /*", "    /*", "    /"}},
    {'5', {" ******", "/*////", "/*****", "///// *", "     /*", " *   /*", "/ ****", " ////"}},
    {'6', {"  ****", " */// *", "/*   /", "/*****", "/*/// *", "/*   /*", "/ ****", " ////"}},
    {'7', {" ******", "//////*", "     /*", "     *", "    *", "   *", "  *", " /"}},
    {'8', {"  ****", " */// *", "/*   /*", "/ ****", " */// *", "/*   /*", "/ ****", " ////"}},
    {'9', {"  ****", " */// *", "/*   /*", "/ ****", " ///*", "   *", "  *", " /"}},
    {':', {"", "", "", "", " **", "//", " **", "//"}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockChunkyGlyphs[] = {
    {'0', {" ______", "|      |", "|  --  |", "|______|", ""}},
    {'1', {" ____", "|_   |", " _|  |_", "|______|", ""}},
    {'2', {" ______", "|__    |", "|    __|", "|______|", ""}},
    {'3', {" ______", "|__    |", "|__    |", "|______|", ""}},
    {'4', {" _____", "|  |  |", "|__    |", "   |__|", ""}},
    {'5', {" ______", "|    __|", "|__    |", "|______|", ""}},
    {'6', {" ______", "|    __|", "|  __  |", "|______|", ""}},
    {'7', {" ______", "|      |", "|_     |", "  |____|", ""}},
    {'8', {" ______", "|  __  |", "|  __  |", "|______|", ""}},
    {'9', {" ______", "|  __  |", "|__    |", "|______|", ""}},
    {':', {" __", "|__|", " __", "|__|", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockCricketGlyphs[] = {
    {'0', {" _______", "|   _   |", "|.  |   |", "|.  |   |", "|:  1   |", "|::.. . |", "`-------'", ""}},
    {'1', {" _____", "| _   |", "|.|   |", "`-|.  |", "  |:  |", "  |::.|", "  `---'", ""}},
    {'2', {" _______", "|       |", "|___|   |", " /  ___/", "|:  1  \\", "|::.. . |", "`-------'", ""}},
    {'3', {" _______", "|   _   |", "|___|   |", " _(__   |", "|:  1   |", "|::.. . |", "`-------'", ""}},
    {'4', {" ___ ___", "|   Y   |", "|   |   |", "|____   |", "    |:  |", "    |::.|", "    `---'", ""}},
    {'5', {" _______", "|   _   |", "|   1___|", "|____   |", "|:  1   |", "|::.. . |", "`-------'", ""}},
    {'6', {" _______", "|   _   |", "|   1___|", "|.     \\", "|:  1   |", "|::.. . |", "`-------'", ""}},
    {'7', {" _______", "|   _   |", "|___|   |", "   /   /", "  |   |", "  |   |", "  `---'", ""}},
    {'8', {" _______", "|   _   |", "|.  |   |", "|.  _   |", "|:  1   |", "|::.. . |", "`-------'", ""}},
    {'9', {" _______", "|   _   |", "|   |   |", " \\___   |", "|:  1   |", "|::.. . |", "`-------'", ""}},
    {':', {" __", "|__|", " __", "|__|", "", "", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockFuzzyGlyphs[] = {
    {'0', {" .--.", ": ,. :", ": :: :", ": :; :", "`.__.'", "", ""}},
    {'1', {"  ,-.", ".'  :", " `: :", "  : :", "  :_;", "", ""}},
    {'2', {".---.", "`--. :", "  ,','", ".'.'_", ":____;", "", ""}},
    {'3', {".----.", "`--  ;", " .' '", " _`,`.", "`.__.'", "", ""}},
    {'4', {"  .-.", " .'.'", ".'.'_", ":_ ` :", "  :_:", "", ""}},
    {'5', {".----.", ": .--'", "`. `.", ".-`, :", "`.__.'", "", ""}},
    {'6', {"  .-.", " .'.'", ".' '.", ": .; :", "`.__.'", "", ""}},
    {'7', {".----.", "`--  ;", " ,','", " : :", " :_:", "", ""}},
    {'8', {" .--.", ": .; :", "`.  .'", ": .; :", "`.__.'", "", ""}},
    {'9', {" .--.", ": .; :", "`._, :", "   : :", "   :_:", "", ""}},
    {':', {"", " _", ":_:", " _", ":_;", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockGreekGlyphs[] = {
    {'0', {"", "  ___", " / _ \\", "| | | |", "| | | |", "| |_| |", " \\___/", "", ""}},
    {'1', {"", " _", "/ |", "- |", "| |", "| |", "|_|", "", ""}},
    {'2', {"", " ____", "(___ \\", "  __) )", " / __/", "| |___", "|_____)", "", ""}},
    {'3', {"", " _____", "(__  /", "  / /", " (__ \\", " ___) )", "(____/", "", ""}},
    {'4', {"", "    _", "  /  |", " / o |_", "/__   _)", "   | |", "   |_|", "", ""}},
    {'5', {"", " ____", "|  __)", "| |__", "|___ \\", " ___) )", "(____/", "", ""}},
    {'6', {"", "   __", "  / /", " / /_", "| '_ \\", "| (_) )", " \\___/", "", ""}},
    {'7', {"", " _____", "(___  )", "  _/ /", " (  _)", " / /", "/_/", "", ""}},
    {'8', {"", "  ___", " /   \\", " \\ O /", " / _ \\", "( (_) )", " \\___/", "", ""}},
    {'9', {"", "  ___", " / _ \\", "( (_) |", " \\__, |", "   / /", "  /_/", "", ""}},
    {':', {"", "", "", " _", "(_)", "", "", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockLarry3DGlyphs[] = {
    {'0', {"   __", " /'__`\\", "/\\ \\/\\ \\", "\\ \\ \\ \\ \\", " \\ \\ \\_\\ \\", "  \\ \\____/", "   \\/___/", "", ""}},
    {'1', {"   _", " /' \\", "/\\_, \\", "\\/_/\\ \\", "   \\ \\ \\", "    \\ \\_\\", "     \\/_/", "", ""}},
    {'2', {"   ___", " /'___`\\", "/\\_\\ /\\ \\", "\\/_/// /__", "   // /_\\ \\", "  /\\______/", "  \\/_____/", "", ""}},
    {'3', {"   __", " /'__`\\", "/\\_\\L\\ \\", "\\/_/_\\_<_", "  /\\ \\L\\ \\", "  \\ \\____/", "   \\/___/", "", ""}},
    {'4', {" __ __", "/\\ \\\\ \\", "\\ \\ \\\\ \\", " \\ \\ \\\\ \\_", "  \\ \\__ ,__\\", "   \\/_/\\_\\_/", "      \\/_/", "", ""}},
    {'5', {" ______", "/\\  ___\\", "\\ \\ \\__/", " \\ \\___``\\", "  \\/\\ \\L\\ \\", "   \\ \\____/", "    \\/___/", "", ""}},
    {'6', {"  ____", " /'___\\", "/\\ \\__/", "\\ \\  _``\\", " \\ \\ \\L\\ \\", "  \\ \\____/", "   \\/___/", "", ""}},
    {'7', {" ________", "/\\_____  \\", "\\/___//'/'", "    /' /'", "  /' /'", " /\\_/", " \\//", "", ""}},
    {'8', {"   __", " /'_ `\\", "/\\ \\L\\ \\", "\\/_> _ <_", "  /\\ \\L\\ \\", "  \\ \\____/", "   \\/___/", "", ""}},
    {'9', {"   __", " /'_ `\\", "/\\ \\L\\ \\", "\\ \\___, \\", " \\/__,/\\ \\", "      \\ \\_\\", "       \\/_/", "", ""}},
    {':', {"", "", " __", "/\\_\\", "\\/_/_", "  /\\_\\", "  \\/_/", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockLCDGlyphs[] = {
    {'0', {" ___", "|  /|", "| + |", "|/  |", " ---", ""}},
    {'1', {" _", "  |", "  +", "  |", " ---", ""}},
    {'2', {" ___", "    |", " -+-", "|", " ---", ""}},
    {'3', {" ___", "    |", " -+-", "    |", " ---", ""}},
    {'4', {"", "| |", " -+-", "  |", "", ""}},
    {'5', {" ___", "|", " -+-", "    |", " ---", ""}},
    {'6', {" ___", "|", "|-+-", "|   |", " ---", ""}},
    {'7', {" ___", "   /", "  +", " /", "", ""}},
    {'8', {" ___", "|   |", " -+-", "|   |", " ---", ""}},
    {'9', {" ___", "|   |", " -+-|", "    |", " ---", ""}},
    {':', {"", "  |", "", "  |", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockLeanGlyphs[] = {
    {'0', {"", "     _/", "  _/  _/", " _/  _/", "_/  _/", " _/", "", ""}},
    {'1', {"", "    _/", " _/_/", "  _/", " _/", "_/", "", ""}},
    {'2', {"", "      _/_/", "   _/    _/", "      _/", "   _/", "_/_/_/_/", "", ""}},
    {'3', {"", "    _/_/_/", "         _/", "    _/_/", "       _/", "_/_/_/", "", ""}},
    {'4', {"", "  _/  _/", " _/  _/", "_/_/_/_/", "   _/", "  _/", "", ""}},
    {'5', {"", "    _/_/_/_/", "   _/", "  _/_/_/", "       _/", "_/_/_/", "", ""}},
    {'6', {"", "     _/_/_/", "  _/", " _/_/_/", "_/    _/", " _/_/", "", ""}},
    {'7', {"", "  _/_/_/_/_/", "         _/", "      _/", "   _/", "_/", "", ""}},
    {'8', {"", "     _/_/", "  _/    _/", "   _/_/", "_/    _/", " _/_/", "", ""}},
    {'9', {"", "      _/_/", "   _/    _/", "    _/_/_/", "       _/", "_/_/_/", "", ""}},
    {':', {"", "", "   _/", "", "", "_/", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockNTGreekGlyphs[] = {
    {'0', {"", "  ___", " / _ \\", "| | | |", "| | | |", "| |_| |", " \\___/", "", ""}},
    {'1', {"", " _", "/ |", "- |", "| |", "| |", "|_|", "", ""}},
    {'2', {"", " ____", "(___ \\", "  __) )", " / __/", "| |___", "|_____)", "", ""}},
    {'3', {"", " _____", "(__  /", "  / /", " (__ \\", " ___) )", "(____/", "", ""}},
    {'4', {"", "    _", "  /  |", " / o |_", "/__   _)", "   | |", "   |_|", "", ""}},
    {'5', {"", " ____", "|  __)", "| |__", "|___ \\", " ___) )", "(____/", "", ""}},
    {'6', {"", "   __", "  / /", " / /_", "| '_ \\", "| (_) )", " \\___/", "", ""}},
    {'7', {"", " _____", "(___  )", "  _/ /", " (  _)", " / /", "/_/", "", ""}},
    {'8', {"", "  ___", " /   \\", " \\ O /", " / _ \\", "( (_) )", " \\___/", "", ""}},
    {'9', {"", "  ___", " / _ \\", "( (_) |", " \\__, |", "   / /", "  /_/", "", ""}},
    {':', {"", "", "", " _", "(_)", "", "", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockPuffyGlyphs[] = {
    {'0', {"  __", "/' _`\\", "| ( ) |", "| | | |", "| (_) |", "`\\___/'", "", ""}},
    {'1', {"   _", " /' )", "(_, |", "  | |", "  | |", "  (_)", "", ""}},
    {'2', {"   __", " /'__`\\", "(_)  ) )", "   /' /", " /' /( )", "(_____/'", "", ""}},
    {'3', {"   ___", " /'_  )", "(_)_) |", " _(_ <", "( )_) |", "`\\____)", "", ""}},
    {'4', {" _  _", "( )( )", "| || |", "| || |_", "(__ ,__)", "   (_)", "", ""}},
    {'5', {" _____", "(  ___)", "| (__", "|___ `\\", "( )_) |", "`\\___/'", "", ""}},
    {'6', {" _____", "(  ___)", "| (__", "|  _ `\\", "| (_) |", "`\\___/'", "", ""}},
    {'7', {" _______", "(_____  )", "     /'/'", "   /'/'", " /'/'", "(_/", "", ""}},
    {'8', {"   _", " /'_`\\", "( (_) )", " > _ <'", "( (_) )", "`\\___/'", "", ""}},
    {'9', {"   __", " /'_ `\\", "( (_) |", " \\__, |", "    | |", "    (_)", "", ""}},
    {':', {"", "", " _", "(_)", " _", "(_)", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockRammsteinGlyphs[] = {
    {'0', {"", " _____", "/     |", "|  /  |", "|_____/", "", ""}},
    {'1', {"", " _____", "|_    |", " |    |", " |____|", "", ""}},
    {'2', {"", " ______", "|____  |", "|    --|", "|______|", "", ""}},
    {'3', {"", " ______", "|___   |", "|___   |", "|______|", "", ""}},
    {'4', {"", " __   _", "|  | | |", "|  |_| |", "'----__|", "", ""}},
    {'5', {"", " ______", "|  ____|", "|___   \\", "|______/", "", ""}},
    {'6', {"", "  ____", " /   /_", "|   _  |", "|______|", "", ""}},
    {'7', {"", " ______", "|___   |", "  /   /", " |___|", "", ""}},
    {'8', {"", " _____", "<  -  >", "/  _  \\", "\\_____/", "", ""}},
    {'9', {"", " ______", "|   _  |", "|____  |", "    |__|", "", ""}},
    {':', {"", " _", "|_|", " _", "|_|", "", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockStopGlyphs[] = {
    {'0', {"  ______", " / __   |", "| | //| |", "| |// | |", "|  /__| |", " \\_____/", ""}},
    {'1', {"  __", " /  |", "/_/ |", "  | |", "  | |", "  |_|", ""}},
    {'2', {" ______", "(_____ \\", "  ____) )", " /_____/", " _______", "(_______)", ""}},
    {'3', {" ________", "(_______/", "   ____", "  (___ \\", " _____) )", "(______/", ""}},
    {'4', {"   __", "  / /", " / /____", "|___   _)", "    | |", "    |_|", ""}},
    {'5', {" _______", "(_______)", " ______", "(_____ \\", " _____) )", "(______/", ""}},
    {'6', {"    __", "   / /", "  / /_", " / __ \\", "( (__) )", " \\____/", ""}},
    {'7', {" _______", "(_______)", "      _", "     / )", "    / /", "   (_/", ""}},
    {'8', {"  _____", " / ___ \\", "( (   ) )", " > > < <", "( (___) )", " \\_____/", ""}},
    {'9', {"  ____", " / __ \\", "( (__) )", " \\__  /", "   / /", "  /_/", ""}},
    {':', {"", "", " _", "(_)", " _", "(_)", ""}},
    {' ', {" "}},
};

static const AsciiClockGlyph kAsciiClockSwanGlyphs[] = {
    {'0', {"", "", " .-.", ":   :", "|   |", ":   ;", " `-'", "", ""}},
    {'1', {"", "", "  .", ".'|", "  |", "  |", "'---'", "", ""}},
    {'2', {"", "", " .-.", "(   )", "  .'", " /", "'---'", "", ""}},
    {'3', {"", "", ".--.", "    )", " --:", "    )", "`--'", "", ""}},
    {'4', {"", "", ".  .", "|  |", "'--|-", "   |", "   '", "", ""}},
    {'5', {"", "", ".---.", "|", "'--.", ".   )", " `-'", "", ""}},
    {'6', {"", "", "   ,", "  /", " /-.", "(   )", " `-'", "", ""}},
    {'7', {"", "", ".---.", "    /", "   /", "  /", " '", "", ""}},
    {'8', {"", "", " .-.", "(   )", " >-<", "(   )", " `-'", "", ""}},
    {'9', {"", "", " .-.", "(   )", " `-/", "  /", " '", "", ""}},
    {':', {"", "", "", "", "o", "", "o", "", ""}},
    {' ', {" "}},
};

static const AsciiClockFont kAsciiClockFonts[] = {
    {"Standard", 6, 1, kAsciiClockStandardGlyphs, (uint8_t)(sizeof(kAsciiClockStandardGlyphs) / sizeof(kAsciiClockStandardGlyphs[0]))},
    {"Bulbhead", 4, 1, kAsciiClockBulbheadGlyphs, (uint8_t)(sizeof(kAsciiClockBulbheadGlyphs) / sizeof(kAsciiClockBulbheadGlyphs[0]))},
    {"Doom", 8, 1, kAsciiClockDoomGlyphs, (uint8_t)(sizeof(kAsciiClockDoomGlyphs) / sizeof(kAsciiClockDoomGlyphs[0]))},
    {"Graceful", 4, 1, kAsciiClockGracefulGlyphs, (uint8_t)(sizeof(kAsciiClockGracefulGlyphs) / sizeof(kAsciiClockGracefulGlyphs[0]))},
    {"Ogre", 6, 1, kAsciiClockOgreGlyphs, (uint8_t)(sizeof(kAsciiClockOgreGlyphs) / sizeof(kAsciiClockOgreGlyphs[0]))},
    {"Small", 5, 1, kAsciiClockSmallGlyphs, (uint8_t)(sizeof(kAsciiClockSmallGlyphs) / sizeof(kAsciiClockSmallGlyphs[0]))},
    {"Soft", 7, 1, kAsciiClockSoftGlyphs, (uint8_t)(sizeof(kAsciiClockSoftGlyphs) / sizeof(kAsciiClockSoftGlyphs[0]))},
    {"3D-ASCII", 8, 1, kAsciiClock3DASCIIGlyphs, (uint8_t)(sizeof(kAsciiClock3DASCIIGlyphs) / sizeof(kAsciiClock3DASCIIGlyphs[0]))},
    {"Chunky", 5, 1, kAsciiClockChunkyGlyphs, (uint8_t)(sizeof(kAsciiClockChunkyGlyphs) / sizeof(kAsciiClockChunkyGlyphs[0]))},
    {"Cricket", 8, 1, kAsciiClockCricketGlyphs, (uint8_t)(sizeof(kAsciiClockCricketGlyphs) / sizeof(kAsciiClockCricketGlyphs[0]))},
    {"Fuzzy", 7, 1, kAsciiClockFuzzyGlyphs, (uint8_t)(sizeof(kAsciiClockFuzzyGlyphs) / sizeof(kAsciiClockFuzzyGlyphs[0]))},
    {"Greek", 9, 1, kAsciiClockGreekGlyphs, (uint8_t)(sizeof(kAsciiClockGreekGlyphs) / sizeof(kAsciiClockGreekGlyphs[0]))},
    {"Larry 3D", 9, 0, kAsciiClockLarry3DGlyphs, (uint8_t)(sizeof(kAsciiClockLarry3DGlyphs) / sizeof(kAsciiClockLarry3DGlyphs[0]))},
    {"LCD", 6, 1, kAsciiClockLCDGlyphs, (uint8_t)(sizeof(kAsciiClockLCDGlyphs) / sizeof(kAsciiClockLCDGlyphs[0]))},
    {"Lean", 8, 0, kAsciiClockLeanGlyphs, (uint8_t)(sizeof(kAsciiClockLeanGlyphs) / sizeof(kAsciiClockLeanGlyphs[0]))},
    {"NT Greek", 9, 1, kAsciiClockNTGreekGlyphs, (uint8_t)(sizeof(kAsciiClockNTGreekGlyphs) / sizeof(kAsciiClockNTGreekGlyphs[0]))},
    {"Puffy", 8, 1, kAsciiClockPuffyGlyphs, (uint8_t)(sizeof(kAsciiClockPuffyGlyphs) / sizeof(kAsciiClockPuffyGlyphs[0]))},
    {"Rammstein", 7, 1, kAsciiClockRammsteinGlyphs, (uint8_t)(sizeof(kAsciiClockRammsteinGlyphs) / sizeof(kAsciiClockRammsteinGlyphs[0]))},
    {"Stop", 7, 1, kAsciiClockStopGlyphs, (uint8_t)(sizeof(kAsciiClockStopGlyphs) / sizeof(kAsciiClockStopGlyphs[0]))},
    {"Swan", 9, 1, kAsciiClockSwanGlyphs, (uint8_t)(sizeof(kAsciiClockSwanGlyphs) / sizeof(kAsciiClockSwanGlyphs[0]))},
};
static constexpr int ASCII_CLOCK_FONT_COUNT = sizeof(kAsciiClockFonts) / sizeof(kAsciiClockFonts[0]);
static constexpr int DEFAULT_ASCII_CLOCK_FONT_INDEX = 0;
static const size_t kFishGlyphBuf = 28;

// Printable ASCII only (Font 2). Use ' instead of °, * instead of bullets, etc.
FishSpecies fishSpecies[] = {
    {/* Small Green */ "><>", neon::kAcidGreen},
    {/* Blue Dart */ ">)))'>", neon::kElecBlue},
    {/* Pink Bubble */ "oO0", neon::kHotPink},
    {/* Golden Emperor */ "><((( '>", neon::kAmber},
    {/* Purple Jellyfish */ "~~{o}", neon::kUViolet},
    {/* Red Snapper */ "><(((o>", neon::kNeonRed},
    {/* Orange Wrasse */ "><((((>`", neon::kPlasma},
    {/* Teal Glider */ "><((( '>", RGB565(0, 225, 200)},
    {/* Royal Indigo */ "}>{{{{* >", RGB565(110, 60, 255)},
    {/* Lilac Starfish */ "><((( *>", neon::kLilac},
    {/* Pink Tetra */ ">(')>", RGB565(255, 150, 210)},
    {/* Yellow Minnow */ ">'>", RGB565(240, 255, 60)},
};
static constexpr int GLYPH_COUNT = sizeof(fishSpecies) / sizeof(fishSpecies[0]);

static char fishMirroredLeft[GLYPH_COUNT][kFishGlyphBuf];
static uint8_t fishGlyphLenRight[GLYPH_COUNT];
static uint8_t fishGlyphLenLeft[GLYPH_COUNT];
static int16_t fishGlyphWidthRight[GLYPH_COUNT];
static int16_t fishGlyphWidthLeft[GLYPH_COUNT];
static int16_t fishGlyphOffsetRight[GLYPH_COUNT][kFishGlyphBuf];
static int16_t fishGlyphOffsetLeft[GLYPH_COUNT][kFishGlyphBuf];

static char mirrorAsciiBracket(char c) {
  switch (c) {
    case '>':
      return '<';
    case '<':
      return '>';
    case '(':
      return ')';
    case ')':
      return '(';
    case '{':
      return '}';
    case '}':
      return '{';
    case '[':
      return ']';
    case ']':
      return '[';
    default:
      return c;
  }
}

static bool buildMirroredGlyph(const char* right, char* leftOut, size_t outCap) {
  size_t n = strlen(right);
  if (n == 0 || n + 1 > outCap) return false;
  for (size_t i = 0; i < n; ++i) {
    unsigned char u = static_cast<unsigned char>(right[i]);
    if (u < 32 || u > 126) return false;
    leftOut[i] = mirrorAsciiBracket(right[n - 1 - i]);
  }
  leftOut[n] = '\0';
  return true;
}

static void initFishMirrors() {
  for (int i = 0; i < GLYPH_COUNT; ++i) {
    if (!buildMirroredGlyph(fishSpecies[i].right, fishMirroredLeft[i], kFishGlyphBuf)) {
      strncpy(fishMirroredLeft[i], fishSpecies[i].right, kFishGlyphBuf - 1);
      fishMirroredLeft[i][kFishGlyphBuf - 1] = '\0';
    }
  }
}

inline const char* fishGlyphDrawing(const Fish& f) {
  return (f.vx >= 0.0f) ? fishSpecies[f.type].right : fishMirroredLeft[f.type];
}

// Occasional non-canonical hue for variety (~1 in 5 fish)
static const uint16_t kAltFishColors[] = {
    neon::kCyan, neon::kMagenta, neon::kCoreWhite, RGB565(90, 200, 255),
    neon::kAmber, neon::kPlasma, neon::kAcidGreen, RGB565(70, 90, 120)};
static const int kAltFishColorCount = sizeof(kAltFishColors) / sizeof(kAltFishColors[0]);

// ------------------------------ Globals --------------------------------------
// ---- Reef (corals + anemones), randomized at boot ----
struct ReefSeg { int16_t x0, y0, x1, y1; uint16_t col; uint8_t tip; };
static const int MAX_REEF_SEGS = 700;
static ReefSeg gReefSegs[MAX_REEF_SEGS];
static int gReefSegCount = 0;

struct CoralGroup { float baseX, baseY; int segStart, segCount; uint8_t type; uint8_t depthTier; };
static const int MAX_CORALS = 9;
static CoralGroup gCorals[MAX_CORALS];
static int gCoralCount = 0;

struct Kelp { float x, baseY, h; float phase; uint16_t col; uint16_t tipCol; uint8_t blades; uint8_t depthTier; };
static const int MAX_KELPS = 3;
static Kelp gKelps[MAX_KELPS];
static int gKelpCount = 0;

// ---- depth planes: far dim reef silhouettes + near dark kelp blades ----
struct ForeReef { float x, baseY, h, w, phase; uint8_t type; uint16_t col; };
static const int MAX_FORE_REEFS = 7;
static ForeReef gForeReefs[MAX_FORE_REEFS];
static int gForeReefCount = 0;

struct BackKelp { float x, h, phase; uint8_t straps; };
static const int MAX_BACK_KELPS = 4;
static BackKelp gBackKelps[MAX_BACK_KELPS];
static int gBackKelpCount = 0;

struct BackPlant { float x, baseY, h, w, phase; uint8_t type; uint16_t col; };
static const int MAX_BACK_PLANTS = 8;
static BackPlant gBackPlants[MAX_BACK_PLANTS];
static int gBackPlantCount = 0;

struct Anemone { float x, y, r; int tentacles; uint16_t col; uint16_t tipCol; float phase; uint8_t inner; uint8_t depthTier; };
static const int MAX_ANEMONES = 6;
static Anemone gAnemones[MAX_ANEMONES];
static int gAnemoneCount = 0;

static uint32_t gReefRnd = 1234567u;
static float reefRand01() {
  gReefRnd = gReefRnd * 1664525u + 1013904223u;
  return ((gReefRnd >> 8) & 0xFFFFFF) / 16777216.0f;
}

static const uint16_t kReefCols[8] = {
    neon::kUViolet, neon::kHotPink, neon::kPlasma, neon::kCyan,
    neon::kAcidGreen, neon::kLilac, neon::kAmber, neon::kNeonRed};
static uint16_t gReefCol = 0;

// Plants also span three depth planes: far = dim + haze, mid = softer, near = full.
static uint8_t reefDepthTier() {
  const float r = reefRand01();
  return (r < 0.30f) ? 0 : (r < 0.72f) ? 1 : 2;
}
static const float kReefTierBright[3] = {0.42f, 0.74f, 1.0f};
static uint16_t reefTierTint(uint16_t col, uint8_t tier) {
  uint16_t s = scaleRgb565(col, kReefTierBright[tier]);
  if (tier == 0) s = blendRgb565(s, RGB565(46, 56, 66), 55, 100);
  return s;
}

// ---- Sea floor terrain, rocks, gravel (randomized at boot) ----
static uint8_t gTerrainTop[SCREEN_W];
static uint8_t gFarTerrainTop[SCREEN_W];   // dim ridge behind everything
static uint8_t gForeTerrainTop[SCREEN_W];  // dark sand bank in front of everything

struct Rock { float x, y, w, h; uint8_t n; uint16_t col; int16_t vx[9], vy[9]; };
static const int MAX_ROCKS = 12;
static Rock gRocks[MAX_ROCKS];
static int gRockCount = 0;

struct SandSpeck { int16_t x, y; uint16_t col; };
static const int MAX_SPECKS = 28;
static SandSpeck gSpecks[MAX_SPECKS];
static int gSpeckCount = 0;

static inline float terrainTopAt(float x) {
  int xi = clampVal((int)x, 0, SCREEN_W - 1);
  return (float)gTerrainTop[xi];
}

void genTerrain() {
  const float base = 12.0f + reefRand01() * 9.0f;
  const float h1 = 6.0f + reefRand01() * 14.0f, h2 = 4.0f + reefRand01() * 8.0f;
  const float p1 = reefRand01() * 6.28f, p2 = reefRand01() * 6.28f, p3 = reefRand01() * 6.28f;
  const float k1 = 0.008f + reefRand01() * 0.012f;
  const float k2 = 0.022f + reefRand01() * 0.028f;
  const float k3 = 0.075f;
  for (int x = 0; x < SCREEN_W; x++) {
    float hf = base + h1 * sinf(k1 * x + p1) + h2 * sinf(k2 * x + p2) + 1.8f * sinf(k3 * x + p3);
    float top = (float)SCREEN_H - clampVal(hf, 6.0f, 40.0f);
    gTerrainTop[x] = (uint8_t)top;
  }
  // smooth once
  for (int x = 1; x < SCREEN_W - 1; x++)
    gTerrainTop[x] = (uint8_t)((gTerrainTop[x - 1] + gTerrainTop[x] * 2 + gTerrainTop[x + 1]) / 4);

  gRockCount = 0;
  const uint16_t rockCols[4] = {RGB565(60, 80, 110), RGB565(90, 60, 120), RGB565(40, 100, 110), RGB565(110, 70, 90)};
  float lastX = -100.0f;
  for (int attempt = 0; attempt < 24 && gRockCount < 7; attempt++) {
    float rx = 14.0f + reefRand01() * (SCREEN_W - 28.0f);
    if (fabsf(rx - lastX) < 44.0f) continue;
    lastX = rx;
    Rock& r = gRocks[gRockCount++];
    r.w = 7.0f + reefRand01() * 9.0f;
    r.h = r.w * (0.45f + reefRand01() * 0.35f);
    r.y = terrainTopAt(rx) + r.h * 0.45f;  // sunk into the sand
    r.x = rx;
    r.col = rockCols[(int)(reefRand01() * 3.99f)];
    r.n = 6 + (int)(reefRand01() * 2.0f);
    for (int k = 0; k < r.n; k++) {
      float a = 3.14159f + (float)k / (float)(r.n - 1) * 3.14159f;  // upper half ring
      float rr = 1.0f + (reefRand01() - 0.5f) * 0.35f;
      r.vx[k] = (int16_t)(rx + cosf(a) * r.w * rr);
      r.vy[k] = (int16_t)(r.y + sinf(a) * r.h * rr);
    }
  }

  gSpeckCount = 0;
  for (int k = 0; k < MAX_SPECKS; k++) {
    float sx = reefRand01() * (SCREEN_W - 4.0f) + 2.0f;
    gSpecks[gSpeckCount].x = (int16_t)sx;
    gSpecks[gSpeckCount].y = (int16_t)(terrainTopAt(sx) + 1.0f + reefRand01() * 3.0f);
    gSpecks[gSpeckCount].col = reefRand01() < 0.25f ? RGB565(70, 120, 130) : RGB565(40, 70, 80);
    gSpeckCount++;
  }

  // ---- far ridge: gentler, higher skyline behind the reef ----
  {
    const float base = 36.0f + reefRand01() * 12.0f;
    const float h1 = 6.0f + reefRand01() * 12.0f, h2 = 3.0f + reefRand01() * 5.0f;
    const float p1 = reefRand01() * 6.28f, p2 = reefRand01() * 6.28f;
    const float k1 = 0.006f + reefRand01() * 0.006f;
    const float k2 = 0.018f + reefRand01() * 0.014f;
    for (int x = 0; x < SCREEN_W; x++) {
      float hf = base + h1 * sinf(k1 * x + p1) + h2 * sinf(k2 * x + p2);
      gFarTerrainTop[x] = (uint8_t)((float)SCREEN_H - clampVal(hf, 18.0f, 64.0f));
    }
  }

  // ---- near bank: low dark sand ridge along the bottom edge ----
  {
    const float base = 12.0f + reefRand01() * 8.0f;
    const float h1 = 4.0f + reefRand01() * 8.0f, h2 = 2.0f + reefRand01() * 3.5f;
    const float p1 = reefRand01() * 6.28f, p2 = reefRand01() * 6.28f;
    const float k1 = 0.014f + reefRand01() * 0.010f;
    const float k2 = 0.045f + reefRand01() * 0.030f;
    for (int x = 0; x < SCREEN_W; x++) {
      float hf = base + h1 * sinf(k1 * x + p1) + h2 * sinf(k2 * x + p2);
      gForeTerrainTop[x] = (uint8_t)((float)SCREEN_H - clampVal(hf, 4.0f, 26.0f));
    }
  }
}


static void reefSeg(float x0, float y0, float x1, float y1, uint8_t tip) {
  if (gReefSegCount >= MAX_REEF_SEGS) return;
  gReefSegs[gReefSegCount].x0 = (int16_t)x0;
  gReefSegs[gReefSegCount].y0 = (int16_t)y0;
  gReefSegs[gReefSegCount].x1 = (int16_t)x1;
  gReefSegs[gReefSegCount].y1 = (int16_t)y1;
  gReefSegs[gReefSegCount].col = gReefCol;
  gReefSegs[gReefSegCount].tip = tip;
  gReefSegCount++;
}

static void coralBranch(float x, float y, float ang, float len, int depth) {
  if (depth <= 0) return;
  float x2 = x + cosf(ang) * len;
  float y2 = y + sinf(ang) * len;
  reefSeg(x, y, x2, y2, depth == 1 ? 1 : 0);
  int branches = (depth >= 3) ? (reefRand01() < 0.4f ? 3 : 2) : (reefRand01() < 0.55f ? 2 : 1);
  for (int k = 0; k < branches; k++) {
    float da = (reefRand01() - 0.5f) * 1.6f;
    coralBranch(x2, y2, ang + da, len * (0.58f + reefRand01() * 0.24f), depth - 1);
  }
}

// Sea fan: stem + radiating spokes joined by a rim
static void coralFan(float bx, float by, float h) {
  float sx = bx, sy = by - h * 0.30f;
  reefSeg(bx, by, sx, sy, 0);
  int spokes = 5 + (int)(reefRand01() * 3.0f);
  float fx[9], fy[9];
  for (int k = 0; k < spokes; k++) {
    float f = spokes > 1 ? (float)k / (float)(spokes - 1) : 0.5f;
    float ang = -1.5708f + (f - 0.5f) * 2.3f;
    float len = h * (0.55f + reefRand01() * 0.5f) * (1.0f - 0.35f * fabsf(f - 0.5f) * 2.0f);
    fx[k] = sx + cosf(ang) * len;
    fy[k] = sy + sinf(ang) * len;
    reefSeg(sx, sy, fx[k], fy[k], 1);
  }
  for (int k = 1; k < spokes; k++) reefSeg(fx[k - 1], fy[k - 1], fx[k], fy[k], 0);
}

// Tube/pipe coral: bundled vertical pipes with rimmed caps
static void coralTubes(float bx, float by) {
  int n = 3 + (int)(reefRand01() * 3.0f);
  for (int k = 0; k < n; k++) {
    float ox = (k - (n - 1) * 0.5f) * 6.0f + (reefRand01() - 0.5f) * 2.0f;
    float h = 10.0f + reefRand01() * 26.0f;
    float x0 = bx + ox;
    reefSeg(x0 - 2.0f, by, x0 - 2.0f, by - h, 0);
    reefSeg(x0 + 2.0f, by, x0 + 2.0f, by - h, 0);
    reefSeg(x0 - 2.0f, by - h, x0 - 1.0f, by - h - 1.5f, 1);
    reefSeg(x0 - 1.0f, by - h - 1.5f, x0 + 1.0f, by - h - 1.5f, 1);
    reefSeg(x0 + 1.0f, by - h - 1.5f, x0 + 2.0f, by - h, 1);
    reefSeg(x0 - 1.5f, by - h * 0.55f, x0 + 1.5f, by - h * 0.60f, 0);
  }
}

void initReef() {
  gReefRnd = (uint32_t)(random(1, 0x7FFFFFFF)) ^ (micros() * 2654435761u);
  genTerrain();
  gReefSegCount = 0;

  // Corals: 4-6, spaced along the terrain skyline, no flat tiling
  gCoralCount = 0;
  int want = 4 + (int)(reefRand01() * 2.9f);
  float slots[6];
  for (int i = 0; i < want; i++) {  // jittered slot centers = built-in spacing
    slots[i] = (i + 0.5f) * (SCREEN_W / (float)want) + (reefRand01() - 0.5f) * (SCREEN_W / (float)want) * 0.42f;
    slots[i] = clampVal(slots[i], 18.0f, (float)SCREEN_W - 18.0f);
  }
  for (int i = 0; i < want && gCoralCount < MAX_CORALS; i++) {
    float bx = slots[i];
    float by = terrainTopAt(bx) + 1.0f;
    gCorals[gCoralCount].baseX = bx;
    gCorals[gCoralCount].baseY = by;
    gCorals[gCoralCount].segStart = gReefSegCount;
    gCorals[gCoralCount].type = (uint8_t)(reefRand01() * 4.0f);
    gCorals[gCoralCount].depthTier = reefDepthTier();
    gReefCol = reefTierTint(kReefCols[(int)(reefRand01() * 7.99f)], gCorals[gCoralCount].depthTier);
    // taller on higher ground for a natural skyline
    float ground = ((float)SCREEN_H - by) / 14.0f;
    float h = (20.0f + reefRand01() * 26.0f) * clampVal(0.7f + ground * 0.35f, 0.7f, 1.35f);
    switch (gCorals[gCoralCount].type) {
      case 0: coralBranch(bx, by, -1.5708f + (reefRand01() - 0.5f) * 0.6f, 10.0f + reefRand01() * 7.0f, 4); break;
      case 1: coralFan(bx, by, h); break;
      case 2: coralTubes(bx, by); break;
      default: {
        float ty2 = by - (12.0f + reefRand01() * 12.0f);
        reefSeg(bx, by, bx + (reefRand01() - 0.5f) * 4.0f, ty2, 0);
        coralBranch(bx + (reefRand01() - 0.5f) * 4.0f, ty2, -1.5708f + (reefRand01() - 0.5f) * 0.7f,
                    9.0f + reefRand01() * 6.0f, 3);
      } break;
    }
    gCorals[gCoralCount].segCount = gReefSegCount - gCorals[gCoralCount].segStart;
    gCoralCount++;
  }

  // Anemones: 2-3, also slotted + terrain-anchored
  gAnemoneCount = 0;
  int awant = 2 + (int)(reefRand01() * 1.9f);
  const uint16_t acol[4] = {neon::kUViolet, neon::kHotPink, neon::kAcidGreen, neon::kElecBlue};
  const uint16_t tcol[4] = {neon::kCyan, neon::kAmber, neon::kCoreWhite, neon::kCyan};
  for (int i = 0; i < awant && gAnemoneCount < MAX_ANEMONES; i++) {
    float ax = (i + 0.5f) * (SCREEN_W / (float)awant) + (reefRand01() - 0.5f) * (SCREEN_W / (float)awant) * 0.4f;
    ax = clampVal(ax, 14.0f, (float)SCREEN_W - 14.0f);
    // avoid sitting inside a coral slot
    bool clash = false;
    for (int c = 0; c < gCoralCount; c++)
      if (fabsf(ax - gCorals[c].baseX) < 26.0f) clash = true;
    if (clash) ax = clampVal(ax + 30.0f, 14.0f, (float)SCREEN_W - 14.0f);
    gAnemones[gAnemoneCount].x = ax;
    gAnemones[gAnemoneCount].y = terrainTopAt(ax) - 1.0f;
    gAnemones[gAnemoneCount].r = 9.0f + reefRand01() * 7.0f;
    gAnemones[gAnemoneCount].tentacles = 15 + (int)(reefRand01() * 8.0f);
    const uint8_t atier = reefDepthTier();
    gAnemones[gAnemoneCount].depthTier = atier;
    gAnemones[gAnemoneCount].col = reefTierTint(acol[(int)(reefRand01() * 3.99f)], atier);
    gAnemones[gAnemoneCount].tipCol = reefTierTint(tcol[(int)(reefRand01() * 3.99f)], atier);
    gAnemones[gAnemoneCount].phase = reefRand01() * 6.28f;
    gAnemones[gAnemoneCount].inner = reefRand01() < 0.6f ? 1 : 0;
    gAnemoneCount++;
  }

  // Kelp: a few tall strands reaching almost to the surface
  gKelpCount = 0;
  int kwant = 1 + (reefRand01() < 0.65f ? 1 : 0) + (reefRand01() < 0.35f ? 1 : 0);
  const uint16_t kcol[2] = {neon::kSeafoam, RGB565(40, 200, 140)};
  for (int i = 0; i < kwant && gKelpCount < MAX_KELPS; i++) {
    float kx;
    bool ok = false;
    for (int tryn = 0; tryn < 12 && !ok; tryn++) {
      kx = 16.0f + reefRand01() * (SCREEN_W - 32.0f);
      ok = true;
      for (int c = 0; c < gCoralCount; c++)
        if (fabsf(kx - gCorals[c].baseX) < 22.0f) ok = false;
      for (int a = 0; a < gAnemoneCount; a++)
        if (fabsf(kx - gAnemones[a].x) < 20.0f) ok = false;
      for (int k2 = 0; k2 < gKelpCount; k2++)
        if (fabsf(kx - gKelps[k2].x) < 34.0f) ok = false;
    }
    if (!ok) continue;
    Kelp& k = gKelps[gKelpCount++];
    k.x = kx;
    k.baseY = terrainTopAt(kx) + 1.0f;
    k.h = 90.0f + reefRand01() * 120.0f;  // 90-210px, plants differ a lot
    k.phase = reefRand01() * 6.28f;
    k.depthTier = reefDepthTier();
    k.col = reefTierTint(kcol[(int)(reefRand01() * 1.99f)], k.depthTier);
    k.tipCol = blendRgb565(k.col, neon::kAcidGreen, 55, 100);
    k.blades = 4 + (int)(reefRand01() * 3.0f);
  }

  // ---- foreground: dark reef silhouettes rooted at the bottom edge ----
  gForeReefCount = 0;
  int fwant = 4 + (int)(reefRand01() * 2.99f);
  for (int i = 0; i < fwant && gForeReefCount < MAX_FORE_REEFS; i++) {
    float slot = (float)SCREEN_W / (float)fwant;
    float fx = (i + 0.5f) * slot + (reefRand01() - 0.5f) * slot * 0.6f;
    fx = clampVal(fx, 12.0f, (float)SCREEN_W - 12.0f);
    ForeReef& f = gForeReefs[gForeReefCount++];
    f.x = fx;
    f.baseY = (float)SCREEN_H + 2.0f + reefRand01() * 10.0f;
    f.h = 26.0f + reefRand01() * 34.0f;
    f.w = 10.0f + reefRand01() * 10.0f;
    f.phase = reefRand01() * 6.28f;
    f.type = (uint8_t)(reefRand01() * 5.99f);
    f.col = scaleRgb565(kReefCols[(int)(reefRand01() * 7.99f)], 0.20f);
  }

  // ---- background: dim kelp columns rising behind the whole reef ----
  gBackKelpCount = 0;
  for (int side = 0; side < 2; side++) {
    if (reefRand01() < 0.15f) continue;
    int n = 1 + (reefRand01() < 0.55f ? 1 : 0);
    for (int k = 0; k < n && gBackKelpCount < MAX_BACK_KELPS; k++) {
      BackKelp& b = gBackKelps[gBackKelpCount++];
      float dir = side ? -1.0f : 1.0f;
      float edge = side ? (float)SCREEN_W : 0.0f;
      b.x = edge + dir * (8.0f + reefRand01() * 22.0f + k * 18.0f);
      b.h = 100.0f + reefRand01() * 100.0f;
      b.phase = reefRand01() * 6.28f;
      b.straps = 1 + (uint8_t)(reefRand01() * 1.99f);
    }
  }

  // ---- background flora: grey-shifted corals/anemones/sponges on the far ridge ----
  gBackPlantCount = 0;
  int bwant = 5 + (int)(reefRand01() * 3.99f);
  for (int i = 0; i < bwant && gBackPlantCount < MAX_BACK_PLANTS; i++) {
    float bx = 8.0f + reefRand01() * (SCREEN_W - 16.0f);
    BackPlant& p = gBackPlants[gBackPlantCount++];
    p.x = bx;
    p.baseY = (float)gFarTerrainTop[clampVal((int)bx, 0, SCREEN_W - 1)] + 2.0f + reefRand01() * 6.0f;
    p.h = 10.0f + reefRand01() * 16.0f;
    p.w = 4.0f + reefRand01() * 7.0f;
    p.phase = reefRand01() * 6.28f;
    p.type = (uint8_t)(reefRand01() * 4.99f);  // 0 branch coral, 1 anemone, 2 sponge tubes, 3 sea fan, 4 sprout
    uint16_t raw = kReefCols[(int)(reefRand01() * 7.99f)];
    p.col = blendRgb565(scaleRgb565(raw, 0.34f), RGB565(46, 56, 66), 45, 55);
  }
}

static int neonGlowMode = neon::kGlowFull;
static const char* const kNeonGlowNames[3] = {"Off", "Lite", "Full"};

void setNeonGlowMode(int mode) {
  neonGlowMode = clampVal(mode, (int)neon::kGlowOff, (int)neon::kGlowFull);
  markSettingsDirty();
}
static uint16_t neonFishMask = 0x0FFF;  // bit per species drawn as neon

TFT_eSPI tft = TFT_eSPI();
TFT_eSprite canvas = TFT_eSprite(&tft);
TFT_eSprite clockFlipSprite = TFT_eSprite(&tft);
#if !defined(AQUARIUM_BOARD_ST7796U35)
SPIClass touchSPI(HSPI);
XPT2046_Touchscreen touch(TOUCH_CS_PIN, TOUCH_IRQ_PIN);
#endif
SPIClass sdSPI(VSPI);
Preferences prefs;

Fish fishPool[MAX_FISH_POOL];
Flake flakes[MAX_FLAKES];
Bubble bubbles[MAX_BUBBLES];
Sunfish sunfish;
Seahorse seahorses[2];
Snail snail;
Jellyfish jellyfish;
Squid squid;

int fishTargetCount = DEFAULT_FISH;
int bubbleTargetCount = DEFAULT_BUBBLES;
int sunfishFrequency = DEFAULT_SUNFISH_FREQUENCY;
int seahorseFrequency = DEFAULT_SEAHORSE_FREQUENCY;
int autoFeedFrequency = DEFAULT_AUTO_FEED_FREQUENCY;
int snailFrequency = DEFAULT_SNAIL_FREQUENCY;
int jellyfishFrequency = DEFAULT_JELLYFISH_FREQUENCY;
unsigned long cthulhuFeedPelletCount = 0;
unsigned long nextAutoFeedMs = 0;
bool autoFeedSprinkleActive = false;
bool autoFeedSprinkleLeftToRight = true;
int autoFeedSprinkleDropped = 0;
unsigned long autoFeedSprinkleNextMs = 0;
unsigned long autoFeedSprinkleIntervalMs = 220UL;
float seaweedSwaySpeed = DEFAULT_SWAY;
float seaweedLength = DEFAULT_SEAWEED_LENGTH;
float seaweedLengthRandomness = DEFAULT_SEAWEED_LENGTH_RANDOMNESS;
bool hudVisible = false;  // HUD + corner H/S hidden until top-left toggle
bool settingsOpen = false;
bool backlightPanelOpen = false;
bool lightColorModePanelOpen = false;
bool lightSchedulePanelOpen = false;
bool eventsPanelOpen = false;
bool creaturesPanelOpen = false;
SettingsTab activeSettingsTab = SETTINGS_TAB_TANK;
BackgroundStyle backgroundStyle = DEFAULT_BACKGROUND_STYLE;
uint16_t backgroundGradientColor = DEFAULT_BACKGROUND_GRADIENT_COLOR;
bool backgroundRainbowEnabled = false;
uint16_t backgroundRainbowColor = DEFAULT_BACKGROUND_GRADIENT_COLOR;
bool autoSkyEnabled = false;
uint16_t autoSkySunriseColor = DEFAULT_AUTO_SKY_SUNRISE_COLOR;
uint16_t autoSkyDayColor = DEFAULT_AUTO_SKY_DAY_COLOR;
uint16_t autoSkySunsetColor = DEFAULT_AUTO_SKY_SUNSET_COLOR;
uint16_t autoSkyNightColor = DEFAULT_AUTO_SKY_NIGHT_COLOR;
uint16_t autoSkyGradientColor = DEFAULT_AUTO_SKY_DAY_COLOR;
unsigned long lastBackgroundRainbowUpdateMs = 0;
bool displayFlip180 = false;
int lcdBacklightBrightness = DEFAULT_LCD_BACKLIGHT_BRIGHTNESS;
bool ambientLightEnabled = false;
int ambientLightBrightness = DEFAULT_AMBIENT_BRIGHTNESS;
bool ambientLightLinkedToBackground = true;
uint16_t ambientLightColor = DEFAULT_BACKGROUND_GRADIENT_COLOR;
bool ambientLightRainbowEnabled = false;
bool lightScheduleEnabled = DEFAULT_LIGHT_SCHEDULE_ENABLED;
int lightScheduleStartHour = DEFAULT_LIGHT_SCHEDULE_START_HOUR;
int lightScheduleEndHour = DEFAULT_LIGHT_SCHEDULE_END_HOUR;
int lightScheduleDimMinutes = DEFAULT_LIGHT_SCHEDULE_DIM_MINUTES;
LightScheduleDimmingMode lightScheduleDimmingMode = DEFAULT_LIGHT_SCHEDULE_DIM_MODE;
bool lcdBacklightPwmReady = false;
bool ambientGreenPwmReady = false;
bool ambientBluePwmReady = false;
bool ambientRedPwmReady = false;

bool clockVisible = false;
bool clockUse24Hour = false;
bool clockUseInternetTime = false;
ClockDisplayStyle clockDisplayStyle = CLOCK_STYLE_SMALL_TEXT;
ClockSmallPosition clockSmallPosition = CLOCK_SMALL_TOP;
int asciiClockFontIndex = DEFAULT_ASCII_CLOCK_FONT_INDEX;
bool clockStylePanelOpen = false;
bool clockColorPanelOpen = false;
bool backgroundColorPanelOpen = false;
bool autoSkyPanelOpen = false;
bool ambientColorPanelOpen = false;
bool clockFlipHorizontal = false;
AutoSkySlot activeAutoSkyColorSlot = AUTO_SKY_SLOT_NONE;
uint16_t clockSmallTextColor = DEFAULT_SMALL_CLOCK_COLOR;
uint16_t clockAsciiTextColor = DEFAULT_ASCII_CLOCK_COLOR;
bool clockSmallRainbowEnabled = false;
bool clockAsciiRainbowEnabled = false;
bool clockFlipSpriteReady = false;
int timezoneIndex = DEFAULT_TIMEZONE_INDEX;
int clockYear = DEFAULT_CLOCK_YEAR;
int clockMonth = DEFAULT_CLOCK_MONTH;
int clockDay = DEFAULT_CLOCK_DAY;
int clockHour = DEFAULT_CLOCK_HOUR;
int clockMinute = DEFAULT_CLOCK_MINUTE;
unsigned long clockLastMinuteMs = 0;
ClockField activeClockField = CLOCK_FIELD_HOUR;

bool wifiPanelOpen = false;
WifiPanelMode wifiPanelMode = WIFI_PANEL_MAIN;
KeyboardMode keyboardMode = KEYBOARD_LOWER;
bool wifiEnabled = false;
bool wifiRadioStarted = false;
bool wifiScanInProgress = false;
bool wifiConnecting = false;
bool wifiConnected = false;
bool wifiConnectionFailed = false;
bool wifiSavePendingCredentials = false;
bool wifiTimeConfigured = false;
bool wifiTimeSynced = false;
unsigned long lastWifiServiceMs = 0;
char wifiStatusText[40] = "Off";
char wifiSsid[WIFI_SSID_MAX_LEN + 1] = "";
char wifiPass[WIFI_PASS_MAX_LEN + 1] = "";
char pendingWifiSsid[WIFI_SSID_MAX_LEN + 1] = "";
char pendingWifiPass[WIFI_PASS_MAX_LEN + 1] = "";
char wifiPasswordBuffer[WIFI_PASS_MAX_LEN + 1] = "";
char wifiNetworkNames[MAX_WIFI_NETWORKS][WIFI_SSID_MAX_LEN + 1];
int wifiNetworkRssi[MAX_WIFI_NETWORKS];
bool wifiNetworkOpen[MAX_WIFI_NETWORKS];
int wifiNetworkCount = 0;
int wifiNetworkPage = 0;
unsigned long wifiConnectStartMs = 0;
unsigned long wifiLastReconnectMs = 0;
unsigned long wifiLastNtpAttemptMs = 0;
unsigned long wifiLastNtpSyncMs = 0;

bool bootButtonLastReading = false;
bool bootButtonStablePressed = false;
unsigned long bootButtonLastChangeMs = 0;

bool capturePanelOpen = false;
bool captureSdReady = false;
bool captureIndexReady = false;
bool captureSinglePending = false;
bool captureSequenceEnabled = false;
unsigned long captureNextImageIndex = 1;
unsigned long captureNextSequenceIndex = 1;
unsigned long captureStatusMs = 0;
unsigned long captureToastUntilMs = 0;
char captureStatusText[48] = "SD not checked";
char captureLastFile[40] = "";
char captureSequenceDir[24] = "/AQSEQ";
uint8_t bmpRowBuffer[SCREEN_W * 3];
unsigned long respawnButtonFlashUntilMs = 0;
unsigned long seahorseButtonFlashUntilMs = 0;
unsigned long sunfishButtonFlashUntilMs = 0;
unsigned long snailButtonFlashUntilMs = 0;
unsigned long cthulhuButtonFlashUntilMs = 0;
unsigned long jellyfishButtonFlashUntilMs = 0;
unsigned long squidButtonFlashUntilMs = 0;

unsigned long lastMs = 0;
// Animation clock. During sequence capture it advances one video frame per saved BMP,
// so slow SD writes do not create skipped motion in the exported image sequence.
unsigned long aquariumNowMs = 0;
unsigned long fpsTimer = 0;
unsigned long frameCount = 0;
float fps = 0.0f;

unsigned long lastTouchMs = 0;
const unsigned long TOUCH_DEBOUNCE_MS = 160;
static const unsigned long HUD_BUTTON_FLASH_MS = 180;
bool touchWasDown = false;
bool spriteReady = false;
bool touchReady = false;
int mainCanvasActualColorDepth = 0;
int mainCanvasRenderHeight = SCREEN_H;
bool stripRenderActive = false;
int stripRenderY = 0;
uint16_t* gradientBandCache = nullptr;
BackgroundStyle gradientBandCacheStyle = BACKGROUND_STYLE_COUNT;
uint16_t gradientBandCacheColor = 0;
bool settingsDirty = false;
unsigned long settingsDirtyMs = 0;
unsigned long lastSettingsSaveMs = 0;
unsigned long lastLightScheduleServiceMs = 0;
unsigned long lightScheduleWakeUntilMs = 0;
static const unsigned long SETTINGS_SAVE_DELAY_MS = 1200UL;
static const unsigned long CLOCK_AUTOSAVE_INTERVAL_MS = 300000UL;

void beginInternetTimeSync();

void cacheGlyphMetrics(const char* txt, uint8_t& lenOut, int16_t& widthOut, int16_t offsetsOut[]) {
  char prefix[kFishGlyphBuf];
  size_t len = strlen(txt);
  if (len >= kFishGlyphBuf) len = kFishGlyphBuf - 1;

  for (size_t c = 0; c < len; ++c) {
    memcpy(prefix, txt, c);
    prefix[c] = '\0';
    offsetsOut[c] = (int16_t)tft.textWidth(prefix);
  }

  lenOut = (uint8_t)len;
  widthOut = (int16_t)tft.textWidth(txt);
}

void initFishGlyphMetrics() {
  for (int i = 0; i < GLYPH_COUNT; ++i) {
    cacheGlyphMetrics(fishSpecies[i].right, fishGlyphLenRight[i], fishGlyphWidthRight[i], fishGlyphOffsetRight[i]);
    cacheGlyphMetrics(fishMirroredLeft[i], fishGlyphLenLeft[i], fishGlyphWidthLeft[i], fishGlyphOffsetLeft[i]);
  }
}

// ------------------------------ Utility --------------------------------------

void copySafe(char* out, size_t outCap, const char* src) {
  if (outCap == 0) return;
  if (!src) src = "";
  strncpy(out, src, outCap - 1);
  out[outCap - 1] = '\0';
}

void appendCharSafe(char* out, size_t outCap, char c) {
  size_t len = strlen(out);
  if (len + 1 >= outCap) return;
  out[len] = c;
  out[len + 1] = '\0';
}

void removeLastChar(char* out) {
  size_t len = strlen(out);
  if (len > 0) out[len - 1] = '\0';
}

void formatShortText(char* out, size_t outCap, const char* src, size_t maxChars) {
  if (outCap == 0) return;
  if (!src) src = "";
  const size_t len = strlen(src);
  size_t cps = 0;
  for (const char* q = src; *q; ++q)
    if (((uint8_t)*q & 0xC0) != 0x80) ++cps;

  if ((cps <= maxChars && len <= outCap - 1) || maxChars < 4 || outCap < 4) {
    copySafe(out, outCap, src);
    return;
  }

  // keep maxChars-3 whole codepoints that also fit the byte budget
  size_t keep = (cps > maxChars) ? maxChars - 3 : cps;
  size_t bytes = 0, copied = 0;
  const char* q = src;
  while (*q && copied < keep) {
    const size_t step = (((uint8_t)*q & 0xC0) == 0x80) ? 1 : (((uint8_t)*q & 0xE0) == 0xC0) ? 2 : (((uint8_t)*q & 0xF0) == 0xE0) ? 3 : 4;
    if (bytes + step + 4 > outCap - 1) break;
    bytes += step;
    q += step;
    ++copied;
  }
  strncpy(out, src, bytes);
  out[bytes] = '\0';
  strncat(out, "...", outCap - strlen(out) - 1);
}

void markSettingsDirty() {
  settingsDirty = true;
  settingsDirtyMs = millis();
}

int displayRotation() {
  return displayFlip180 ? 3 : 1;
}

void applyTouchOrientation() {
#if !defined(AQUARIUM_BOARD_ST7796U35)
  if (touchReady) touch.setRotation(displayRotation());
#endif
}

// ESP32-2432S028 (no R) boards with non-ILI9341 populators (e.g. TPM408-2.8).
static void panelWriteCmdData(uint8_t cmd, const uint8_t* d, uint8_t n) {
  tft.startWrite();
  tft.writecommand(cmd);
  for (uint8_t i = 0; i < n; i++) tft.writedata(d[i]);
  tft.endWrite();
}
// Two CYD panel populations share this PCB: classic ILI9341 (2432S028R) and a
// ST7789-serial panel (2432S028 / TPM408-2.8) that answers RDDID with garbage
// or 0x85 (ST7789). Detect once at boot and patch the ST7789 up at runtime:
// full power/gamma init + geometry that matches the eye-verified config.
static bool gPanelIsSt7789 = false;

void detectAndFixPanel() {
  const uint32_t rddid = tft.readcommand32(0x04);
  const bool iliId = (rddid & 0x00FFFF00u) == 0x00934100u;
  gPanelIsSt7789 = !iliId;
  Serial.printf("AQ panel RDDID=%08lX mode=%s\n", (unsigned long)rddid,
                gPanelIsSt7789 ? "ST7789" : "ILI9341");
  if (!gPanelIsSt7789) return;

  const uint8_t m60 = 0x60;
  panelWriteCmdData(0x36, &m60, 1);  // MV|MY, no BGR
  static const struct { uint8_t cmd, n; uint8_t d[16]; } kSt7789[] = {
    {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}},  // porctrl
    {0xB7, 1, {0x35}},                          // gatectrl
    {0xBB, 1, {0x19}},                          // vcoms 0.7675vddtyp
    {0xC0, 6, {0x2C, 0x2C, 0x03, 0x03, 0x0F, 0x0F}},  // lcmctrl6
    {0xC2, 1, {0x01}},                          // vdvvr_en
    {0xC3, 1, {0x12}},                          // vdv
    {0xC4, 1, {0x20}},                          // vdvr
    {0xC6, 1, {0x0F}},                          // frctrl2 60Hz
    {0xD0, 3, {0xA4, 0xA1, 0x24}},              // pwctrl1
    {0xE0, 16, {0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x60}},
    {0xE1, 16, {0xD0, 0x04, 0x0C, 0x0F, 0x06, 0x26, 0x36, 0x3D, 0x3F, 0x15, 0x13, 0x0D, 0x24, 0x2F}},
    {0x20, 0, {}},                              // inversion off (verified)
    {0x3A, 1, {0x55}},                          // 16-bit colour
    {0x11, 0, {}},                              // sleep out
  };
  for (const auto& e : kSt7789) panelWriteCmdData(e.cmd, e.d, e.n);
  delay(120);
}

void applyDisplayOrientation(bool clearScreen) {
  tft.setRotation(displayRotation());
  if (gPanelIsSt7789) {
    const uint8_t madctl = displayFlip180 ? 0xA0 : 0x60;
    panelWriteCmdData(0x36, &madctl, 1);
    tft.startWrite(); tft.writecommand(0x20); tft.endWrite();  // inversion OFF (verified: INVON gives negative)
  }
  applyTouchOrientation();
  if (clearScreen) tft.fillScreen(BG_COLOR);
}

void setDisplayFlip180(bool flipped) {
  if (displayFlip180 == flipped) return;
  displayFlip180 = flipped;
  applyDisplayOrientation(true);
  markSettingsDirty();
}

void invalidateBackgroundGradientCache() {
  gradientBandCacheStyle = BACKGROUND_STYLE_COUNT;
}

void releaseGradientBandCache() {
  if (gradientBandCache == nullptr) return;
  free(gradientBandCache);
  gradientBandCache = nullptr;
  invalidateBackgroundGradientCache();
}

float aquariumTimeSec() {
  return aquariumNowMs * 0.001f;
}

static inline float wrappedSinf(float radians) {
  static const float TWO_PI_F = 6.28318530718f;
  // Keep long-running wave animations fast: large sine inputs get slower on ESP32 math libs.
  if (radians > TWO_PI_F || radians < -TWO_PI_F) {
    radians = fmodf(radians, TWO_PI_F);
  }
  return sinf(radians);
}

void setCaptureStatus(const char* status, bool toast = false) {
  copySafe(captureStatusText, sizeof(captureStatusText), status);
  captureStatusMs = millis();
  if (toast) captureToastUntilMs = captureStatusMs + 2400UL;
}

void beginCaptureSdBus() {
  pinMode(AQUARIUM_TFT_CS_PIN, OUTPUT);
  pinMode(SD_CS_PIN, OUTPUT);
  digitalWrite(AQUARIUM_TFT_CS_PIN, HIGH);
  digitalWrite(SD_CS_PIN, HIGH);
  sdSPI.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN);
  sdSPI.setFrequency(SD_SPI_FREQUENCY);
}

void restoreTftBus() {
  digitalWrite(SD_CS_PIN, HIGH);
  digitalWrite(AQUARIUM_TFT_CS_PIN, HIGH);
  SPIClass& tftSpi = TFT_eSPI::getSPIinstance();
  tftSpi.begin(AQUARIUM_TFT_SCK_PIN, AQUARIUM_TFT_MISO_PIN, AQUARIUM_TFT_MOSI_PIN, -1);
  tftSpi.setFrequency(TFT_SPI_FREQUENCY);
}

void writeLE16(File& file, uint16_t value) {
  uint8_t bytes[2] = {(uint8_t)(value & 0xFF), (uint8_t)(value >> 8)};
  file.write(bytes, sizeof(bytes));
}

void writeLE32(File& file, uint32_t value) {
  uint8_t bytes[4] = {
      (uint8_t)(value & 0xFF),
      (uint8_t)((value >> 8) & 0xFF),
      (uint8_t)((value >> 16) & 0xFF),
      (uint8_t)((value >> 24) & 0xFF)};
  file.write(bytes, sizeof(bytes));
}

void writeBmpHeader(File& file) {
  const uint32_t rowSize = SCREEN_W * 3UL;
  const uint32_t pixelBytes = rowSize * SCREEN_H;
  const uint32_t fileSize = 54UL + pixelBytes;

  file.write((const uint8_t*)"BM", 2);
  writeLE32(file, fileSize);
  writeLE16(file, 0);
  writeLE16(file, 0);
  writeLE32(file, 54);
  writeLE32(file, 40);
  writeLE32(file, SCREEN_W);
  writeLE32(file, SCREEN_H);
  writeLE16(file, 1);
  writeLE16(file, 24);
  writeLE32(file, 0);
  writeLE32(file, pixelBytes);
  writeLE32(file, 2835);
  writeLE32(file, 2835);
  writeLE32(file, 0);
  writeLE32(file, 0);
}

bool writeBmpSpriteRow(File& file, TFT_eSprite& s, int localY) {
  const uint32_t rowSize = SCREEN_W * 3UL;
  for (int x = 0; x < SCREEN_W; ++x) {
    uint16_t color = s.readPixel(x, localY);
    int o = x * 3;
    bmpRowBuffer[o + 0] = (uint8_t)(((color & 0x1F) * 255) / 31);
    bmpRowBuffer[o + 1] = (uint8_t)((((color >> 5) & 0x3F) * 255) / 63);
    bmpRowBuffer[o + 2] = (uint8_t)((((color >> 11) & 0x1F) * 255) / 31);
  }
  return file.write(bmpRowBuffer, rowSize) == rowSize;
}

void capturePath(char* out, size_t outCap, bool sequence, unsigned long index) {
  if (sequence) {
    snprintf(out, outCap, "%s/SEQ_%06lu.BMP", captureSequenceDir, index);
  } else {
    snprintf(out, outCap, "%s/SCR_%06lu.BMP", CAPTURE_DIR, index);
  }
}

unsigned long findNextCaptureIndex(bool sequence, unsigned long startIndex) {
  char path[40];
  unsigned long limit = sequence ? 999999UL : 9999UL;
  unsigned long index = clampVal(startIndex, 1UL, limit);
  while (index <= limit) {
    capturePath(path, sizeof(path), sequence, index);
    if (!SD.exists(path)) return index;
    index++;
  }
  return 1UL;
}

bool ensureCaptureSdReady() {
  beginCaptureSdBus();

  bool justMounted = false;
  if (!captureSdReady) {
    SD.end();
    delay(12);
    captureSdReady = SD.begin(SD_CS_PIN, sdSPI, SD_SPI_FREQUENCY);
    justMounted = captureSdReady;
  }

  if (!captureSdReady) {
    captureSdReady = false;
    captureIndexReady = false;
    captureSequenceEnabled = false;
    capturePanelOpen = true;
    setCaptureStatus("SD begin failed");
    return false;
  }

  if (justMounted && SD.cardType() == CARD_NONE) {
    SD.end();
    captureSdReady = false;
    captureIndexReady = false;
    captureSequenceEnabled = false;
    capturePanelOpen = true;
    setCaptureStatus("No card");
    return false;
  }

  SD.mkdir(CAPTURE_DIR);
  SD.mkdir(SEQUENCE_DIR);
  if (!captureIndexReady) {
    // Avoid scanning old sequence frames here. A card with thousands of BMPs in
    // /AQSEQ can otherwise look frozen while Check probes every old filename.
    captureNextImageIndex = clampVal(captureNextImageIndex, 1UL, 9999UL);
    captureNextSequenceIndex = 1;
    captureIndexReady = true;
  }
  if (!captureSequenceEnabled) {
    unsigned long cardMb = (unsigned long)(SD.cardSize() / (1024ULL * 1024ULL));
    char status[48];
    snprintf(status, sizeof(status), "SD OK %luMB", cardMb);
    setCaptureStatus(status);
  }
  return true;
}

bool checkCaptureSdReady() {
  captureSdReady = false;
  captureIndexReady = false;
  bool ready = ensureCaptureSdReady();
  restoreTftBus();
  return ready;
}

void freeRenderBuffersForCaptureSd(bool resetCaptureState = true) {
  canvas.deleteSprite();
  spriteReady = false;
  stripRenderActive = false;
  stripRenderY = 0;
  mainCanvasActualColorDepth = 0;
  mainCanvasRenderHeight = 0;
  releaseGradientBandCache();
  SD.end();
  captureSdReady = false;
  if (resetCaptureState) {
    captureIndexReady = false;
    captureSequenceEnabled = false;
  }
  delay(1);
}

bool checkCaptureSdReadyLowMemory() {
  setCaptureStatus("Checking SD...");
  captureSequenceEnabled = false;
  freeRenderBuffersForCaptureSd();

  bool ready = ensureCaptureSdReady();
  endCaptureSdSession();
  restoreMainCanvasAfterSlowCapture();
  return ready;
}

bool beginCaptureSequenceSession() {
  beginCaptureSdBus();
  for (int attempt = 0; attempt < 8; ++attempt) {
    unsigned long sessionId = (unsigned long)esp_random();
    if (sessionId == 0) sessionId = millis();
    snprintf(captureSequenceDir, sizeof(captureSequenceDir), "%s/S%08lX", SEQUENCE_DIR, sessionId);
    if (SD.mkdir(captureSequenceDir)) {
      captureNextSequenceIndex = 1;
      restoreTftBus();
      return true;
    }
  }

  copySafe(captureSequenceDir, sizeof(captureSequenceDir), SEQUENCE_DIR);
  setCaptureStatus("Seq dir failed");
  restoreTftBus();
  return false;
}

bool beginCaptureSequenceSessionLowMemory() {
  setCaptureStatus("Starting seq...");
  freeRenderBuffersForCaptureSd();

  bool ready = ensureCaptureSdReady();
  bool started = ready && beginCaptureSequenceSession();
  endCaptureSdSession();
  restoreMainCanvasAfterSlowCapture();
  return started;
}

bool saveBmpToSd(TFT_eSprite& s, const char* path) {
  File file = SD.open(path, FILE_WRITE);
  if (!file) {
    setCaptureStatus("File open failed");
    captureSequenceEnabled = false;
    capturePanelOpen = true;
    return false;
  }

  writeBmpHeader(file);

  for (int y = SCREEN_H - 1; y >= 0; --y) {
    if (!writeBmpSpriteRow(file, s, y)) {
      file.close();
      setCaptureStatus("Write failed");
      captureSequenceEnabled = false;
      capturePanelOpen = true;
      return false;
    }
  }

  file.close();
  return true;
}

bool saveNextCaptureFrame(TFT_eSprite& s, bool sequence, bool showToast) {
  if (!ensureCaptureSdReady()) {
    restoreTftBus();
    return false;
  }

  char path[40];
  unsigned long& index = sequence ? captureNextSequenceIndex : captureNextImageIndex;
  if (!sequence) index = findNextCaptureIndex(false, index);
  capturePath(path, sizeof(path), sequence, index);

  if (!saveBmpToSd(s, path)) {
    restoreTftBus();
    return false;
  }

  index++;
  copySafe(captureLastFile, sizeof(captureLastFile), path);
  char status[48];
  snprintf(status, sizeof(status), "Saved %s", strrchr(path, '/') ? strrchr(path, '/') + 1 : path);
  setCaptureStatus(status, showToast);
  restoreTftBus();
  return true;
}

void requestSingleCapture() {
  captureSinglePending = true;
  setCaptureStatus("Saving BMP...");
}

void stopCaptureRecording(bool showToast) {
  if (!captureSequenceEnabled) return;
  captureSequenceEnabled = false;
  setCaptureStatus("Recording stopped", showToast);
}

void setCaptureSequenceEnabled(bool enabled) {
  if (!enabled) {
    stopCaptureRecording(false);
    return;
  }

  if (beginCaptureSequenceSessionLowMemory()) {
    captureSequenceEnabled = true;
    capturePanelOpen = false;
    settingsOpen = false;
    wifiPanelOpen = false;
    hudVisible = false;
    captureToastUntilMs = 0;
    setCaptureStatus("Recording frames");
  }
}

float frand(float a, float b) {
  return a + (b - a) * (float)random(0, 10000) / 9999.0f;
}

int fishVisualWidth(const Fish& f) {
  if (f.visualWidth > 0) return f.visualWidth;
  return (int)strlen(fishGlyphDrawing(f)) * 12;  // Font 2 fallback before metrics init
}

inline int activeFishLimit() {
  return clampVal(fishTargetCount, 0, MAX_FISH_POOL);
}

inline int activeBubbleLimit() {
  return clampVal(bubbleTargetCount, 0, MAX_BUBBLES);
}

inline bool fishAvoidanceEnabled() {
  return true;
}

int normalizeSunfishFrequency(int value) {
  int best = SUNFISH_FREQUENCY_OPTIONS[0];
  int bestDiff = abs(value - best);
  for (int i = 1; i < SUNFISH_FREQUENCY_OPTION_COUNT; ++i) {
    int diff = abs(value - SUNFISH_FREQUENCY_OPTIONS[i]);
    if (diff < bestDiff) {
      best = SUNFISH_FREQUENCY_OPTIONS[i];
      bestDiff = diff;
    }
  }
  return best;
}

int normalizeSeahorseFrequency(int value) {
  int best = SEAHORSE_FREQUENCY_OPTIONS[0];
  int bestDiff = abs(value - best);
  for (int i = 1; i < SEAHORSE_FREQUENCY_OPTION_COUNT; ++i) {
    int diff = abs(value - SEAHORSE_FREQUENCY_OPTIONS[i]);
    if (diff < bestDiff) {
      best = SEAHORSE_FREQUENCY_OPTIONS[i];
      bestDiff = diff;
    }
  }
  return best;
}

int normalizeAutoFeedFrequency(int value) {
  int best = AUTO_FEED_FREQUENCY_OPTIONS[0];
  int bestDiff = abs(value - best);
  for (int i = 1; i < AUTO_FEED_FREQUENCY_OPTION_COUNT; ++i) {
    int diff = abs(value - AUTO_FEED_FREQUENCY_OPTIONS[i]);
    if (diff < bestDiff) {
      best = AUTO_FEED_FREQUENCY_OPTIONS[i];
      bestDiff = diff;
    }
  }
  return best;
}

int normalizeCreatureFrequency(int value) {
  int best = CREATURE_FREQUENCY_OPTIONS[0];
  int bestDiff = abs(value - best);
  for (int i = 1; i < CREATURE_FREQUENCY_OPTION_COUNT; ++i) {
    int diff = abs(value - CREATURE_FREQUENCY_OPTIONS[i]);
    if (diff < bestDiff) {
      best = CREATURE_FREQUENCY_OPTIONS[i];
      bestDiff = diff;
    }
  }
  return best;
}

void cycleSunfishFrequency(int delta) {
  int current = normalizeSunfishFrequency(sunfishFrequency);
  int index = 0;
  for (int i = 0; i < SUNFISH_FREQUENCY_OPTION_COUNT; ++i) {
    if (SUNFISH_FREQUENCY_OPTIONS[i] == current) {
      index = i;
      break;
    }
  }

  index += delta;
  if (index < 0) index = SUNFISH_FREQUENCY_OPTION_COUNT - 1;
  if (index >= SUNFISH_FREQUENCY_OPTION_COUNT) index = 0;
  sunfishFrequency = SUNFISH_FREQUENCY_OPTIONS[index];
  if (!sunfish.active) sunfish.nextSpawnMs = 0;
  markSettingsDirty();
}

void cycleSeahorseFrequency(int delta) {
  int current = normalizeSeahorseFrequency(seahorseFrequency);
  int index = 0;
  for (int i = 0; i < SEAHORSE_FREQUENCY_OPTION_COUNT; ++i) {
    if (SEAHORSE_FREQUENCY_OPTIONS[i] == current) {
      index = i;
      break;
    }
  }

  index += delta;
  if (index < 0) index = SEAHORSE_FREQUENCY_OPTION_COUNT - 1;
  if (index >= SEAHORSE_FREQUENCY_OPTION_COUNT) index = 0;
  seahorseFrequency = SEAHORSE_FREQUENCY_OPTIONS[index];
  for (int si = 0; si < 2; si++) {
    if (!seahorses[si].active) seahorses[si].nextSpawnMs = 0;
  }
  markSettingsDirty();
}

void cycleAutoFeedFrequency(int delta) {
  int current = normalizeAutoFeedFrequency(autoFeedFrequency);
  int index = 0;
  for (int i = 0; i < AUTO_FEED_FREQUENCY_OPTION_COUNT; ++i) {
    if (AUTO_FEED_FREQUENCY_OPTIONS[i] == current) {
      index = i;
      break;
    }
  }

  index += delta;
  if (index < 0) index = AUTO_FEED_FREQUENCY_OPTION_COUNT - 1;
  if (index >= AUTO_FEED_FREQUENCY_OPTION_COUNT) index = 0;
  autoFeedFrequency = AUTO_FEED_FREQUENCY_OPTIONS[index];
  if (autoFeedFrequency <= 0) {
    nextAutoFeedMs = 0;
    autoFeedSprinkleActive = false;
  } else {
    nextAutoFeedMs = aquariumNowMs + AUTO_FEED_FIRST_DROP_MS;
    autoFeedSprinkleActive = false;
  }
  markSettingsDirty();
}

void cycleSnailFrequency(int delta) {
  int current = normalizeCreatureFrequency(snailFrequency);
  int index = 0;
  for (int i = 0; i < CREATURE_FREQUENCY_OPTION_COUNT; ++i) {
    if (CREATURE_FREQUENCY_OPTIONS[i] == current) {
      index = i;
      break;
    }
  }

  index += delta;
  if (index < 0) index = CREATURE_FREQUENCY_OPTION_COUNT - 1;
  if (index >= CREATURE_FREQUENCY_OPTION_COUNT) index = 0;
  snailFrequency = CREATURE_FREQUENCY_OPTIONS[index];
  if (!snail.active) snail.nextSpawnMs = 0;
  markSettingsDirty();
}

void cycleJellyfishFrequency(int delta) {
  int current = normalizeCreatureFrequency(jellyfishFrequency);
  int index = 0;
  for (int i = 0; i < CREATURE_FREQUENCY_OPTION_COUNT; ++i) {
    if (CREATURE_FREQUENCY_OPTIONS[i] == current) {
      index = i;
      break;
    }
  }

  index += delta;
  if (index < 0) index = CREATURE_FREQUENCY_OPTION_COUNT - 1;
  if (index >= CREATURE_FREQUENCY_OPTION_COUNT) index = 0;
  jellyfishFrequency = CREATURE_FREQUENCY_OPTIONS[index];
  if (!jellyfish.active) jellyfish.nextSpawnMs = 0;
  markSettingsDirty();
}

unsigned long sunfishSpawnIntervalMs() {
  int frequency = normalizeSunfishFrequency(sunfishFrequency);
  return 3600000UL / (unsigned long)frequency;
}

unsigned long seahorseSpawnIntervalMs() {
  int frequency = normalizeSeahorseFrequency(seahorseFrequency);
  return 3600000UL / (unsigned long)frequency;
}

unsigned long autoFeedIntervalMs() {
  int frequency = normalizeAutoFeedFrequency(autoFeedFrequency);
  if (frequency <= 0) return 0;
  return 3600000UL / (unsigned long)frequency;
}

unsigned long snailSpawnIntervalMs() {
  int frequency = normalizeCreatureFrequency(snailFrequency);
  if (frequency <= 0) return 0;
  return 3600000UL / (unsigned long)frequency;
}

unsigned long jellyfishSpawnIntervalMs() {
  int frequency = normalizeCreatureFrequency(jellyfishFrequency);
  if (frequency <= 0) return 0;
  return 3600000UL / (unsigned long)frequency;
}

inline uint8_t fishGlyphLength(const Fish& f) {
  return (f.vx >= 0.0f) ? fishGlyphLenRight[f.type] : fishGlyphLenLeft[f.type];
}

inline const int16_t* fishGlyphOffsets(const Fish& f) {
  return (f.vx >= 0.0f) ? fishGlyphOffsetRight[f.type] : fishGlyphOffsetLeft[f.type];
}

int screenMapX(int rawX) {
  rawX = clampVal(rawX, TOUCH_RAW_MIN_X, TOUCH_RAW_MAX_X);
  return map(rawX, TOUCH_RAW_MIN_X, TOUCH_RAW_MAX_X, 0, SCREEN_W - 1);
}

int screenMapY(int rawY) {
  rawY = clampVal(rawY, TOUCH_RAW_MIN_Y, TOUCH_RAW_MAX_Y);
  return map(rawY, TOUCH_RAW_MIN_Y, TOUCH_RAW_MAX_Y, 0, SCREEN_H - 1);
}

int physicalMapX(int rawX) {
  rawX = clampVal(rawX, TOUCH_RAW_MIN_X, TOUCH_RAW_MAX_X);
  return map(rawX, TOUCH_RAW_MIN_X, TOUCH_RAW_MAX_X, 0, PHYSICAL_SCREEN_W - 1);
}

int physicalMapY(int rawY) {
  rawY = clampVal(rawY, TOUCH_RAW_MIN_Y, TOUCH_RAW_MAX_Y);
  return map(rawY, TOUCH_RAW_MIN_Y, TOUCH_RAW_MAX_Y, 0, PHYSICAL_SCREEN_H - 1);
}

int16_t touchBestTwoAverage(int16_t a, int16_t b, int16_t c) {
  int16_t ab = abs(a - b);
  int16_t ac = abs(a - c);
  int16_t bc = abs(b - c);
  if (ab <= ac && ab <= bc) return (a + b) >> 1;
  if (ac <= ab && ac <= bc) return (a + c) >> 1;
  return (b + c) >> 1;
}

bool initTouchHardware() {
#if defined(AQUARIUM_BOARD_ST7796U35)
  pinMode(TOUCH_CS_PIN, OUTPUT);
  digitalWrite(TOUCH_CS_PIN, HIGH);
  pinMode(TOUCH_IRQ_PIN, INPUT);
  return true;
#else
  touchSPI.begin(TOUCH_CLK_PIN, TOUCH_MISO_PIN, TOUCH_MOSI_PIN, TOUCH_CS_PIN);
  return touch.begin(touchSPI);
#endif
}

#if defined(AQUARIUM_BOARD_ST7796U35)
bool readSharedSpiTouchPoint(int& sx, int& sy) {
  SPIClass& displaySpi = TFT_eSPI::getSPIinstance();
  int16_t samples[6];
  int z = 0;

  digitalWrite(AQUARIUM_TFT_CS_PIN, HIGH);
  displaySpi.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
  digitalWrite(TOUCH_CS_PIN, LOW);

  displaySpi.transfer(0xB1);                         // Z1
  int16_t z1 = displaySpi.transfer16(0xC1) >> 3;     // Z2
  z = z1 + 4095;
  int16_t z2 = displaySpi.transfer16(0x91) >> 3;     // X
  z -= z2;

  if (z >= 400) {
    displaySpi.transfer16(0x91);                     // Dummy X, first read is noisy
    samples[0] = displaySpi.transfer16(0xD1) >> 3;   // Y
    samples[1] = displaySpi.transfer16(0x91) >> 3;   // X
    samples[2] = displaySpi.transfer16(0xD1) >> 3;   // Y
    samples[3] = displaySpi.transfer16(0x91) >> 3;   // X
  } else {
    samples[0] = samples[1] = samples[2] = samples[3] = 0;
  }
  samples[4] = displaySpi.transfer16(0xD0) >> 3;     // Last Y, power down
  samples[5] = displaySpi.transfer16(0) >> 3;

  digitalWrite(TOUCH_CS_PIN, HIGH);
  displaySpi.endTransaction();

  if (z < 400) return false;

  int rawX = touchBestTwoAverage(samples[0], samples[2], samples[4]);
  int rawY = touchBestTwoAverage(samples[1], samples[3], samples[5]);
  int physicalX = PHYSICAL_SCREEN_W - 1 - physicalMapX(rawX);
  int physicalY = physicalMapY(rawY);
  sx = physicalX - DISPLAY_OFFSET_X;
  sy = physicalY - DISPLAY_OFFSET_Y;
  return (sx >= 0 && sx < SCREEN_W && sy >= 0 && sy < SCREEN_H);
}
#endif
bool readTouchPoint(int& sx, int& sy) {
  if (!touchReady) return false;
#if defined(AQUARIUM_BOARD_ST7796U35)
  return readSharedSpiTouchPoint(sx, sy);
#else
  if (!touch.touched()) return false;
  TS_Point p = touch.getPoint();
  sx = screenMapX(p.x);
  sy = screenMapY(p.y);
  return (sx >= 0 && sx < SCREEN_W && sy >= 0 && sy < SCREEN_H);
#endif
}

bool isLeapYear(int year) {
  return ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
}

int daysInMonth(int year, int month) {
  static const uint8_t daysByMonth[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  month = clampVal(month, 1, 12);
  if (month == 2 && isLeapYear(year)) return 29;
  return daysByMonth[month - 1];
}

void normalizeClockDate() {
  clockYear = clampVal(clockYear, CLOCK_MIN_YEAR, CLOCK_MAX_YEAR);
  clockMonth = clampVal(clockMonth, 1, 12);
  clockDay = clampVal(clockDay, 1, daysInMonth(clockYear, clockMonth));
  clockHour = clampVal(clockHour, 0, 23);
  clockMinute = clampVal(clockMinute, 0, 59);
}

void incrementClockDay() {
  clockDay++;
  if (clockDay > daysInMonth(clockYear, clockMonth)) {
    clockDay = 1;
    clockMonth++;
    if (clockMonth > 12) {
      clockMonth = 1;
      if (clockYear < CLOCK_MAX_YEAR) clockYear++;
    }
  }
}

void decrementClockDay() {
  clockDay--;
  if (clockDay < 1) {
    clockMonth--;
    if (clockMonth < 1) {
      clockMonth = 12;
      if (clockYear > CLOCK_MIN_YEAR) clockYear--;
    }
    clockDay = daysInMonth(clockYear, clockMonth);
  }
}

void addClockMinute(int delta) {
  if (delta > 0) {
    clockMinute++;
    if (clockMinute >= 60) {
      clockMinute = 0;
      clockHour++;
      if (clockHour >= 24) {
        clockHour = 0;
        incrementClockDay();
      }
    }
  } else if (delta < 0) {
    clockMinute--;
    if (clockMinute < 0) {
      clockMinute = 59;
      clockHour--;
      if (clockHour < 0) {
        clockHour = 23;
        decrementClockDay();
      }
    }
  }
}

void updateClock(unsigned long now) {
  while (now - clockLastMinuteMs >= 60000UL) {
    clockLastMinuteMs += 60000UL;
    addClockMinute(1);
  }
}

void resetClockTick() {
  clockLastMinuteMs = millis();
}

void selectClockField(int delta) {
  int next = (int)activeClockField + delta;
  if (next < 0) next = CLOCK_FIELD_COUNT - 1;
  if (next >= CLOCK_FIELD_COUNT) next = 0;
  activeClockField = (ClockField)next;
}

void adjustClockField(int delta) {
  switch (activeClockField) {
    case CLOCK_FIELD_YEAR:
      clockYear = clampVal(clockYear + delta, CLOCK_MIN_YEAR, CLOCK_MAX_YEAR);
      break;
    case CLOCK_FIELD_MONTH:
      clockMonth += delta;
      if (clockMonth < 1) clockMonth = 12;
      if (clockMonth > 12) clockMonth = 1;
      break;
    case CLOCK_FIELD_DAY:
      clockDay += delta;
      if (clockDay < 1) clockDay = daysInMonth(clockYear, clockMonth);
      if (clockDay > daysInMonth(clockYear, clockMonth)) clockDay = 1;
      break;
    case CLOCK_FIELD_HOUR:
      clockHour += delta;
      if (clockHour < 0) clockHour = 23;
      if (clockHour > 23) clockHour = 0;
      break;
    case CLOCK_FIELD_MINUTE:
      clockMinute += delta;
      if (clockMinute < 0) clockMinute = 59;
      if (clockMinute > 59) clockMinute = 0;
      break;
    default:
      break;
  }
  normalizeClockDate();
  resetClockTick();
  markSettingsDirty();
}

const char* clockFieldName() {
  switch (activeClockField) {
    case CLOCK_FIELD_YEAR:
      return "Year";
    case CLOCK_FIELD_MONTH:
      return "Month";
    case CLOCK_FIELD_DAY:
      return "Day";
    case CLOCK_FIELD_HOUR:
      return "Hour";
    case CLOCK_FIELD_MINUTE:
      return "Minute";
    default:
      return "Clock";
  }
}

void formatClockFieldValue(char* out, size_t outCap) {
  switch (activeClockField) {
    case CLOCK_FIELD_YEAR:
      snprintf(out, outCap, "%d", clockYear);
      break;
    case CLOCK_FIELD_MONTH:
      snprintf(out, outCap, "%02d", clockMonth);
      break;
    case CLOCK_FIELD_DAY:
      snprintf(out, outCap, "%02d", clockDay);
      break;
    case CLOCK_FIELD_HOUR:
      if (clockUse24Hour) {
        snprintf(out, outCap, "%02d", clockHour);
      } else {
        int h = clockHour % 12;
        if (h == 0) h = 12;
        snprintf(out, outCap, "%d %s", h, clockHour < 12 ? "AM" : "PM");
      }
      break;
    case CLOCK_FIELD_MINUTE:
      snprintf(out, outCap, "%02d", clockMinute);
      break;
    default:
      snprintf(out, outCap, "--");
      break;
  }
}

void formatClockDisplay(char* out, size_t outCap) {
  static const char* monthNames[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  if (clockUse24Hour) {
    snprintf(out, outCap, "%s %02d  %02d:%02d", monthNames[clockMonth - 1], clockDay, clockHour, clockMinute);
  } else {
    int h = clockHour % 12;
    if (h == 0) h = 12;
    snprintf(out, outCap, "%s %02d  %d:%02d %s", monthNames[clockMonth - 1], clockDay, h, clockMinute,
             clockHour < 12 ? "AM" : "PM");
  }
}

void formatClockTimeOnly(char* out, size_t outCap, bool includeMeridiem) {
  if (clockUse24Hour) {
    snprintf(out, outCap, "%02d:%02d", clockHour, clockMinute);
  } else {
    int h = clockHour % 12;
    if (h == 0) h = 12;
    if (includeMeridiem) {
      snprintf(out, outCap, "%d:%02d %s", h, clockMinute, clockHour < 12 ? "am" : "pm");
    } else {
      snprintf(out, outCap, "%d:%02d", h, clockMinute);
    }
  }
}

const AsciiClockFont& currentAsciiClockFont() {
  asciiClockFontIndex = clampVal(asciiClockFontIndex, 0, ASCII_CLOCK_FONT_COUNT - 1);
  return kAsciiClockFonts[asciiClockFontIndex];
}

void adjustAsciiClockFont(int delta) {
  asciiClockFontIndex += delta;
  while (asciiClockFontIndex < 0) asciiClockFontIndex += ASCII_CLOCK_FONT_COUNT;
  while (asciiClockFontIndex >= ASCII_CLOCK_FONT_COUNT) asciiClockFontIndex -= ASCII_CLOCK_FONT_COUNT;
  markSettingsDirty();
}

const AsciiClockGlyph& asciiClockGlyphFor(const AsciiClockFont& font, char c) {
  for (int i = 0; i < font.glyphCount; ++i) {
    if (font.glyphs[i].c == c) return font.glyphs[i];
  }
  return font.glyphs[font.glyphCount - 1];  // Space
}

int asciiClockGlyphWidth(const AsciiClockFont& font, const AsciiClockGlyph& glyph) {
  int width = 1;
  for (int row = 0; row < font.rowCount; ++row) {
    const char* glyphRow = glyph.rows[row] ? glyph.rows[row] : "";
    int rowWidth = strlen(glyphRow);
    if (rowWidth > width) width = rowWidth;
  }
  return width;
}

int asciiClockTextCols(const char* text, const AsciiClockFont& font) {
  int cols = 0;
  for (size_t i = 0; text[i] != '\0'; ++i) {
    if (i > 0) cols += font.glyphGap;
    cols += asciiClockGlyphWidth(font, asciiClockGlyphFor(font, text[i]));
  }
  return cols;
}

void appendAsciiClockGlyphRow(char* out, size_t outCap, const AsciiClockFont& font, const AsciiClockGlyph& glyph,
                              int row) {
  int width = asciiClockGlyphWidth(font, glyph);
  const char* glyphRow = glyph.rows[row] ? glyph.rows[row] : "";
  int rowLen = strlen(glyphRow);
  for (int col = 0; col < width; ++col) {
    appendCharSafe(out, outCap, col < rowLen ? glyphRow[col] : ' ');
  }
}

void trimTrailingSpaces(char* out) {
  int len = strlen(out);
  while (len > 0 && out[len - 1] == ' ') {
    out[--len] = '\0';
  }
}

char mirroredClockChar(char c) {
  switch (c) {
    case '/': return '\\';
    case '\\': return '/';
    case '(': return ')';
    case ')': return '(';
    case '[': return ']';
    case ']': return '[';
    case '{': return '}';
    case '}': return '{';
    case '<': return '>';
    case '>': return '<';
    default: return c;
  }
}

void mirrorClockTextInPlace(char* text) {
  int len = strlen(text);
  for (int i = 0; i < len / 2; ++i) {
    char left = mirroredClockChar(text[i]);
    char right = mirroredClockChar(text[len - 1 - i]);
    text[i] = right;
    text[len - 1 - i] = left;
  }
  if (len % 2 == 1) {
    text[len / 2] = mirroredClockChar(text[len / 2]);
  }
}

uint16_t activeRainbowColor() {
  unsigned long now = aquariumNowMs != 0 ? aquariumNowMs : millis();
  return rainbowColorAtMs(now);
}

bool activeClockTextRainbowEnabled() {
  return (clockDisplayStyle == CLOCK_STYLE_ASCII) ? clockAsciiRainbowEnabled : clockSmallRainbowEnabled;
}

uint16_t storedActiveClockTextColor() {
  return (clockDisplayStyle == CLOCK_STYLE_ASCII) ? clockAsciiTextColor : clockSmallTextColor;
}

uint16_t activeClockTextColor() {
  return activeClockTextRainbowEnabled() ? activeRainbowColor() : storedActiveClockTextColor();
}

uint16_t currentAsciiClockTextColor() {
  return clockAsciiRainbowEnabled ? activeRainbowColor() : clockAsciiTextColor;
}

uint16_t currentSmallClockTextColor() {
  return clockSmallRainbowEnabled ? activeRainbowColor() : clockSmallTextColor;
}

void setActiveClockTextColor(uint16_t color) {
  if (clockDisplayStyle == CLOCK_STYLE_ASCII) {
    clockAsciiTextColor = color;
    clockAsciiRainbowEnabled = false;
  } else {
    clockSmallTextColor = color;
    clockSmallRainbowEnabled = false;
  }
  markSettingsDirty();
}

void setActiveClockTextRainbowEnabled(bool enabled) {
  if (clockDisplayStyle == CLOCK_STYLE_ASCII) {
    clockAsciiRainbowEnabled = enabled;
  } else {
    clockSmallRainbowEnabled = enabled;
  }
  markSettingsDirty();
}

const TimezoneOption& currentTimezone() {
  timezoneIndex = clampVal(timezoneIndex, 0, TIMEZONE_COUNT - 1);
  return timezoneOptions[timezoneIndex];
}

void cycleTimezone(int delta) {
  timezoneIndex += delta;
  if (timezoneIndex < 0) timezoneIndex = TIMEZONE_COUNT - 1;
  if (timezoneIndex >= TIMEZONE_COUNT) timezoneIndex = 0;
  wifiTimeConfigured = false;
  wifiTimeSynced = false;
  if (clockUseInternetTime && wifiConnected) {
    beginInternetTimeSync();
  }
  markSettingsDirty();
}

const char* backgroundStyleName() {
  switch (backgroundStyle) {
    case BACKGROUND_STYLE_BLACK:
      return "Black";
    case BACKGROUND_STYLE_DITHERED:
      return "Dithered";
    case BACKGROUND_STYLE_SMOOTH:
      return "Smooth";
    case BACKGROUND_STYLE_FLOWERS:
      return "Flowers";
    default:
      return "Background";
  }
}

bool backgroundUsesGradientColor() {
  return backgroundStyle == BACKGROUND_STYLE_DITHERED || backgroundStyle == BACKGROUND_STYLE_SMOOTH;
}

const char* autoSkySlotName(AutoSkySlot slot) {
  switch (slot) {
    case AUTO_SKY_SUNRISE:
      return "Sunrise";
    case AUTO_SKY_DAY:
      return "Day";
    case AUTO_SKY_SUNSET:
      return "Sunset";
    case AUTO_SKY_NIGHT:
      return "Night";
    default:
      return "Sky";
  }
}

uint16_t autoSkySlotColor(AutoSkySlot slot) {
  switch (slot) {
    case AUTO_SKY_SUNRISE:
      return autoSkySunriseColor;
    case AUTO_SKY_DAY:
      return autoSkyDayColor;
    case AUTO_SKY_SUNSET:
      return autoSkySunsetColor;
    case AUTO_SKY_NIGHT:
      return autoSkyNightColor;
    default:
      return autoSkyDayColor;
  }
}

uint16_t blendRgb565(uint16_t a, uint16_t b, int t, int span) {
  if (span <= 0) return b;
  t = clampVal(t, 0, span);
  int r = rgb565R8(a) + ((rgb565R8(b) - rgb565R8(a)) * t) / span;
  int g = rgb565G8(a) + ((rgb565G8(b) - rgb565G8(a)) * t) / span;
  int bl = rgb565B8(a) + ((rgb565B8(b) - rgb565B8(a)) * t) / span;
  return rgb565From888(r, g, bl);
}

uint16_t autoSkyColorForSecond(int secondOfDay) {
  static const int kSunriseSecond = 6 * 3600;
  static const int kDaySecond = 9 * 3600;
  static const int kSunsetSecond = 18 * 3600;
  static const int kNightSecond = 21 * 3600;
  static const int kDaySeconds = 24 * 3600;

  secondOfDay = clampVal(secondOfDay, 0, kDaySeconds - 1);
  if (secondOfDay < kSunriseSecond) {
    return blendRgb565(autoSkyNightColor, autoSkySunriseColor,
                       secondOfDay + kDaySeconds - kNightSecond,
                       kDaySeconds - kNightSecond + kSunriseSecond);
  }
  if (secondOfDay < kDaySecond) {
    return blendRgb565(autoSkySunriseColor, autoSkyDayColor,
                       secondOfDay - kSunriseSecond, kDaySecond - kSunriseSecond);
  }
  if (secondOfDay < kSunsetSecond) {
    return blendRgb565(autoSkyDayColor, autoSkySunsetColor,
                       secondOfDay - kDaySecond, kSunsetSecond - kDaySecond);
  }
  if (secondOfDay < kNightSecond) {
    return blendRgb565(autoSkySunsetColor, autoSkyNightColor,
                       secondOfDay - kSunsetSecond, kNightSecond - kSunsetSecond);
  }
  return blendRgb565(autoSkyNightColor, autoSkySunriseColor,
                     secondOfDay - kNightSecond, kDaySeconds - kNightSecond + kSunriseSecond);
}

uint16_t currentAutoSkyColor() {
  unsigned long now = millis();
  unsigned long secondsIntoMinute = (now >= clockLastMinuteMs) ? ((now - clockLastMinuteMs) / 1000UL) : 0UL;
  if (secondsIntoMinute > 59UL) secondsIntoMinute = 59UL;
  return autoSkyColorForSecond(clockHour * 3600 + clockMinute * 60 + (int)secondsIntoMinute);
}

uint16_t activeBackgroundGradientColor() {
  if (autoSkyEnabled) return autoSkyGradientColor;
  return backgroundRainbowEnabled ? backgroundRainbowColor : backgroundGradientColor;
}

int backgroundCycleIndex(BackgroundStyle style) {
  for (int i = 0; i < BACKGROUND_CYCLE_STYLE_COUNT; ++i) {
    if (kBackgroundCycleStyles[i] == style) return i;
  }
  return 1;  // Dithered
}

void cycleBackgroundStyle(int delta) {
  int next = backgroundCycleIndex(backgroundStyle) + delta;
  while (next < 0) next += BACKGROUND_CYCLE_STYLE_COUNT;
  while (next >= BACKGROUND_CYCLE_STYLE_COUNT) next -= BACKGROUND_CYCLE_STYLE_COUNT;
  backgroundStyle = kBackgroundCycleStyles[next];
  if (autoSkyEnabled && !backgroundUsesGradientColor()) {
    autoSkyEnabled = false;
    autoSkyPanelOpen = false;
    activeAutoSkyColorSlot = AUTO_SKY_SLOT_NONE;
  }
  invalidateBackgroundGradientCache();
  markSettingsDirty();
}

void setBackgroundGradientColor(uint16_t color) {
  backgroundGradientColor = color;
  backgroundRainbowEnabled = false;
  autoSkyEnabled = false;
  invalidateBackgroundGradientCache();
  applyAmbientLight();
  markSettingsDirty();
}

void setBackgroundRainbowEnabled(bool enabled) {
  if (backgroundRainbowEnabled == enabled) return;
  backgroundRainbowEnabled = enabled;
  if (enabled) {
    autoSkyEnabled = false;
    unsigned long now = aquariumNowMs != 0 ? aquariumNowMs : millis();
    backgroundRainbowColor = rainbowColorAtMs(now);
    lastBackgroundRainbowUpdateMs = now;
  }
  invalidateBackgroundGradientCache();
  applyAmbientLight();
  markSettingsDirty();
}

void setAutoSkyEnabled(bool enabled) {
  if (autoSkyEnabled == enabled) return;
  autoSkyEnabled = enabled;
  if (enabled) {
    backgroundRainbowEnabled = false;
    if (!backgroundUsesGradientColor()) backgroundStyle = BACKGROUND_STYLE_DITHERED;
    autoSkyGradientColor = currentAutoSkyColor();
  }
  invalidateBackgroundGradientCache();
  applyAmbientLight();
  markSettingsDirty();
}

void setAutoSkySlotColor(AutoSkySlot slot, uint16_t color) {
  switch (slot) {
    case AUTO_SKY_SUNRISE:
      autoSkySunriseColor = color;
      break;
    case AUTO_SKY_DAY:
      autoSkyDayColor = color;
      break;
    case AUTO_SKY_SUNSET:
      autoSkySunsetColor = color;
      break;
    case AUTO_SKY_NIGHT:
      autoSkyNightColor = color;
      break;
    default:
      return;
  }
  if (autoSkyEnabled) autoSkyGradientColor = currentAutoSkyColor();
  invalidateBackgroundGradientCache();
  applyAmbientLight();
  markSettingsDirty();
}

void serviceBackgroundRainbow(unsigned long now) {
  if (!backgroundRainbowEnabled) return;
  if (backgroundRainbowColor != 0 && now - lastBackgroundRainbowUpdateMs < BACKGROUND_RAINBOW_UPDATE_MS) return;

  uint16_t nextColor = rainbowColorAtMs(now);
  lastBackgroundRainbowUpdateMs = now;
  if (nextColor == backgroundRainbowColor) return;
  backgroundRainbowColor = nextColor;
  invalidateBackgroundGradientCache();
  applyAmbientLight();
}

void serviceAutoSky() {
  if (!autoSkyEnabled) return;
  uint16_t nextColor = currentAutoSkyColor();
  if (nextColor == autoSkyGradientColor) return;
  autoSkyGradientColor = nextColor;
  invalidateBackgroundGradientCache();
  applyAmbientLight();
}

uint16_t activeAmbientLightColor() {
  if (ambientLightLinkedToBackground) return activeBackgroundGradientColor();
  return ambientLightRainbowEnabled ? activeRainbowColor() : ambientLightColor;
}

bool lightScheduleControlsLcd() {
  return lightScheduleEnabled &&
         (lightScheduleDimmingMode == LIGHT_DIM_LCD || lightScheduleDimmingMode == LIGHT_DIM_BOTH);
}

bool lightScheduleControlsAmbient() {
  return lightScheduleEnabled &&
         (lightScheduleDimmingMode == LIGHT_DIM_AMBIENT || lightScheduleDimmingMode == LIGHT_DIM_BOTH);
}

int lightScheduleSecondOfDay(unsigned long now) {
  unsigned long secondsIntoMinute = (now >= clockLastMinuteMs) ? ((now - clockLastMinuteMs) / 1000UL) : 0UL;
  if (secondsIntoMinute > 59UL) secondsIntoMinute = 59UL;
  return clockHour * 3600 + clockMinute * 60 + (int)secondsIntoMinute;
}

int lightScheduleBaseScalePercent(unsigned long now) {
  if (!lightScheduleEnabled || lightScheduleDimmingMode == LIGHT_DIM_NONE) return 100;

  const int daySeconds = 86400;
  int nowSecond = lightScheduleSecondOfDay(now);
  int startSecond = clampVal(lightScheduleStartHour, 0, 23) * 3600;
  int endSecond = clampVal(lightScheduleEndHour, 0, 23) * 3600;
  if (startSecond == endSecond) return 100;

  int windowSeconds = endSecond - startSecond;
  if (windowSeconds <= 0) windowSeconds += daySeconds;

  int positionSeconds = nowSecond - startSecond;
  if (positionSeconds < 0) positionSeconds += daySeconds;

  int dimSeconds = clampVal(lightScheduleDimMinutes, 1, 60) * 60;
  if (positionSeconds >= windowSeconds) {
    int secondsUntilStart = startSecond - nowSecond;
    if (secondsUntilStart < 0) secondsUntilStart += daySeconds;
    if (secondsUntilStart >= dimSeconds) return 0;
    return clampVal(((dimSeconds - secondsUntilStart) * 100) / dimSeconds, 0, 100);
  }

  int scale = 100;
  int secondsUntilEnd = windowSeconds - positionSeconds;
  if (secondsUntilEnd < dimSeconds) {
    scale = min(scale, (secondsUntilEnd * 100) / dimSeconds);
  }
  return clampVal(scale, 0, 100);
}

int lightScheduleWakeScalePercent(unsigned long now) {
  if (lightScheduleWakeUntilMs == 0 || (long)(now - lightScheduleWakeUntilMs) >= 0) {
    lightScheduleWakeUntilMs = 0;
    return 0;
  }
  unsigned long remainingMs = lightScheduleWakeUntilMs - now;
  if (remainingMs > LIGHT_SCHEDULE_TOUCH_WAKE_MS) remainingMs = LIGHT_SCHEDULE_TOUCH_WAKE_MS;
  return clampVal((int)((remainingMs * 100UL) / LIGHT_SCHEDULE_TOUCH_WAKE_MS), 0, 100);
}

int lightScheduleScalePercent(unsigned long now) {
  return max(lightScheduleBaseScalePercent(now), lightScheduleWakeScalePercent(now));
}

bool lightScheduleLcdUiGuardActive() {
  return backlightPanelOpen || lightColorModePanelOpen || lightSchedulePanelOpen || ambientColorPanelOpen;
}

int scheduledLcdBrightness(unsigned long now) {
  int brightness = clampVal(lcdBacklightBrightness, MIN_LCD_BACKLIGHT_BRIGHTNESS, MAX_LCD_BACKLIGHT_BRIGHTNESS);
  if (!lightScheduleControlsLcd()) return brightness;
  int scheduledBrightness = (brightness * lightScheduleScalePercent(now)) / 100;
  if (lightScheduleLcdUiGuardActive()) {
    scheduledBrightness = max(scheduledBrightness, LIGHT_SCHEDULE_UI_MIN_LCD_BRIGHTNESS);
  }
  return clampVal(scheduledBrightness, 0, MAX_LCD_BACKLIGHT_BRIGHTNESS);
}

int scheduledAmbientBrightness(unsigned long now) {
  int brightness = clampVal(ambientLightBrightness, MIN_AMBIENT_BRIGHTNESS, MAX_AMBIENT_BRIGHTNESS);
  if (!lightScheduleControlsAmbient()) return brightness;
  return clampVal((brightness * lightScheduleScalePercent(now)) / 100, 0, MAX_AMBIENT_BRIGHTNESS);
}

void writePwmPin(int pin, bool pwmReady, int duty, bool activeLow) {
  if (pin < 0) return;
  duty = clampVal(duty, 0, 255);
  int writeDuty = activeLow ? (255 - duty) : duty;
  if (pwmReady) {
    cyberfishLedcWrite((uint8_t)pin, writeDuty);
  } else {
    pinMode(pin, OUTPUT);
    bool on = duty > 0;
    digitalWrite(pin, activeLow ? (on ? LOW : HIGH) : (on ? HIGH : LOW));
  }
}

void applyLcdBacklight() {
  lcdBacklightBrightness = clampVal(lcdBacklightBrightness, MIN_LCD_BACKLIGHT_BRIGHTNESS, MAX_LCD_BACKLIGHT_BRIGHTNESS);
  int duty = (scheduledLcdBrightness(millis()) * 255) / 100;
  writePwmPin(TFT_BACKLIGHT_PIN, lcdBacklightPwmReady, duty, false);
}

void applyAmbientLight() {
  ambientLightBrightness = clampVal(ambientLightBrightness, MIN_AMBIENT_BRIGHTNESS, MAX_AMBIENT_BRIGHTNESS);
  uint16_t color = activeAmbientLightColor();
  int scale = ambientLightEnabled ? scheduledAmbientBrightness(millis()) : 0;
  int r = (rgb565R8(color) * scale) / 100;
  int g = (rgb565G8(color) * scale) / 100;
  int b = (rgb565B8(color) * scale) / 100;
  writePwmPin(AMBIENT_LED_RED_PIN, ambientRedPwmReady, r, AMBIENT_LED_ACTIVE_LOW);
  writePwmPin(AMBIENT_LED_GREEN_PIN, ambientGreenPwmReady, g, AMBIENT_LED_ACTIVE_LOW);
  writePwmPin(AMBIENT_LED_BLUE_PIN, ambientBluePwmReady, b, AMBIENT_LED_ACTIVE_LOW);
}

void applyLightingOutputs() {
  applyLcdBacklight();
  applyAmbientLight();
}

bool wakeLightScheduleFromTouch(unsigned long now) {
  if (!lightScheduleEnabled || lightScheduleDimmingMode == LIGHT_DIM_NONE) return false;

  int baseScale = lightScheduleBaseScalePercent(now);
  if (baseScale >= 100) return false;

  bool wakeAlreadyActive = lightScheduleWakeUntilMs != 0 && (long)(now - lightScheduleWakeUntilMs) < 0;
  lightScheduleWakeUntilMs = now + LIGHT_SCHEDULE_TOUCH_WAKE_MS;
  applyLightingOutputs();

  // If the LCD is fully off, make the first tap only wake the tank so hidden
  // controls do not fire blindly under the user's finger. Once awake, touches
  // pass through normally while extending the one-minute wake window.
  return !wakeAlreadyActive && baseScale <= 0 && lightScheduleControlsLcd();
}

bool attachLightingPin(int pin, bool activeLow) {
  if (pin < 0) return false;
  pinMode(pin, OUTPUT);
  digitalWrite(pin, activeLow ? HIGH : LOW);
  return cyberfishLedcAttach((uint8_t)pin, BACKLIGHT_PWM_FREQ, BACKLIGHT_PWM_BITS);
}

void initLightingHardware() {
  lcdBacklightPwmReady = attachLightingPin(TFT_BACKLIGHT_PIN, false);
  ambientRedPwmReady = attachLightingPin(AMBIENT_LED_RED_PIN, AMBIENT_LED_ACTIVE_LOW);
  ambientGreenPwmReady = attachLightingPin(AMBIENT_LED_GREEN_PIN, AMBIENT_LED_ACTIVE_LOW);
  ambientBluePwmReady = attachLightingPin(AMBIENT_LED_BLUE_PIN, AMBIENT_LED_ACTIVE_LOW);
  applyLightingOutputs();
}

void setAmbientLightColor(uint16_t color) {
  ambientLightColor = color;
  ambientLightLinkedToBackground = false;
  ambientLightRainbowEnabled = false;
  applyAmbientLight();
  markSettingsDirty();
}

void setAmbientLightRainbowEnabled(bool enabled) {
  ambientLightRainbowEnabled = enabled;
  ambientLightLinkedToBackground = false;
  applyAmbientLight();
  markSettingsDirty();
}

void setAmbientLightEnabled(bool enabled) {
  ambientLightEnabled = enabled;
  applyAmbientLight();
  markSettingsDirty();
}

void adjustLcdBacklightBrightness(int delta) {
  lcdBacklightBrightness = clampVal(lcdBacklightBrightness + delta, MIN_LCD_BACKLIGHT_BRIGHTNESS,
                                    MAX_LCD_BACKLIGHT_BRIGHTNESS);
  applyLcdBacklight();
  markSettingsDirty();
}

void adjustAmbientLightBrightness(int delta) {
  ambientLightBrightness = clampVal(ambientLightBrightness + delta, MIN_AMBIENT_BRIGHTNESS, MAX_AMBIENT_BRIGHTNESS);
  applyAmbientLight();
  markSettingsDirty();
}

void setAmbientLightLinkedToBackground(bool linked) {
  ambientLightLinkedToBackground = linked;
  applyAmbientLight();
  markSettingsDirty();
}

LightScheduleDimmingMode normalizeLightScheduleDimmingMode(int mode) {
  if (mode >= 0 && mode < LIGHT_DIM_COUNT) return (LightScheduleDimmingMode)mode;
  return DEFAULT_LIGHT_SCHEDULE_DIM_MODE;
}

const char* lightScheduleDimmingName() {
  switch (lightScheduleDimmingMode) {
    case LIGHT_DIM_LCD:
      return "LCD";
    case LIGHT_DIM_AMBIENT:
      return "Ambient";
    case LIGHT_DIM_BOTH:
      return "Both";
    case LIGHT_DIM_NONE:
    default:
      return "None";
  }
}

int normalizeLightScheduleDimMinutes(int value) {
  int best = LIGHT_SCHEDULE_DIM_OPTIONS[0];
  int bestDiff = abs(value - best);
  for (int i = 1; i < LIGHT_SCHEDULE_DIM_OPTION_COUNT; ++i) {
    int diff = abs(value - LIGHT_SCHEDULE_DIM_OPTIONS[i]);
    if (diff < bestDiff) {
      best = LIGHT_SCHEDULE_DIM_OPTIONS[i];
      bestDiff = diff;
    }
  }
  return best;
}

void sanitizeLightingSettings() {
  lcdBacklightBrightness = clampVal(lcdBacklightBrightness, MIN_LCD_BACKLIGHT_BRIGHTNESS, MAX_LCD_BACKLIGHT_BRIGHTNESS);
  ambientLightBrightness = clampVal(ambientLightBrightness, MIN_AMBIENT_BRIGHTNESS, MAX_AMBIENT_BRIGHTNESS);
  lightScheduleStartHour = clampVal(lightScheduleStartHour, 0, 23);
  lightScheduleEndHour = clampVal(lightScheduleEndHour, 0, 23);
  lightScheduleDimMinutes = normalizeLightScheduleDimMinutes(lightScheduleDimMinutes);
  lightScheduleDimmingMode = normalizeLightScheduleDimmingMode((int)lightScheduleDimmingMode);
}

void keepLightScheduleLcdAwakeIfNeeded(unsigned long now) {
  if (!lightScheduleControlsLcd()) return;
  if (lightScheduleBaseScalePercent(now) < 100) {
    lightScheduleWakeUntilMs = now + LIGHT_SCHEDULE_TOUCH_WAKE_MS;
  }
}

void setLightScheduleEnabled(bool enabled) {
  lightScheduleEnabled = enabled;
  keepLightScheduleLcdAwakeIfNeeded(millis());
  applyLightingOutputs();
  markSettingsDirty();
}

void adjustLightScheduleHour(int& hour, int delta) {
  hour += delta;
  while (hour < 0) hour += 24;
  while (hour > 23) hour -= 24;
  keepLightScheduleLcdAwakeIfNeeded(millis());
  applyLightingOutputs();
  markSettingsDirty();
}

void cycleLightScheduleDimMinutes(int delta) {
  int current = normalizeLightScheduleDimMinutes(lightScheduleDimMinutes);
  int index = 0;
  for (int i = 0; i < LIGHT_SCHEDULE_DIM_OPTION_COUNT; ++i) {
    if (LIGHT_SCHEDULE_DIM_OPTIONS[i] == current) {
      index = i;
      break;
    }
  }

  index += delta;
  if (index < 0) index = LIGHT_SCHEDULE_DIM_OPTION_COUNT - 1;
  if (index >= LIGHT_SCHEDULE_DIM_OPTION_COUNT) index = 0;
  lightScheduleDimMinutes = LIGHT_SCHEDULE_DIM_OPTIONS[index];
  keepLightScheduleLcdAwakeIfNeeded(millis());
  applyLightingOutputs();
  markSettingsDirty();
}

void cycleLightScheduleDimmingMode(int delta) {
  int mode = (int)normalizeLightScheduleDimmingMode((int)lightScheduleDimmingMode) + delta;
  while (mode < 0) mode += LIGHT_DIM_COUNT;
  while (mode >= LIGHT_DIM_COUNT) mode -= LIGHT_DIM_COUNT;
  lightScheduleDimmingMode = (LightScheduleDimmingMode)mode;
  keepLightScheduleLcdAwakeIfNeeded(millis());
  applyLightingOutputs();
  markSettingsDirty();
}

void serviceLightSchedule(unsigned long now) {
  if (now - lastLightScheduleServiceMs < LIGHT_SCHEDULE_SERVICE_MS) return;
  lastLightScheduleServiceMs = now;
  applyLightingOutputs();
}

BackgroundStyle normalizeBackgroundStyle(uint8_t savedStyle) {
  if (savedStyle < BACKGROUND_STYLE_COUNT) return (BackgroundStyle)savedStyle;
  return DEFAULT_BACKGROUND_STYLE;
}

BackgroundStyle legacyBackgroundStyle(uint8_t savedMode, uint8_t savedVersion) {
  // v1.96 and older saved colour-specific background IDs. Migrate those into
  // the new style+colour model without surprising existing installs.
  if (savedVersion < 4) {
    switch (savedMode) {
      case 0:
        return BACKGROUND_STYLE_BLACK;
      case 7:
        return BACKGROUND_STYLE_SMOOTH;
      case 9:
        return BACKGROUND_STYLE_DITHERED;
      case 10:
        return BACKGROUND_STYLE_FLOWERS;
      default:
        return BACKGROUND_STYLE_DITHERED;
    }
  }

  switch (savedMode) {
    case 0:
      return BACKGROUND_STYLE_BLACK;
    case 1:
      return BACKGROUND_STYLE_DITHERED;
    case 2:
      return BACKGROUND_STYLE_SMOOTH;
    case 3:
      return BACKGROUND_STYLE_DITHERED;
    case 4:
      return BACKGROUND_STYLE_FLOWERS;
    default:
      return BACKGROUND_STYLE_DITHERED;
  }
}

uint16_t legacyBackgroundColor(uint8_t savedMode, uint8_t savedVersion) {
  if ((savedVersion < 4 && savedMode == 9) || (savedVersion >= 4 && savedMode == 3)) {
    return DEFAULT_BACKGROUND_PURPLE_COLOR;
  }
  return DEFAULT_BACKGROUND_GRADIENT_COLOR;
}

int color5To8(int v5) { return (v5 << 3) | (v5 >> 2); }
int color6To8(int v6) { return (v6 << 2) | (v6 >> 4); }

int gradientNoiseThreshold(int x, int y) {
  uint32_t h = (uint32_t)x * 374761393UL + (uint32_t)y * 668265263UL + 0x9E3779B9UL;
  h = (h ^ (h >> 13)) * 1274126177UL;
  h ^= (h >> 16);
  return (int)(h & 0xFF);
}

int gradientBayerThreshold(int x, int y, int scale) {
  static const uint8_t kBayer8x8[64] = {
      0, 48, 12, 60, 3, 51, 15, 63,
      32, 16, 44, 28, 35, 19, 47, 31,
      8, 56, 4, 52, 11, 59, 7, 55,
      40, 24, 36, 20, 43, 27, 39, 23,
      2, 50, 14, 62, 1, 49, 13, 61,
      34, 18, 46, 30, 33, 17, 45, 29,
      10, 58, 6, 54, 9, 57, 5, 53,
      42, 26, 38, 22, 41, 25, 37, 21};
  int sx = x / max(1, scale);
  int sy = y / max(1, scale);
  return kBayer8x8[(sy & 7) * 8 + (sx & 7)] << 2;
}

enum GradientDitherPattern {
  GRADIENT_DITHER_ORDERED,
  GRADIENT_DITHER_CHECKER,
  GRADIENT_DITHER_CHECKER_LOCKED,
  GRADIENT_DITHER_NOISE,
  GRADIENT_DITHER_NONE
};

static const uint8_t kGradientStops[] = {0, 18, 42, 74, 112, 156, 204, 232, 255};
static const uint8_t kGradientBrightness[] = {255, 228, 198, 164, 126, 90, 58, 30, 0};
static constexpr int kGradientStopCount = sizeof(kGradientStops) / sizeof(kGradientStops[0]);
static uint16_t activeGradientColors[kGradientStopCount];

int gradientDitherThreshold(int x, int y, int pattern, int scale) {
  switch (pattern) {
    case GRADIENT_DITHER_ORDERED:
      return gradientBayerThreshold(x, y, scale);
    case GRADIENT_DITHER_CHECKER:
    case GRADIENT_DITHER_CHECKER_LOCKED:
      return (((x / max(1, scale)) + (y / max(1, scale))) & 1) ? 224 : 32;
    case GRADIENT_DITHER_NOISE:
      return gradientNoiseThreshold(x, y);
    default:
      return 128;
  }
}

void gradientRgbAtT(const uint16_t* colors, const uint8_t* stops, int count, int t255, int& r8, int& g8, int& b8) {
  if (count <= 0) {
    r8 = g8 = b8 = 0;
    return;
  }
  if (t255 <= stops[0]) {
    r8 = color5To8((colors[0] >> 11) & 0x1F);
    g8 = color6To8((colors[0] >> 5) & 0x3F);
    b8 = color5To8(colors[0] & 0x1F);
    return;
  }
  if (t255 >= stops[count - 1]) {
    r8 = color5To8((colors[count - 1] >> 11) & 0x1F);
    g8 = color6To8((colors[count - 1] >> 5) & 0x3F);
    b8 = color5To8(colors[count - 1] & 0x1F);
    return;
  }

  for (int i = 1; i < count; ++i) {
    if (t255 <= stops[i]) {
      int t0 = stops[i - 1];
      int t1 = stops[i];
      int seg = t1 - t0;
      int blend = (seg > 0) ? ((t255 - t0) * 255) / seg : 255;
      int inv = 255 - blend;
      int c0r = color5To8((colors[i - 1] >> 11) & 0x1F);
      int c0g = color6To8((colors[i - 1] >> 5) & 0x3F);
      int c0b = color5To8(colors[i - 1] & 0x1F);
      int c1r = color5To8((colors[i] >> 11) & 0x1F);
      int c1g = color6To8((colors[i] >> 5) & 0x3F);
      int c1b = color5To8(colors[i] & 0x1F);
      r8 = (c0r * inv + c1r * blend) / 255;
      g8 = (c0g * inv + c1g * blend) / 255;
      b8 = (c0b * inv + c1b * blend) / 255;
      return;
    }
  }
}

uint16_t rgb565From888(int r8, int g8, int b8) {
  return RGB565((uint8_t)clampVal(r8, 0, 255), (uint8_t)clampVal(g8, 0, 255), (uint8_t)clampVal(b8, 0, 255));
}

void buildGradientColorsFromTop(uint16_t topColor, uint16_t* colorsOut, int count) {
  int rTop = color5To8((topColor >> 11) & 0x1F);
  int gTop = color6To8((topColor >> 5) & 0x3F);
  int bTop = color5To8(topColor & 0x1F);
  int brightnessCount = sizeof(kGradientBrightness) / sizeof(kGradientBrightness[0]);
  for (int i = 0; i < count; ++i) {
    int brightness = (i < brightnessCount) ? kGradientBrightness[i] : 0;
    colorsOut[i] = rgb565From888((rTop * brightness) / 255, (gTop * brightness) / 255,
                                 (bTop * brightness) / 255);
  }
  if (count > 0) colorsOut[count - 1] = BG_COLOR;
}

uint16_t swap565(uint16_t color) {
  return (uint16_t)((color << 8) | (color >> 8));
}

void applyRenderViewport(TFT_eSprite& s) {
  if (stripRenderActive) {
    s.setViewport(0, -stripRenderY, SCREEN_W, SCREEN_H, true);
  } else {
    s.resetViewport();
  }
}

void clearRenderSurface(TFT_eSprite& s) {
  if (!stripRenderActive) {
    s.fillSprite(BG_COLOR);
    return;
  }

  s.resetViewport();
  s.fillSprite(BG_COLOR);
  applyRenderViewport(s);
}

void drawVerticalGradientStops(TFT_eSprite& s, const uint16_t* colors, const uint8_t* stops, int stopCount, int gradientHeight,
                               int ditherPattern, int ditherScale, int ditherAmplitude) {
  int drawH = clampVal(gradientHeight, 2, SCREEN_H);
  int yMax = drawH - 1;
  int cellSize = max(1, ditherScale);
  bool lockToDitherCells = (ditherPattern == GRADIENT_DITHER_CHECKER_LOCKED);
  for (int y = 0; y < drawH; ++y) {
    int sampleY = lockToDitherCells ? ((y / cellSize) * cellSize) : y;
    int baseT255 = (sampleY * 255) / yMax;

    for (int x = 0; x < SCREEN_W; ++x) {
      int threshold = gradientDitherThreshold(x, y, ditherPattern, ditherScale) - 128;
      int sampleT255 = clampVal(baseT255 + (threshold * ditherAmplitude) / 128, 0, 255);
      int r8, g8, b8;
      gradientRgbAtT(colors, stops, stopCount, sampleT255, r8, g8, b8);
      s.drawPixel(x, y, rgb565From888(r8, g8, b8));
    }
  }
}

void buildGradientBandCache(const uint16_t* colors, const uint8_t* stops, int stopCount, int ditherPattern, int ditherScale,
                            int ditherAmplitude) {
  if (gradientBandCache == nullptr) return;

  int cellSize = max(1, ditherScale);
  bool lockToDitherCells = (ditherPattern == GRADIENT_DITHER_CHECKER_LOCKED);
  for (int y = 0; y < BACKGROUND_GRADIENT_H; ++y) {
    int sampleY = lockToDitherCells ? ((y / cellSize) * cellSize) : y;
    int baseT255 = (sampleY * 255) / (BACKGROUND_GRADIENT_H - 1);
    for (int x = 0; x < SCREEN_W; ++x) {
      int threshold = gradientDitherThreshold(x, y, ditherPattern, ditherScale) - 128;
      int sampleT255 = clampVal(baseT255 + (threshold * ditherAmplitude) / 128, 0, 255);
      int r8, g8, b8;
      gradientRgbAtT(colors, stops, stopCount, sampleT255, r8, g8, b8);
      gradientBandCache[y * SCREEN_W + x] = swap565(rgb565From888(r8, g8, b8));
    }
  }
}

void drawTopGradientBackground(TFT_eSprite& s, uint16_t topColor, int ditherPattern, int ditherScale, int ditherAmplitude) {
  clearRenderSurface(s);
  buildGradientColorsFromTop(topColor, activeGradientColors, kGradientStopCount);
  drawVerticalGradientStops(s, activeGradientColors, kGradientStops, kGradientStopCount, BACKGROUND_GRADIENT_H, ditherPattern, ditherScale,
                            ditherAmplitude);
}

void drawCachedTopGradientBackground(TFT_eSprite& s, BackgroundStyle style, uint16_t topColor, int ditherPattern,
                                     int ditherScale, int ditherAmplitude) {
  if (gradientBandCache == nullptr) {
    drawTopGradientBackground(s, topColor, ditherPattern, ditherScale, ditherAmplitude);
    return;
  }

  if (stripRenderActive && stripRenderY >= BACKGROUND_GRADIENT_H) {
    clearRenderSurface(s);
    return;
  }

  if (gradientBandCacheStyle != style || gradientBandCacheColor != topColor) {
    buildGradientColorsFromTop(topColor, activeGradientColors, kGradientStopCount);
    buildGradientBandCache(activeGradientColors, kGradientStops, kGradientStopCount, ditherPattern, ditherScale, ditherAmplitude);
    gradientBandCacheStyle = style;
    gradientBandCacheColor = topColor;
  }
  clearRenderSurface(s);
  s.pushImage(0, 0, SCREEN_W, BACKGROUND_GRADIENT_H, gradientBandCache);
}

void allocateGradientBandCache() {
  size_t pixelCount = (size_t)SCREEN_W * (size_t)BACKGROUND_GRADIENT_H;
  gradientBandCache = (uint16_t*)malloc(pixelCount * sizeof(uint16_t));
  invalidateBackgroundGradientCache();
}

bool createMainCanvas(int colorDepth, int renderHeight) {
  canvas.setColorDepth(colorDepth);
  if (canvas.createSprite(SCREEN_W, renderHeight) == nullptr) return false;

  mainCanvasActualColorDepth = colorDepth;
  mainCanvasRenderHeight = renderHeight;
  return true;
}

bool allocateMainCanvas() {
  if (createMainCanvas(MAIN_SPRITE_COLOR_DEPTH, MAIN_RENDER_SURFACE_H)) return true;

  static const int kStripHeights[] = {
      STRIP_RENDER_SURFACE_H_1,
      STRIP_RENDER_SURFACE_H_2,
      STRIP_RENDER_SURFACE_H_3,
      STRIP_RENDER_SURFACE_H_4,
      STRIP_RENDER_SURFACE_H_5,
  };
  for (int i = 0; i < (int)(sizeof(kStripHeights) / sizeof(kStripHeights[0])); ++i) {
    int h = clampVal(kStripHeights[i], 1, SCREEN_H);
    if (h >= SCREEN_H) continue;
    if (createMainCanvas(MAIN_SPRITE_COLOR_DEPTH, h)) return true;
  }

  if (createMainCanvas(8, MAIN_RENDER_SURFACE_H)) return true;

  mainCanvasActualColorDepth = 0;
  mainCanvasRenderHeight = 0;
  return false;
}

struct PixelFlowerSpec {
  int cx;
  int cy;
  int radius;
  float rotation;
  uint16_t color;
};

struct PixelFlowerPoint {
  int16_t x;
  int16_t y;
};

static const PixelFlowerSpec kDefaultPixelFlowers[] = {
    {70, 70, 58, 6.28318f, RGB565(0, 26, 76)},
    {248, 72, 58, 6.82318f, RGB565(0, 22, 66)},
    {202, 156, 28, 3.14159f, RGB565(116, 108, 18)},
};
static PixelFlowerSpec pixelFlowers[sizeof(kDefaultPixelFlowers) / sizeof(kDefaultPixelFlowers[0])];
static constexpr int kPixelFlowerCount = sizeof(pixelFlowers) / sizeof(pixelFlowers[0]);
static const int PIXEL_FLOWER_SEGMENTS = 80;
static PixelFlowerPoint pixelFlowerPoints[kPixelFlowerCount][PIXEL_FLOWER_SEGMENTS + 1];
static bool pixelFlowerGeometryDirty = true;

void savePersistentState() {
  prefs.begin("cyberfish", false);
  prefs.putUChar("ver", 16);
  prefs.putUChar("nglow", (uint8_t)neonGlowMode);
  prefs.putInt("fish", fishTargetCount);
  prefs.putInt("bubbles", bubbleTargetCount);
  prefs.putInt("sun_freq", sunfishFrequency);
  prefs.putInt("seah_freq", seahorseFrequency);
  prefs.putInt("auto_feed", autoFeedFrequency);
  prefs.putInt("snail_fr", snailFrequency);
  prefs.putInt("jelly_fr", jellyfishFrequency);
  prefs.putULong("cth_pel", cthulhuFeedPelletCount);
  prefs.putFloat("sway", seaweedSwaySpeed);
  prefs.putFloat("sea_len", seaweedLength);
  prefs.putFloat("sea_rand", seaweedLengthRandomness);
  prefs.putUChar("bg_style", (uint8_t)backgroundStyle);
  prefs.putUShort("bg_color", backgroundGradientColor);
  prefs.putBool("bg_rain", backgroundRainbowEnabled);
  prefs.putBool("sky_on", autoSkyEnabled);
  prefs.putUShort("sky_sr", autoSkySunriseColor);
  prefs.putUShort("sky_day", autoSkyDayColor);
  prefs.putUShort("sky_ss", autoSkySunsetColor);
  prefs.putUShort("sky_nt", autoSkyNightColor);
  prefs.putBool("disp_flip", displayFlip180);
  prefs.putUChar("lang", uiLang);
  prefs.putInt("lcd_brite", lcdBacklightBrightness);
  prefs.putBool("amb_on", ambientLightEnabled);
  prefs.putInt("amb_brite", ambientLightBrightness);
  prefs.putBool("amb_bg", ambientLightLinkedToBackground);
  prefs.putUShort("amb_color", ambientLightColor);
  prefs.putBool("amb_rain", ambientLightRainbowEnabled);
  prefs.putBool("ls_on", lightScheduleEnabled);
  prefs.putUChar("ls_start", (uint8_t)lightScheduleStartHour);
  prefs.putUChar("ls_end", (uint8_t)lightScheduleEndHour);
  prefs.putUChar("ls_dim", (uint8_t)lightScheduleDimMinutes);
  prefs.putUChar("ls_mode", (uint8_t)lightScheduleDimmingMode);
  prefs.putBool("clock_on", clockVisible);
  prefs.putBool("clock_24h", clockUse24Hour);
  prefs.putBool("clock_net", clockUseInternetTime);
  prefs.putUChar("clk_style", (uint8_t)clockDisplayStyle);
  prefs.putUChar("clk_pos", (uint8_t)clockSmallPosition);
  prefs.putUChar("clk_font", (uint8_t)asciiClockFontIndex);
  prefs.putBool("clk_flip", clockFlipHorizontal);
  prefs.putUShort("clk_s_col", clockSmallTextColor);
  prefs.putUShort("clk_a_col", clockAsciiTextColor);
  prefs.putBool("clk_s_rn", clockSmallRainbowEnabled);
  prefs.putBool("clk_a_rn", clockAsciiRainbowEnabled);
  prefs.putInt("tz_idx", timezoneIndex);
  prefs.putInt("clk_year", clockYear);
  prefs.putInt("clk_month", clockMonth);
  prefs.putInt("clk_day", clockDay);
  prefs.putInt("clk_hour", clockHour);
  prefs.putInt("clk_min", clockMinute);
  prefs.putBool("wifi_on", wifiEnabled);
  prefs.putString("wifi_ssid", wifiSsid);
  prefs.putString("wifi_pass", wifiPass);
  prefs.putBytes("flowers", pixelFlowers, sizeof(pixelFlowers));
  prefs.end();
  settingsDirty = false;
  lastSettingsSaveMs = millis();
}

void loadPersistentState() {
  memcpy(pixelFlowers, kDefaultPixelFlowers, sizeof(pixelFlowers));
  wifiSsid[0] = '\0';
  wifiPass[0] = '\0';

  prefs.begin("cyberfish", true);
  uint8_t version = prefs.getUChar("ver", 0);
  bool migratedSpawnDefaults = false;
  if (version != 0) {
    fishTargetCount = (version >= 16) ? prefs.getInt("fish", DEFAULT_FISH) : DEFAULT_FISH;
    bubbleTargetCount = prefs.getInt("bubbles", DEFAULT_BUBBLES);
    if (prefs.isKey("sun_freq")) sunfishFrequency = prefs.getInt("sun_freq", DEFAULT_SUNFISH_FREQUENCY);
    else sunfishFrequency = prefs.getInt("oct_freq", DEFAULT_SUNFISH_FREQUENCY);
    seahorseFrequency = prefs.getInt("seah_freq", DEFAULT_SEAHORSE_FREQUENCY);
    autoFeedFrequency = prefs.getInt("auto_feed", DEFAULT_AUTO_FEED_FREQUENCY);
    snailFrequency = prefs.getInt("snail_fr", DEFAULT_SNAIL_FREQUENCY);
    jellyfishFrequency = prefs.getInt("jelly_fr", DEFAULT_JELLYFISH_FREQUENCY);
    cthulhuFeedPelletCount = prefs.getULong("cth_pel", 0UL);
    if (version < 2 && seahorseFrequency == 2) {
      seahorseFrequency = DEFAULT_SEAHORSE_FREQUENCY;
    }
    if (version < 8) {
      if (sunfishFrequency == 1) {
        sunfishFrequency = DEFAULT_SUNFISH_FREQUENCY;
        migratedSpawnDefaults = true;
      }
      if (seahorseFrequency == 1) {
        seahorseFrequency = DEFAULT_SEAHORSE_FREQUENCY;
        migratedSpawnDefaults = true;
      }
    }
    seaweedSwaySpeed = prefs.getFloat("sway", DEFAULT_SWAY);
    seaweedLength = prefs.getFloat("sea_len", DEFAULT_SEAWEED_LENGTH);
    seaweedLengthRandomness = prefs.getFloat("sea_rand", DEFAULT_SEAWEED_LENGTH_RANDOMNESS);
    if (version >= 5) {
      backgroundStyle = normalizeBackgroundStyle(prefs.getUChar("bg_style", (uint8_t)DEFAULT_BACKGROUND_STYLE));
      backgroundGradientColor = prefs.getUShort("bg_color", DEFAULT_BACKGROUND_GRADIENT_COLOR);
      backgroundRainbowEnabled = prefs.getBool("bg_rain", false);
      autoSkyEnabled = prefs.getBool("sky_on", false);
      autoSkySunriseColor = prefs.getUShort("sky_sr", DEFAULT_AUTO_SKY_SUNRISE_COLOR);
      autoSkyDayColor = prefs.getUShort("sky_day", DEFAULT_AUTO_SKY_DAY_COLOR);
      autoSkySunsetColor = prefs.getUShort("sky_ss", DEFAULT_AUTO_SKY_SUNSET_COLOR);
      autoSkyNightColor = prefs.getUShort("sky_nt", DEFAULT_AUTO_SKY_NIGHT_COLOR);
    } else {
      uint8_t savedMode = prefs.getUChar("bg_mode", 1);
      backgroundStyle = legacyBackgroundStyle(savedMode, version);
      backgroundGradientColor = legacyBackgroundColor(savedMode, version);
      backgroundRainbowEnabled = false;
      autoSkyEnabled = false;
    }
    neonGlowMode = clampVal((int)prefs.getUChar("nglow", neon::kGlowFull), (int)neon::kGlowOff, (int)neon::kGlowFull);
    displayFlip180 = prefs.getBool("disp_flip", false);
    uiLang = prefs.getUChar("lang", 0);
    lcdBacklightBrightness = prefs.getInt("lcd_brite", DEFAULT_LCD_BACKLIGHT_BRIGHTNESS);
    ambientLightEnabled = prefs.getBool("amb_on", false);
    ambientLightBrightness = prefs.getInt("amb_brite", DEFAULT_AMBIENT_BRIGHTNESS);
    ambientLightLinkedToBackground = prefs.getBool("amb_bg", true);
    ambientLightColor = prefs.getUShort("amb_color", DEFAULT_BACKGROUND_GRADIENT_COLOR);
    ambientLightRainbowEnabled = prefs.getBool("amb_rain", false);
    lightScheduleEnabled = prefs.getBool("ls_on", DEFAULT_LIGHT_SCHEDULE_ENABLED);
    lightScheduleStartHour = prefs.getUChar("ls_start", DEFAULT_LIGHT_SCHEDULE_START_HOUR);
    lightScheduleEndHour = prefs.getUChar("ls_end", DEFAULT_LIGHT_SCHEDULE_END_HOUR);
    lightScheduleDimMinutes = prefs.getUChar("ls_dim", DEFAULT_LIGHT_SCHEDULE_DIM_MINUTES);
    lightScheduleDimmingMode = (LightScheduleDimmingMode)prefs.getUChar("ls_mode", DEFAULT_LIGHT_SCHEDULE_DIM_MODE);
    clockVisible = prefs.getBool("clock_on", false);
    clockUse24Hour = prefs.getBool("clock_24h", false);
    clockUseInternetTime = prefs.getBool("clock_net", false);
    clockDisplayStyle = (ClockDisplayStyle)prefs.getUChar("clk_style", (uint8_t)CLOCK_STYLE_SMALL_TEXT);
    clockSmallPosition = (ClockSmallPosition)prefs.getUChar("clk_pos", (uint8_t)CLOCK_SMALL_TOP);
    asciiClockFontIndex = prefs.getUChar("clk_font", DEFAULT_ASCII_CLOCK_FONT_INDEX);
    clockFlipHorizontal = prefs.getBool("clk_flip", false);
    clockSmallTextColor = prefs.getUShort("clk_s_col", DEFAULT_SMALL_CLOCK_COLOR);
    clockAsciiTextColor = prefs.getUShort("clk_a_col", DEFAULT_ASCII_CLOCK_COLOR);
    clockSmallRainbowEnabled = prefs.getBool("clk_s_rn", false);
    clockAsciiRainbowEnabled = prefs.getBool("clk_a_rn", false);
    timezoneIndex = prefs.getInt("tz_idx", DEFAULT_TIMEZONE_INDEX);
    clockYear = prefs.getInt("clk_year", DEFAULT_CLOCK_YEAR);
    clockMonth = prefs.getInt("clk_month", DEFAULT_CLOCK_MONTH);
    clockDay = prefs.getInt("clk_day", DEFAULT_CLOCK_DAY);
    clockHour = prefs.getInt("clk_hour", DEFAULT_CLOCK_HOUR);
    clockMinute = prefs.getInt("clk_min", DEFAULT_CLOCK_MINUTE);
    wifiEnabled = prefs.getBool("wifi_on", false);
    prefs.getString("wifi_ssid", wifiSsid, sizeof(wifiSsid));
    prefs.getString("wifi_pass", wifiPass, sizeof(wifiPass));
    size_t flowerBytes = prefs.getBytesLength("flowers");
    if (flowerBytes == sizeof(pixelFlowers)) {
      prefs.getBytes("flowers", pixelFlowers, sizeof(pixelFlowers));
    }
  }
  prefs.end();

  fishTargetCount = clampVal(fishTargetCount, MIN_FISH, MAX_FISH);
  bubbleTargetCount = clampVal(bubbleTargetCount, MIN_BUBBLES, MAX_BUBBLES);
  sunfishFrequency = normalizeSunfishFrequency(sunfishFrequency);
  seahorseFrequency = normalizeSeahorseFrequency(seahorseFrequency);
  autoFeedFrequency = normalizeAutoFeedFrequency(autoFeedFrequency);
  snailFrequency = normalizeCreatureFrequency(snailFrequency);
  jellyfishFrequency = normalizeCreatureFrequency(jellyfishFrequency);
  if (cthulhuFeedPelletCount > CTHULHU_FEED_PELLET_THRESHOLD) {
    cthulhuFeedPelletCount = CTHULHU_FEED_PELLET_THRESHOLD;
  }
  if (autoFeedFrequency <= 0) {
    nextAutoFeedMs = 0;
    autoFeedSprinkleActive = false;
  }
  seaweedSwaySpeed = clampVal(seaweedSwaySpeed, MIN_SWAY, MAX_SWAY);
  seaweedLength = clampVal(seaweedLength, MIN_SEAWEED_LENGTH, MAX_SEAWEED_LENGTH);
  seaweedLengthRandomness = clampVal(seaweedLengthRandomness, MIN_SEAWEED_LENGTH_RANDOMNESS, MAX_SEAWEED_LENGTH_RANDOMNESS);
  backgroundStyle = normalizeBackgroundStyle((uint8_t)backgroundStyle);
  if (autoSkyEnabled) {
    backgroundRainbowEnabled = false;
    if (!backgroundUsesGradientColor()) backgroundStyle = BACKGROUND_STYLE_DITHERED;
  }
  backgroundRainbowColor = backgroundRainbowEnabled ? rainbowColorAtMs(millis()) : backgroundGradientColor;
  autoSkyGradientColor = currentAutoSkyColor();
  sanitizeLightingSettings();
  if ((int)clockDisplayStyle < 0 || clockDisplayStyle >= CLOCK_STYLE_COUNT) clockDisplayStyle = CLOCK_STYLE_SMALL_TEXT;
  if ((int)clockSmallPosition < 0 || clockSmallPosition >= CLOCK_SMALL_POSITION_COUNT) clockSmallPosition = CLOCK_SMALL_TOP;
  asciiClockFontIndex = clampVal(asciiClockFontIndex, 0, ASCII_CLOCK_FONT_COUNT - 1);
  timezoneIndex = clampVal(timezoneIndex, 0, TIMEZONE_COUNT - 1);
  if (!wifiEnabled) clockUseInternetTime = false;
  normalizeClockDate();
  invalidateBackgroundGradientCache();
  pixelFlowerGeometryDirty = true;
  settingsDirty = false;
  if (migratedSpawnDefaults) markSettingsDirty();
}

void serviceSettingsPersistence(unsigned long now) {
  if (settingsDirty && now - settingsDirtyMs >= SETTINGS_SAVE_DELAY_MS) {
    savePersistentState();
    return;
  }
  if (now - lastSettingsSaveMs >= CLOCK_AUTOSAVE_INTERVAL_MS) {
    savePersistentState();
  }
}

void setWifiStatus(const char* text) {
  copySafe(wifiStatusText, sizeof(wifiStatusText), text);
}

const char* internetTimeStatus() {
  if (!clockUseInternetTime) return "Manual";
  if (!wifiEnabled) return "WiFi Off";
  if (!wifiConnected) return wifiConnecting ? "Connecting" : "Waiting WiFi";
  return wifiTimeSynced ? "Synced" : "Syncing";
}

void ensureWifiRadioStarted() {
  if (wifiRadioStarted) return;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  wifiRadioStarted = true;
}

void clearWifiScanResults() {
  wifiNetworkCount = 0;
  wifiNetworkPage = 0;
  for (int i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    wifiNetworkNames[i][0] = '\0';
    wifiNetworkRssi[i] = 0;
    wifiNetworkOpen[i] = false;
  }
}

bool wifiSsidAlreadyListed(const char* ssid) {
  for (int i = 0; i < wifiNetworkCount; ++i) {
    if (strncmp(wifiNetworkNames[i], ssid, WIFI_SSID_MAX_LEN) == 0) return true;
  }
  return false;
}

void startWifiScan() {
  if (!wifiEnabled) return;
  ensureWifiRadioStarted();
  if (wifiConnecting) {
    wifiConnecting = false;
    wifiSavePendingCredentials = false;
    WiFi.disconnect(false);
  }
  clearWifiScanResults();
  WiFi.scanDelete();
  WiFi.scanNetworks(true, true);
  wifiScanInProgress = true;
  lastWifiServiceMs = 0;
  setWifiStatus("Scanning...");
}

void finishWifiScanIfReady() {
  if (!wifiScanInProgress) return;
  int scanResult = WiFi.scanComplete();
  if (scanResult == WIFI_SCAN_RUNNING) return;

  wifiScanInProgress = false;
  clearWifiScanResults();
  if (scanResult < 0) {
    setWifiStatus("Scan failed");
    WiFi.scanDelete();
    return;
  }

  for (int i = 0; i < scanResult && wifiNetworkCount < MAX_WIFI_NETWORKS; ++i) {
    String ssid = WiFi.SSID(i);
    if (ssid.length() == 0) continue;
    if (wifiSsidAlreadyListed(ssid.c_str())) continue;

    copySafe(wifiNetworkNames[wifiNetworkCount], sizeof(wifiNetworkNames[wifiNetworkCount]), ssid.c_str());
    wifiNetworkRssi[wifiNetworkCount] = WiFi.RSSI(i);
    wifiNetworkOpen[wifiNetworkCount] = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
    wifiNetworkCount++;
  }

  WiFi.scanDelete();
  setWifiStatus(wifiNetworkCount > 0 ? "Select network" : "No networks found");
}

void beginInternetTimeSync() {
  if (!wifiConnected) return;
  const TimezoneOption& tz = currentTimezone();
  configTzTime(tz.posix, CLOCK_NTP_1, CLOCK_NTP_2, CLOCK_NTP_3);
  wifiTimeConfigured = true;
  wifiLastNtpAttemptMs = 0;
  wifiTimeSynced = false;
}

bool syncClockFromSystemTime(bool markDirty) {
  struct tm timeInfo;
  if (!getLocalTime(&timeInfo, 10)) return false;

  clockYear = timeInfo.tm_year + 1900;
  clockMonth = timeInfo.tm_mon + 1;
  clockDay = timeInfo.tm_mday;
  clockHour = timeInfo.tm_hour;
  clockMinute = timeInfo.tm_min;
  normalizeClockDate();
  unsigned long now = millis();
  unsigned long secondOffsetMs = (unsigned long)clampVal(timeInfo.tm_sec, 0, 59) * 1000UL;
  clockLastMinuteMs = (now > secondOffsetMs) ? (now - secondOffsetMs) : now;
  wifiTimeSynced = true;
  wifiLastNtpSyncMs = now;
  if (markDirty) markSettingsDirty();
  return true;
}

void startWifiConnect(const char* ssid, const char* pass, bool savePendingCredentials) {
  if (!wifiEnabled || !ssid || ssid[0] == '\0') return;
  ensureWifiRadioStarted();
  copySafe(pendingWifiSsid, sizeof(pendingWifiSsid), ssid);
  copySafe(pendingWifiPass, sizeof(pendingWifiPass), pass ? pass : "");
  wifiSavePendingCredentials = savePendingCredentials;
  wifiConnecting = true;
  wifiConnected = false;
  wifiConnectionFailed = false;
  wifiTimeSynced = false;
  wifiConnectStartMs = millis();
  wifiLastReconnectMs = wifiConnectStartMs;
  WiFi.disconnect(false);
  WiFi.begin(pendingWifiSsid, pendingWifiPass);
  lastWifiServiceMs = 0;
  setWifiStatus("Connecting...");
}

void setWifiEnabled(bool enabled) {
  if (wifiEnabled == enabled && enabled) {
    if (wifiSsid[0] != '\0' && !wifiConnected && !wifiConnecting) {
      startWifiConnect(wifiSsid, wifiPass, false);
    } else if (wifiSsid[0] == '\0' && !wifiScanInProgress) {
      startWifiScan();
    }
    return;
  }

  wifiEnabled = enabled;
  if (!wifiEnabled) {
    wifiScanInProgress = false;
    wifiConnecting = false;
    wifiConnected = false;
    wifiConnectionFailed = false;
    wifiSavePendingCredentials = false;
    wifiTimeConfigured = false;
    wifiTimeSynced = false;
    clockUseInternetTime = false;
    pendingWifiSsid[0] = '\0';
    pendingWifiPass[0] = '\0';
    clearWifiScanResults();
    WiFi.scanDelete();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    wifiRadioStarted = false;
    lastWifiServiceMs = 0;
    setWifiStatus("Off");
    markSettingsDirty();
    return;
  }

  ensureWifiRadioStarted();
  setWifiStatus("Starting...");
  markSettingsDirty();
  if (wifiSsid[0] != '\0') {
    startWifiConnect(wifiSsid, wifiPass, false);
  } else {
    startWifiScan();
  }
}

void serviceInternetTime(unsigned long now) {
  if (!clockUseInternetTime || !wifiConnected) return;
  if (!wifiTimeConfigured) beginInternetTimeSync();

  bool needsRetry = !wifiTimeSynced && (wifiLastNtpAttemptMs == 0 || now - wifiLastNtpAttemptMs >= NTP_RETRY_MS);
  bool needsRefresh = wifiTimeSynced && (now - wifiLastNtpSyncMs >= NTP_REFRESH_MS);
  if (!needsRetry && !needsRefresh) return;

  wifiLastNtpAttemptMs = now;
  if (syncClockFromSystemTime(true)) {
    setWifiStatus("Connected");
  }
}

unsigned long wifiServiceIntervalMs() {
  if (wifiPanelOpen || wifiScanInProgress || wifiConnecting) return WIFI_SERVICE_ACTIVE_MS;
  if (wifiConnected && wifiTimeSynced) return WIFI_SERVICE_SYNCED_MS;
  if (wifiConnected) return WIFI_SERVICE_UNSYNCED_MS;
  return WIFI_SERVICE_IDLE_MS;
}

void serviceWifi(unsigned long now) {
  if (!wifiEnabled) {
    lastWifiServiceMs = 0;
    return;
  }

  unsigned long interval = wifiServiceIntervalMs();
  if (lastWifiServiceMs != 0 && now - lastWifiServiceMs < interval) return;
  lastWifiServiceMs = now;

  ensureWifiRadioStarted();
  finishWifiScanIfReady();

  bool connectedNow = (WiFi.status() == WL_CONNECTED);
  if (connectedNow) {
    if (!wifiConnected) {
      wifiConnected = true;
      wifiConnecting = false;
      wifiConnectionFailed = false;
      if (wifiSavePendingCredentials) {
        copySafe(wifiSsid, sizeof(wifiSsid), pendingWifiSsid);
        copySafe(wifiPass, sizeof(wifiPass), pendingWifiPass);
        wifiSavePendingCredentials = false;
      }
      clockUseInternetTime = true;
      beginInternetTimeSync();
      setWifiStatus("Connected");
      savePersistentState();
    }
    serviceInternetTime(now);
    return;
  }

  if (wifiConnected) {
    wifiConnected = false;
    wifiTimeConfigured = false;
    wifiTimeSynced = false;
    setWifiStatus("Disconnected");
  }

  if (wifiConnecting) {
    if (now - wifiConnectStartMs >= WIFI_CONNECT_TIMEOUT_MS) {
      wifiConnecting = false;
      wifiConnectionFailed = true;
      wifiSavePendingCredentials = false;
      WiFi.disconnect(false);
      setWifiStatus("Connect failed");
    }
    return;
  }

  if (wifiSsid[0] != '\0' && (wifiLastReconnectMs == 0 || now - wifiLastReconnectMs >= WIFI_RECONNECT_DELAY_MS)) {
    startWifiConnect(wifiSsid, wifiPass, false);
  } else if (wifiSsid[0] == '\0' && !wifiScanInProgress && wifiNetworkCount == 0) {
    startWifiScan();
  }
}

uint16_t randomFlowerColor(int index) {
  if (index == kPixelFlowerCount - 1) {
    return RGB565((uint8_t)random(92, 146), (uint8_t)random(84, 126), (uint8_t)random(8, 28));
  }
  return RGB565((uint8_t)random(0, 10), (uint8_t)random(18, 38), (uint8_t)random(46, 96));
}

void randomizeFlowers() {
  pixelFlowers[0].cx = random(42, 98);
  pixelFlowers[0].cy = random(50, 86);
  pixelFlowers[0].radius = random(50, 63);
  pixelFlowers[0].rotation = frand(0.0f, 6.28318f);
  pixelFlowers[0].color = randomFlowerColor(0);

  pixelFlowers[1].cx = random(214, 278);
  pixelFlowers[1].cy = random(48, 90);
  pixelFlowers[1].radius = random(50, 63);
  pixelFlowers[1].rotation = frand(0.0f, 6.28318f);
  pixelFlowers[1].color = randomFlowerColor(1);

  pixelFlowers[2].cx = random(162, 248);
  pixelFlowers[2].cy = random(124, SEA_LEVEL_Y - 18);
  pixelFlowers[2].radius = random(20, 34);
  pixelFlowers[2].rotation = frand(0.0f, 6.28318f);
  pixelFlowers[2].color = randomFlowerColor(2);
  pixelFlowerGeometryDirty = true;
  markSettingsDirty();
}

void drawThickLine(TFT_eSprite& s, int x0, int y0, int x1, int y1, uint16_t color) {
  s.drawLine(x0, y0, x1, y1, color);
  s.drawLine(x0 + 1, y0, x1 + 1, y1, color);
  s.drawLine(x0, y0 + 1, x1, y1 + 1, color);
  s.drawLine(x0 - 1, y0, x1 - 1, y1, color);
  s.drawLine(x0, y0 - 1, x1, y1 - 1, color);
}

void drawActionRow(TFT_eSprite& s, int rowY, const char* label, const char* actionLabel) {
  const int centerY = rowY + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), SETTINGS_PANEL_X + 12, centerY);
  drawButton(s, SETTINGS_ACTION_X, rowY, SETTINGS_ACTION_W, SETTINGS_BUTTON_H, actionLabel, TFT_CYAN, TFT_DARKGREEN);
}

void rebuildPixelFlowerGeometry() {
  if (!pixelFlowerGeometryDirty) return;

  for (int flowerIndex = 0; flowerIndex < kPixelFlowerCount; ++flowerIndex) {
    const PixelFlowerSpec& flower = pixelFlowers[flowerIndex];
    for (int i = 0; i <= PIXEL_FLOWER_SEGMENTS; ++i) {
      float theta = flower.rotation + (6.28318f * i) / PIXEL_FLOWER_SEGMENTS;
      float petal = 0.5f + 0.5f * sinf(theta * 5.0f);
      float r = flower.radius * (0.58f + 0.42f * petal);
      pixelFlowerPoints[flowerIndex][i].x = (int16_t)(flower.cx + (int)(cosf(theta) * r));
      pixelFlowerPoints[flowerIndex][i].y = (int16_t)(flower.cy + (int)(sinf(theta) * r));
    }
  }

  pixelFlowerGeometryDirty = false;
}

void drawPixelFlower(TFT_eSprite& s, int flowerIndex, uint16_t color) {
  for (int i = 1; i <= PIXEL_FLOWER_SEGMENTS; ++i) {
    const PixelFlowerPoint& prev = pixelFlowerPoints[flowerIndex][i - 1];
    const PixelFlowerPoint& point = pixelFlowerPoints[flowerIndex][i];
    drawThickLine(s, prev.x, prev.y, point.x, point.y, color);
  }
}

void drawFlowerBackground(TFT_eSprite& s) {
  clearRenderSurface(s);
  rebuildPixelFlowerGeometry();
  for (int i = 0; i < kPixelFlowerCount; ++i) {
    drawPixelFlower(s, i, pixelFlowers[i].color);
  }
}

void drawBackground(TFT_eSprite& s, float tSec) {
  (void)tSec;
  switch (backgroundStyle) {
    case BACKGROUND_STYLE_BLACK:
      clearRenderSurface(s);
      break;
    case BACKGROUND_STYLE_DITHERED:
      drawCachedTopGradientBackground(s, BACKGROUND_STYLE_DITHERED, activeBackgroundGradientColor(),
                                      GRADIENT_DITHER_ORDERED, 4, 28);
      break;
    case BACKGROUND_STYLE_SMOOTH:
      drawCachedTopGradientBackground(s, BACKGROUND_STYLE_SMOOTH, activeBackgroundGradientColor(),
                                      GRADIENT_DITHER_NONE, 1, 0);
      break;
    case BACKGROUND_STYLE_FLOWERS:
      drawFlowerBackground(s);
      break;
    default:
      clearRenderSurface(s);
      break;
  }
}

// ------------------------------ Aquarium Logic -------------------------------
void noteFeedPelletSpawned() {
  bool crossedThreshold = false;
  if (cthulhuFeedPelletCount < CTHULHU_FEED_PELLET_THRESHOLD) {
    cthulhuFeedPelletCount++;
    crossedThreshold = (cthulhuFeedPelletCount >= CTHULHU_FEED_PELLET_THRESHOLD);
  }

  if (crossedThreshold) {
    markSettingsDirty();
  }

  if (cthulhuFeedPelletCount >= CTHULHU_FEED_PELLET_THRESHOLD && !sunfish.active) {
    unsigned long soon = aquariumNowMs + (unsigned long)random(6000, 18000);
    if (sunfish.nextSpawnMs == 0 || (long)(soon - sunfish.nextSpawnMs) < 0) {
      sunfish.nextSpawnMs = soon;
    }
  }
}

void spawnFlake(float x, float y) {
  for (int i = 0; i < MAX_FLAKES; i++) {
    if (!flakes[i].active) {
      flakes[i].active = true;
      flakes[i].x = x;
      flakes[i].y = y;
      flakes[i].vy = frand(1.2f, 2.6f);  // slow, ethereal sink
      flakes[i].color = randomFoodColor();
      flakes[i].bites = 10;
      flakes[i].lastBiteMs = 0;
      noteFeedPelletSpawned();
      return;
    }
  }
}

float randomCreatureDepth() {
  int roll = random(100);
  if (roll < 25) return frand(0.32f, 0.48f);  // background: darkest
  if (roll < 68) return frand(0.60f, 0.78f);  // midground
  return frand(0.92f, 1.0f);                  // foreground: brightest
}

float randomFishDepthBrightness() {
  return randomCreatureDepth();
}

void refreshFishRenderColor(Fish& f) {
  f.renderColor = scaleRgb565(f.displayColor, f.depthBrightness);
}

void refreshFishDepth(Fish& f) {
  f.depthBrightness = randomFishDepthBrightness();
  refreshFishRenderColor(f);
}

static int gSchoolType = 10;
static float gSchoolAnchorX = 0, gSchoolAnchorY = 0, gSchoolVX = 1.0f;

void buildSpeciesSchedule(uint8_t* schedule, int cap) {
  const int schoolChoices[3] = {10, 11, 0};
  gSchoolType = schoolChoices[random(0, 3)];
  int target = clampVal(fishTargetCount, MIN_FISH, MAX_FISH);
  int school = (target <= 10) ? target : 10;  // fixed 10-strong school
  gSchoolAnchorX = frand(60.0f, SCREEN_W - 60.0f);
  gSchoolAnchorY = frand(50.0f, (float)SEA_LEVEL_Y - 40.0f);
  gSchoolVX = (random(100) < 50) ? 1.0f : -1.0f;

  int len = 0;
  for (int i = 0; i < school && len < cap; i++) schedule[len++] = (uint8_t)gSchoolType;

  uint8_t others[GLYPH_COUNT];
  int no = 0;
  for (int t = 0; t < GLYPH_COUNT; t++)
    if (t != gSchoolType) others[no++] = (uint8_t)t;
  for (int i = no - 1; i > 0; i--) {
    int j = random(0, i + 1);
    uint8_t tmp = others[i];
    others[i] = others[j];
    others[j] = tmp;
  }
  int pass = 0;
  while (len < target && len < cap && pass < 2) {
    for (int i = 0; i < no && len < target && len < cap; i++)
      schedule[len++] = others[i];
    pass++;
  }
}

static uint8_t gSpeciesSchedule[MAX_FISH_POOL];
static int gSpeciesScheduleLen = 0;

void activateFish(Fish& f, bool activeNow, int forcedType) {
  f.active = activeNow;
  if (!activeNow) return;
  f.type = (forcedType >= 0) ? forcedType : random(0, GLYPH_COUNT);
  int rightWidth = fishGlyphWidthRight[f.type];
  int leftWidth = fishGlyphWidthLeft[f.type];
  f.visualWidth = (rightWidth > leftWidth) ? rightWidth : leftWidth;
  if (f.visualWidth <= 0) f.visualWidth = (int)strlen(fishSpecies[f.type].right) * 12;
  f.displayColor = fishSpecies[f.type].baseColor;
  if (random(100) < 20) {
    f.displayColor = kAltFishColors[random(0, kAltFishColorCount)];
  }
  refreshFishDepth(f);
  if (f.type == gSchoolType) {  // school forms around one anchor
    f.x = gSchoolAnchorX + frand(-24.0f, 24.0f);
    f.y = gSchoolAnchorY + frand(-14.0f, 14.0f);
    f.vx = gSchoolVX * frand(0.6f, 1.0f);
    f.vy = frand(-0.2f, 0.2f);
  } else {
    f.x = frand(-42, SCREEN_W + 12);  // allow natural side entry
    f.y = frand(20, SEA_LEVEL_Y - 10);
    f.vx = frand(-1.0f, 1.0f);
    f.vy = frand(-0.5f, 0.5f);
  }
  f.speed = frand(8.0f, 16.0f);
  f.phase = frand(0.0f, 6.28318f);
  f.wanderBias = frand(0.4f, 1.3f);
}

void applyFishPopulation() {
  fishTargetCount = clampVal(fishTargetCount, MIN_FISH, MAX_FISH);
  buildSpeciesSchedule(gSpeciesSchedule, MAX_FISH_POOL);
  gSpeciesScheduleLen = clampVal(fishTargetCount, MIN_FISH, MAX_FISH);
  for (int i = 0; i < MAX_FISH_POOL; i++) {
    bool shouldBeActive = (i < fishTargetCount);
    if (shouldBeActive && !fishPool[i].active)
      activateFish(fishPool[i], true, i < gSpeciesScheduleLen ? gSpeciesSchedule[i] : -1);
    if (!shouldBeActive && fishPool[i].active) fishPool[i].active = false;
  }
}

bool fishSpawnClear(int fishIndex, float x, float y, float minGapX, float minGapY) {
  Fish& f = fishPool[fishIndex];
  float centerX = x + f.visualWidth * 0.5f;
  float centerY = y + FISH_CENTER_Y_OFFSET;
  int fishCount = activeFishLimit();
  for (int i = 0; i < fishCount; ++i) {
    if (i == fishIndex || !fishPool[i].active) continue;
    Fish& other = fishPool[i];
    float otherCenterX = other.x + other.visualWidth * 0.5f;
    float otherCenterY = other.y + FISH_CENTER_Y_OFFSET;
    if (fabsf(otherCenterX - centerX) < minGapX && fabsf(otherCenterY - centerY) < minGapY) return false;
  }
  return true;
}

void spreadInitialFishLayout() {
  int fishCount = activeFishLimit();
  float minGapX = FISH_AVOID_RADIUS_X * 0.92f;
  float minGapY = FISH_AVOID_RADIUS_Y * 1.05f;
  for (int i = 0; i < fishCount; ++i) {
    Fish& f = fishPool[i];
    if (!f.active) continue;

    float bestX = f.x;
    float bestY = f.y;
    bool placed = false;
    for (int attempt = 0; attempt < 80; ++attempt) {
      float candidateX = frand(10.0f, SCREEN_W - f.visualWidth - 10.0f);
      float candidateY = frand(18.0f, SEA_LEVEL_Y - 18.0f);
      bestX = candidateX;
      bestY = candidateY;
      if (fishSpawnClear(i, candidateX, candidateY, minGapX, minGapY)) {
        placed = true;
        break;
      }
    }

    f.x = bestX;
    f.y = bestY;
    if (!placed) {
      f.y = clampVal(f.y + frand(-8.0f, 8.0f), 18.0f, (float)SEA_LEVEL_Y - 18.0f);
    }
    f.vx = (random(100) < 50) ? -1.0f : 1.0f;
    f.vy = frand(-0.22f, 0.22f);
  }
}

void respawnFishPopulation() {
  fishTargetCount = clampVal(fishTargetCount, MIN_FISH, MAX_FISH);
  int fishCount = activeFishLimit();
  for (int i = 0; i < MAX_FISH_POOL; ++i) {
    activateFish(fishPool[i], i < fishCount, i < gSpeciesScheduleLen ? gSpeciesSchedule[i] : -1);
  }
  spreadInitialFishLayout();
}

void resetBubble(Bubble& b, bool spreadOut) {
  b.active = true;
  b.baseX = frand(8.0f, SCREEN_W - 8.0f);
  b.x = b.baseX;
  b.y = spreadOut ? frand(4.0f, SCREEN_H + 48.0f) : frand(SCREEN_H - 4.0f, SCREEN_H + 48.0f);
  b.r = frand(1.0f, 3.6f);
  if (random(100) < 6) b.r = frand(4.0f, 5.5f);  // rare big bubble
  b.vy = 5.0f + b.r * 2.6f;  // buoyancy: bigger rises faster
  b.phase = frand(0.0f, 6.28318f);
  b.swayAmp = clampVal(6.0f - b.r * 0.9f, 1.2f, 5.0f);  // small wobble more
  b.color = randomBubbleColor();
}

void applyBubblePopulation(bool spreadNew = false) {
  bubbleTargetCount = clampVal(bubbleTargetCount, MIN_BUBBLES, MAX_BUBBLES);
  for (int i = 0; i < MAX_BUBBLES; i++) {
    bool shouldBeActive = (i < bubbleTargetCount);
    if (shouldBeActive && !bubbles[i].active) resetBubble(bubbles[i], spreadNew);
    if (!shouldBeActive && bubbles[i].active) bubbles[i].active = false;
  }
}

void updateFlakes(float dt) {
  float t = aquariumTimeSec();
  for (int i = 0; i < MAX_FLAKES; i++) {
    if (!flakes[i].active) continue;
    flakes[i].y += flakes[i].vy * dt;
    flakes[i].x += sinf(t * 0.5f + i) * 1.6f * dt;
    if (flakes[i].y > SEA_LEVEL_Y) flakes[i].active = false;
  }
}

void updateBubbles(float dt) {
  float t = aquariumTimeSec();
  int bubbleCount = activeBubbleLimit();
  for (int i = 0; i < bubbleCount; i++) {
    if (!bubbles[i].active) continue;
    bubbles[i].y -= bubbles[i].vy * dt;
    bubbles[i].x = bubbles[i].baseX + sinf(t * 1.05f + bubbles[i].phase) * bubbles[i].swayAmp;
    if (bubbles[i].y < -10.0f) resetBubble(bubbles[i], false);
  }
}

int closestFlakeForFish(const Fish& f, float maxDist) {
  int best = -1;
  float bestD2 = maxDist * maxDist;
  for (int i = 0; i < MAX_FLAKES; i++) {
    if (!flakes[i].active) continue;
    float dx = flakes[i].x - f.x;
    float dy = flakes[i].y - f.y;
    float d2 = dx * dx + dy * dy;
    if (d2 < bestD2) {
      bestD2 = d2;
      best = i;
    }
  }
  return best;
}

void steerFishAwayFromSunfish(Fish& f, float fishCenterX, float fishCenterY, float dt) {
  if (!sunfish.active) return;

  float dx = fishCenterX - sunfish.x;
  float dy = fishCenterY - (sunfish.y + SUNFISH_CENTER_Y_OFFSET);
  float radiusX = sunfish.cthulhu ? SUNFISH_FISH_AVOID_RADIUS_X * CTHULHU_FISH_AVOID_RADIUS_SCALE
                                  : SUNFISH_FISH_AVOID_RADIUS_X;
  float radiusY = sunfish.cthulhu ? SUNFISH_FISH_AVOID_RADIUS_Y * CTHULHU_FISH_AVOID_RADIUS_SCALE
                                  : SUNFISH_FISH_AVOID_RADIUS_Y;
  float strength = sunfish.cthulhu ? SUNFISH_FISH_AVOID_STRENGTH * CTHULHU_FISH_AVOID_STRENGTH_SCALE
                                   : SUNFISH_FISH_AVOID_STRENGTH;
  float sx = dx / radiusX;
  float sy = dy / radiusY;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 <= 0.0001f || scaledD2 >= 1.0f) return;

  float dist = sqrtf(dx * dx + dy * dy) + 0.0001f;
  float push = 1.0f - scaledD2;
  push *= push;
  f.vx += (dx / dist) * push * strength * dt;
  f.vy += (dy / dist) * push * strength * dt;
}

void steerFishAwayFromSeahorse(Fish& f, float fishCenterX, float fishCenterY, float dt, int si) {
  if (!seahorses[si].active) return;

  float horseCenterX = seahorses[si].x + SEAHORSE_CENTER_X_OFFSET;
  float horseCenterY = seahorses[si].y + SEAHORSE_CENTER_Y_OFFSET;
  float dx = fishCenterX - horseCenterX;
  float dy = fishCenterY - horseCenterY;
  float sx = dx / SEAHORSE_FISH_AVOID_RADIUS_X;
  float sy = dy / SEAHORSE_FISH_AVOID_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 <= 0.0001f || scaledD2 >= 1.0f) return;

  float dist = sqrtf(dx * dx + dy * dy) + 0.0001f;
  float push = 1.0f - scaledD2;
  push *= push;
  f.vx += (dx / dist) * push * SEAHORSE_FISH_AVOID_STRENGTH * dt;
  f.vy += (dy / dist) * push * SEAHORSE_FISH_AVOID_STRENGTH * dt;
}

void steerFishAwayFromSnail(Fish& f, float fishCenterX, float fishCenterY, float dt) {
  if (!snail.active) return;

  float snailCenterX = snail.x + SNAIL_CENTER_X_OFFSET;
  float snailCenterY = snail.y + SNAIL_CENTER_Y_OFFSET;
  float dx = fishCenterX - snailCenterX;
  float dy = fishCenterY - snailCenterY;
  float sx = dx / SNAIL_FISH_AVOID_RADIUS_X;
  float sy = dy / SNAIL_FISH_AVOID_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 <= 0.0001f || scaledD2 >= 1.0f) return;

  float dist = sqrtf(dx * dx + dy * dy) + 0.0001f;
  float push = 1.0f - scaledD2;
  push *= push;
  f.vx += (dx / dist) * push * SNAIL_FISH_AVOID_STRENGTH * dt;
  f.vy += (dy / dist) * push * SNAIL_FISH_AVOID_STRENGTH * dt;
}

void steerFishAwayFromJellyfish(Fish& f, float fishCenterX, float fishCenterY, float dt) {
  if (!jellyfish.active) return;

  float jellyCenterX = jellyfish.x + JELLYFISH_CENTER_X_OFFSET;
  float jellyCenterY = jellyfish.y + JELLYFISH_CENTER_Y_OFFSET;
  float dx = fishCenterX - jellyCenterX;
  float dy = fishCenterY - jellyCenterY;
  float sx = dx / JELLYFISH_FISH_AVOID_RADIUS_X;
  float sy = dy / JELLYFISH_FISH_AVOID_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 <= 0.0001f || scaledD2 >= 1.0f) return;

  float dist = sqrtf(dx * dx + dy * dy) + 0.0001f;
  float push = 1.0f - scaledD2;
  push *= push;
  f.vx += (dx / dist) * push * JELLYFISH_FISH_AVOID_STRENGTH * dt;
  f.vy += (dy / dist) * push * JELLYFISH_FISH_AVOID_STRENGTH * dt;
}

void steerFishAwayFromSquid(Fish& f, float fishCenterX, float fishCenterY, float dt) {
  if (!squid.active) return;

  float squidCenterX = squid.x + SQUID_CENTER_X_OFFSET;
  float squidCenterY = squid.y + SQUID_CENTER_Y_OFFSET;
  float dx = fishCenterX - squidCenterX;
  float dy = fishCenterY - squidCenterY;
  float sx = dx / SQUID_FISH_AVOID_RADIUS_X;
  float sy = dy / SQUID_FISH_AVOID_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 <= 0.0001f || scaledD2 >= 1.0f) return;

  float dist = sqrtf(dx * dx + dy * dy) + 0.0001f;
  float push = 1.0f - scaledD2;
  push *= push;
  f.vx += (dx / dist) * push * SQUID_FISH_AVOID_STRENGTH * dt;
  f.vy += (dy / dist) * push * SQUID_FISH_AVOID_STRENGTH * dt;
}

void keepFishOutsideSunfish(Fish& f) {
  if (!sunfish.active) return;

  float fishCenterX = f.x + f.visualWidth * 0.5f;
  float fishCenterY = f.y + FISH_CENTER_Y_OFFSET;
  float octoCenterY = sunfish.y + SUNFISH_CENTER_Y_OFFSET;
  float dx = fishCenterX - sunfish.x;
  float dy = fishCenterY - octoCenterY;
  float radiusX = sunfish.cthulhu ? SUNFISH_FISH_CLEAR_RADIUS_X * CTHULHU_FISH_CLEAR_RADIUS_SCALE
                                  : SUNFISH_FISH_CLEAR_RADIUS_X;
  float radiusY = sunfish.cthulhu ? SUNFISH_FISH_CLEAR_RADIUS_Y * CTHULHU_FISH_CLEAR_RADIUS_SCALE
                                  : SUNFISH_FISH_CLEAR_RADIUS_Y;
  float sx = dx / radiusX;
  float sy = dy / radiusY;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 >= 1.0f) return;

  if (scaledD2 <= 0.0001f) {
    dx = (f.vx >= 0.0f) ? 1.0f : -1.0f;
    dy = (f.vy >= 0.0f) ? 0.35f : -0.35f;
    scaledD2 = (dx / radiusX) * (dx / radiusX) + (dy / radiusY) * (dy / radiusY);
  }

  float scale = 1.0f / sqrtf(scaledD2);
  float targetCenterX = sunfish.x + dx * scale;
  float targetCenterY = octoCenterY + dy * scale;
  f.x += (targetCenterX - fishCenterX) * 0.55f;
  f.y += (targetCenterY - fishCenterY) * 0.55f;
}

void keepFishOutsideSeahorse(Fish& f, int si) {
  if (!seahorses[si].active) return;

  float fishCenterX = f.x + f.visualWidth * 0.5f;
  float fishCenterY = f.y + FISH_CENTER_Y_OFFSET;
  float horseCenterX = seahorses[si].x + SEAHORSE_CENTER_X_OFFSET;
  float horseCenterY = seahorses[si].y + SEAHORSE_CENTER_Y_OFFSET;
  float dx = fishCenterX - horseCenterX;
  float dy = fishCenterY - horseCenterY;
  float sx = dx / SEAHORSE_FISH_CLEAR_RADIUS_X;
  float sy = dy / SEAHORSE_FISH_CLEAR_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 >= 1.0f) return;

  if (scaledD2 <= 0.0001f) {
    dx = (f.vx >= 0.0f) ? 1.0f : -1.0f;
    dy = (f.vy >= 0.0f) ? 0.35f : -0.35f;
    scaledD2 = (dx / SEAHORSE_FISH_CLEAR_RADIUS_X) * (dx / SEAHORSE_FISH_CLEAR_RADIUS_X) +
               (dy / SEAHORSE_FISH_CLEAR_RADIUS_Y) * (dy / SEAHORSE_FISH_CLEAR_RADIUS_Y);
  }

  float scale = 1.0f / sqrtf(scaledD2);
  float targetCenterX = horseCenterX + dx * scale;
  float targetCenterY = horseCenterY + dy * scale;
  f.x += (targetCenterX - fishCenterX) * 0.45f;
  f.y += (targetCenterY - fishCenterY) * 0.45f;
}

void keepFishOutsideSnail(Fish& f) {
  if (!snail.active) return;

  float fishCenterX = f.x + f.visualWidth * 0.5f;
  float fishCenterY = f.y + FISH_CENTER_Y_OFFSET;
  float snailCenterX = snail.x + SNAIL_CENTER_X_OFFSET;
  float snailCenterY = snail.y + SNAIL_CENTER_Y_OFFSET;
  float dx = fishCenterX - snailCenterX;
  float dy = fishCenterY - snailCenterY;
  float sx = dx / SNAIL_FISH_CLEAR_RADIUS_X;
  float sy = dy / SNAIL_FISH_CLEAR_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 >= 1.0f) return;

  if (scaledD2 <= 0.0001f) {
    dx = (f.vx >= 0.0f) ? 1.0f : -1.0f;
    dy = -0.45f;
    scaledD2 = (dx / SNAIL_FISH_CLEAR_RADIUS_X) * (dx / SNAIL_FISH_CLEAR_RADIUS_X) +
               (dy / SNAIL_FISH_CLEAR_RADIUS_Y) * (dy / SNAIL_FISH_CLEAR_RADIUS_Y);
  }

  float scale = 1.0f / sqrtf(scaledD2);
  float targetCenterX = snailCenterX + dx * scale;
  float targetCenterY = snailCenterY + dy * scale;
  f.x += (targetCenterX - fishCenterX) * 0.35f;
  f.y += (targetCenterY - fishCenterY) * 0.55f;
}

void keepFishOutsideJellyfish(Fish& f) {
  if (!jellyfish.active) return;

  float fishCenterX = f.x + f.visualWidth * 0.5f;
  float fishCenterY = f.y + FISH_CENTER_Y_OFFSET;
  float jellyCenterX = jellyfish.x + JELLYFISH_CENTER_X_OFFSET;
  float jellyCenterY = jellyfish.y + JELLYFISH_CENTER_Y_OFFSET;
  float dx = fishCenterX - jellyCenterX;
  float dy = fishCenterY - jellyCenterY;
  float sx = dx / JELLYFISH_FISH_CLEAR_RADIUS_X;
  float sy = dy / JELLYFISH_FISH_CLEAR_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 >= 1.0f) return;

  if (scaledD2 <= 0.0001f) {
    dx = (f.vx >= 0.0f) ? 1.0f : -1.0f;
    dy = (f.vy >= 0.0f) ? 0.55f : -0.55f;
    scaledD2 = (dx / JELLYFISH_FISH_CLEAR_RADIUS_X) * (dx / JELLYFISH_FISH_CLEAR_RADIUS_X) +
               (dy / JELLYFISH_FISH_CLEAR_RADIUS_Y) * (dy / JELLYFISH_FISH_CLEAR_RADIUS_Y);
  }

  float scale = 1.0f / sqrtf(scaledD2);
  float targetCenterX = jellyCenterX + dx * scale;
  float targetCenterY = jellyCenterY + dy * scale;
  f.x += (targetCenterX - fishCenterX) * 0.38f;
  f.y += (targetCenterY - fishCenterY) * 0.38f;
}

void keepFishOutsideSquid(Fish& f) {
  if (!squid.active) return;

  float fishCenterX = f.x + f.visualWidth * 0.5f;
  float fishCenterY = f.y + FISH_CENTER_Y_OFFSET;
  float squidCenterX = squid.x + SQUID_CENTER_X_OFFSET;
  float squidCenterY = squid.y + SQUID_CENTER_Y_OFFSET;
  float dx = fishCenterX - squidCenterX;
  float dy = fishCenterY - squidCenterY;
  float sx = dx / SQUID_FISH_CLEAR_RADIUS_X;
  float sy = dy / SQUID_FISH_CLEAR_RADIUS_Y;
  float scaledD2 = sx * sx + sy * sy;
  if (scaledD2 >= 1.0f) return;

  if (scaledD2 <= 0.0001f) {
    dx = (f.vx >= 0.0f) ? 1.0f : -1.0f;
    dy = (f.vy >= 0.0f) ? 0.4f : -0.4f;
    scaledD2 = (dx / SQUID_FISH_CLEAR_RADIUS_X) * (dx / SQUID_FISH_CLEAR_RADIUS_X) +
               (dy / SQUID_FISH_CLEAR_RADIUS_Y) * (dy / SQUID_FISH_CLEAR_RADIUS_Y);
  }

  float scale = 1.0f / sqrtf(scaledD2);
  float targetCenterX = squidCenterX + dx * scale;
  float targetCenterY = squidCenterY + dy * scale;
  f.x += (targetCenterX - fishCenterX) * 0.40f;
  f.y += (targetCenterY - fishCenterY) * 0.35f;
}

void updateFish(float dt) {
  const float t = aquariumTimeSec();
  int fishCount = activeFishLimit();
  float centerX[MAX_FISH_POOL];
  float centerY[MAX_FISH_POOL];
  for (int i = 0; i < fishCount; ++i) {
    Fish& f = fishPool[i];
    if (!f.active) continue;
    centerX[i] = f.x + f.visualWidth * 0.5f;
    centerY[i] = f.y + FISH_CENTER_Y_OFFSET;
  }

  for (int i = 0; i < fishCount; i++) {
    Fish& f = fishPool[i];
    if (!f.active) continue;

    // Wander behavior
    float wanderX = cosf(f.phase + t * 0.9f) * 0.28f * f.wanderBias;
    float wanderY = sinf(f.phase * 1.7f + t * 0.7f) * 0.14f;
    f.vx += wanderX * dt;
    f.vy += wanderY * dt;

    // School cruise: slow elliptical patrol around the tank
    if (f.type == gSchoolType) {
      float a = t * 0.11f * (gSchoolVX >= 0.0f ? 1.0f : -1.0f) + f.phase * 0.05f;
      float tx = SCREEN_W * 0.5f + cosf(a) * SCREEN_W * 0.44f;
      float ty = SEA_LEVEL_Y * 0.50f + sinf(a) * SEA_LEVEL_Y * 0.34f;
      f.vx += (tx - f.x) * 0.007f;
      f.vy += (ty - f.y) * 0.007f;
    }

    // Schooling with same type (alignment + cohesion)
    float avgVX = 0, avgVY = 0, cx = 0, cy = 0;
    int nearCount = 0;
    float repelX = 0.0f;
    float repelY = 0.0f;
    int repelCount = 0;
    float fCenterX = centerX[i];
    float fCenterY = centerY[i];
    if (fishAvoidanceEnabled()) {
      for (int j = 0; j < fishCount; j++) {
        if (i == j || !fishPool[j].active) continue;
        Fish& n = fishPool[j];

        float dx = n.x - f.x;
        float dy = n.y - f.y;
        if (n.type == f.type) {
          float d2 = dx * dx + dy * dy;
          if (d2 < 5600.0f) {  // within ~75px
            avgVX += n.vx;
            avgVY += n.vy;
            cx += n.x;
            cy += n.y;
            nearCount++;
          }
        }

        float sdx = centerX[j] - fCenterX;
        float sdy = centerY[j] - fCenterY;
        if (sdx > SCREEN_W * 0.5f) sdx -= SCREEN_W;
        if (sdx < -SCREEN_W * 0.5f) sdx += SCREEN_W;

        float sx = sdx / FISH_AVOID_RADIUS_X;
        float sy = sdy / FISH_AVOID_RADIUS_Y;
        float scaledD2 = sx * sx + sy * sy;
        if (scaledD2 > 0.0001f && scaledD2 < 1.0f) {
          float dist = sqrtf(sdx * sdx + sdy * sdy) + 0.0001f;
          float push = 1.0f - scaledD2;
          push *= push;
          repelX -= (sdx / dist) * push;
          repelY -= (sdy / dist) * push;
          repelCount++;
        }
      }
    }
    if (nearCount > 0) {
      avgVX /= nearCount;
      avgVY /= nearCount;
      cx /= nearCount;
      cy /= nearCount;
      f.vx += (avgVX - f.vx) * 0.62f * dt;
      f.vy += (avgVY - f.vy) * 0.38f * dt;
      f.vx += (cx - f.x) * 0.0030f;
      f.vy += (cy - f.y) * 0.0022f;
    }

    // Feed-seeking behavior
    int fi = closestFlakeForFish(f, 140.0f);
    if (fi >= 0) {
      float dx = flakes[fi].x - f.x;
      float dy = flakes[fi].y - f.y;
      float d = sqrtf(dx * dx + dy * dy) + 0.0001f;
      f.vx += (dx / d) * 0.95f * dt;
      f.vy += (dy / d) * 0.95f * dt;
      if (d < 12.0f) {
        // Nibble orbit: tangential darting keeps the school swirling around the flake
        float tang = (f.vx * dy - f.vy * dx) >= 0.0f ? 1.0f : -1.0f;
        f.vx += (-dy / d) * tang * 0.65f * dt;
        f.vy += (dx / d) * tang * 0.65f * dt;
        if (d < 8.0f) {
          float pull = 8.0f - d;
          f.vx -= (dx / d) * pull * 0.05f;
          f.vy -= (dy / d) * pull * 0.05f;
          if (aquariumNowMs - flakes[fi].lastBiteMs >= 300UL) {
            flakes[fi].lastBiteMs = aquariumNowMs;
            if (flakes[fi].bites > 0) flakes[fi].bites--;
            if (flakes[fi].bites == 0) flakes[fi].active = false;
            f.vy += 0.6f * dt;  // head-shake recoil after a bite
          }
        }
      }
    }

    if (fishAvoidanceEnabled()) {
      steerFishAwayFromSunfish(f, fCenterX, fCenterY, dt);
      steerFishAwayFromSeahorse(f, fCenterX, fCenterY, dt, 0);
      steerFishAwayFromSeahorse(f, fCenterX, fCenterY, dt, 1);
      steerFishAwayFromSnail(f, fCenterX, fCenterY, dt);
      steerFishAwayFromJellyfish(f, fCenterX, fCenterY, dt);
      if (SQUID_ENABLED) steerFishAwayFromSquid(f, fCenterX, fCenterY, dt);
    }

    // Gentle steering separation, not hard collision.
    if (repelCount > 0) {
      f.vx += (repelX / repelCount) * FISH_AVOID_STRENGTH * dt;
      f.vy += (repelY / repelCount) * FISH_AVOID_STRENGTH * dt;
    }

    // Vertical edge avoidance only (horizontal uses wraparound)
    if (f.y < 18) f.vy += 0.8f * dt;
    if (f.y > SEA_LEVEL_Y - 8) f.vy -= 0.8f * dt;

    // Normalize velocity and apply speed
    float mag = sqrtf(f.vx * f.vx + f.vy * f.vy);
    if (mag < 0.0001f) {
      f.vx = 1.0f;
      f.vy = 0.0f;
      mag = 1.0f;
    }
    f.vx /= mag;
    f.vy /= mag;

    float fishSpeed = f.speed + sinf(t * 1.7f + f.phase) * 2.0f;
    f.x += f.vx * fishSpeed * dt;
    f.y += f.vy * fishSpeed * dt;
    if (fishAvoidanceEnabled()) {
      keepFishOutsideSunfish(f);
      keepFishOutsideSeahorse(f, 0);
      keepFishOutsideSeahorse(f, 1);
      keepFishOutsideSnail(f);
      keepFishOutsideJellyfish(f);
      if (SQUID_ENABLED) keepFishOutsideSquid(f);
    }

    // Horizontal wrap keeps fish flowing off-screen and re-entering smoothly
    int w = fishVisualWidth(f);
    float wrapPad = (float)w + 10.0f;
    if (f.x > SCREEN_W + wrapPad) {
      f.x = -wrapPad;
      refreshFishDepth(f);
    }
    if (f.x < -wrapPad) {
      f.x = SCREEN_W + wrapPad;
      refreshFishDepth(f);
    }
    f.y = clampVal(f.y, 14.0f, (float)SEA_LEVEL_Y - 6.0f);
  }
}

bool timeReached(unsigned long now, unsigned long target) {
  return (long)(now - target) >= 0;
}

void startAutoFeedSprinkle(unsigned long now) {
  autoFeedSprinkleActive = true;
  autoFeedSprinkleLeftToRight = (random(100) < 50);
  autoFeedSprinkleDropped = 0;
  autoFeedSprinkleNextMs = now;

  unsigned long duration = random(AUTO_FEED_SPRINKLE_MIN_MS, AUTO_FEED_SPRINKLE_MAX_MS + 1);
  autoFeedSprinkleIntervalMs = duration / (AUTO_FEED_SPRINKLE_COUNT - 1);
  if (autoFeedSprinkleIntervalMs < 120UL) autoFeedSprinkleIntervalMs = 120UL;
}

void dropNextAutoFeedFlake() {
  float progress = (float)autoFeedSprinkleDropped / (float)(AUTO_FEED_SPRINKLE_COUNT - 1);
  if (!autoFeedSprinkleLeftToRight) progress = 1.0f - progress;

  float x = 16.0f + progress * ((float)SCREEN_W - 32.0f) + frand(-5.0f, 5.0f);
  float y = frand(8.0f, 22.0f);
  spawnFlake(clampVal(x, 10.0f, (float)SCREEN_W - 10.0f), y);
}

void serviceAutoFeedSprinkle(unsigned long now) {
  if (!autoFeedSprinkleActive || !timeReached(now, autoFeedSprinkleNextMs)) return;

  dropNextAutoFeedFlake();
  autoFeedSprinkleDropped++;
  if (autoFeedSprinkleDropped >= AUTO_FEED_SPRINKLE_COUNT) {
    autoFeedSprinkleActive = false;
    return;
  }

  autoFeedSprinkleNextMs += autoFeedSprinkleIntervalMs;
  if (timeReached(now, autoFeedSprinkleNextMs)) {
    autoFeedSprinkleNextMs = now + autoFeedSprinkleIntervalMs;
  }
}

void serviceAutoFeed(unsigned long now) {
  int frequency = normalizeAutoFeedFrequency(autoFeedFrequency);
  if (frequency <= 0) {
    nextAutoFeedMs = 0;
    autoFeedSprinkleActive = false;
    return;
  }

  serviceAutoFeedSprinkle(now);

  if (nextAutoFeedMs == 0) {
    nextAutoFeedMs = now + autoFeedIntervalMs();
    return;
  }

  if (!timeReached(now, nextAutoFeedMs)) return;
  startAutoFeedSprinkle(now);
  serviceAutoFeedSprinkle(now);

  unsigned long interval = autoFeedIntervalMs();
  nextAutoFeedMs += interval;
  if (timeReached(now, nextAutoFeedMs)) nextAutoFeedMs = now + interval;
}

void scheduleSunfishSpawn(unsigned long now) {
  sunfish.nextSpawnMs = now + sunfishSpawnIntervalMs();
}

bool shouldSpawnCthulhu() {
  if (cthulhuFeedPelletCount >= CTHULHU_FEED_PELLET_THRESHOLD) {
    cthulhuFeedPelletCount = 0;
    markSettingsDirty();
    return true;
  }

  if (random(100) < CTHULHU_SPAWN_CHANCE_PERCENT) {
    cthulhuFeedPelletCount = 0;
    markSettingsDirty();
    return true;
  }

  return false;
}

void spawnSunfish(unsigned long now) {
  bool fromLeft = (random(100) < 50);
  sunfish.active = true;
  sunfish.depth = randomCreatureDepth();
  sunfish.cthulhu = shouldSpawnCthulhu();
  sunfish.vx = fromLeft ? frand(2.6f, 4.6f) : -frand(2.6f, 4.6f);
  sunfish.x = fromLeft ? -SUNFISH_EXIT_PAD : (SCREEN_W + SUNFISH_EXIT_PAD);
  sunfish.baseY = frand(32.0f, (float)SEA_LEVEL_Y - 52.0f);
  sunfish.y = sunfish.baseY;
  sunfish.phase = frand(0.0f, 6.28318f);
  sunfish.colorPhase = frand(0.0f, 6.28318f);
  scheduleSunfishSpawn(now);
}

void spawnSunfishAtCenter(unsigned long now) {
  sunfish.active = true;
  sunfish.depth = randomCreatureDepth();
  sunfish.cthulhu = false;
  sunfish.x = SCREEN_W * 0.5f;
  sunfish.baseY = SEA_LEVEL_Y * 0.55f;
  sunfish.y = sunfish.baseY;
  sunfish.vx = (random(100) < 50) ? -frand(2.2f, 3.9f) : frand(2.2f, 3.9f);
  sunfish.phase = frand(0.0f, 6.28318f);
  sunfish.colorPhase = frand(0.0f, 6.28318f);
  scheduleSunfishSpawn(now);
}

void spawnCthulhuAtCenter(unsigned long now) {
  sunfish.active = true;
  sunfish.depth = randomCreatureDepth();
  sunfish.cthulhu = true;
  sunfish.x = SCREEN_W * 0.5f;
  sunfish.baseY = SEA_LEVEL_Y * 0.52f;
  sunfish.y = sunfish.baseY;
  sunfish.vx = (random(100) < 50) ? -frand(2.0f, 3.4f) : frand(2.0f, 3.4f);
  sunfish.phase = frand(0.0f, 6.28318f);
  sunfish.colorPhase = frand(0.0f, 6.28318f);
  scheduleSunfishSpawn(now);
}

void serviceTankReroll(unsigned long now) {
  static unsigned long lastRerollMs = 0;
  if (lastRerollMs == 0) {
    lastRerollMs = now;
    return;
  }
  if (now - lastRerollMs < 5UL * 60UL * 1000UL) return;
  lastRerollMs = now;
  respawnFishPopulation();
  initReef();
  initResidents(now);
  Serial.println("AQ reroll: tank randomized");
}

void initResidents(unsigned long now) {
  jellyfish.active = true;
  jellyfish.depth = randomCreatureDepth();
  jellyfish.x = SCREEN_W * 0.62f;
  jellyfish.baseY = SEA_LEVEL_Y * 0.38f;
  jellyfish.y = jellyfish.baseY;
  jellyfish.vx = (random(100) < 50) ? -frand(0.7f, 1.3f) : frand(0.7f, 1.3f);
  jellyfish.phase = frand(0.0f, 6.28318f);
  jellyfish.nextSpawnMs = 0;
  spawnSeahorseAtCenter(now);
  spawnSnailAtCenter(now);
}

void updateSunfish(unsigned long now, float dt) {
  if (!sunfish.active) {
    if (sunfish.nextSpawnMs == 0) {
      scheduleSunfishSpawn(now);
    } else if (timeReached(now, sunfish.nextSpawnMs)) {
      spawnSunfish(now);
    }
    return;
  }

  float t = now * 0.001f;
  sunfish.x += sunfish.vx * dt;
  sunfish.y = sunfish.baseY + sinf(t * 0.45f + sunfish.phase) * 6.0f;
  if ((sunfish.vx > 0.0f && sunfish.x > SCREEN_W + SUNFISH_EXIT_PAD) ||
      (sunfish.vx < 0.0f && sunfish.x < -SUNFISH_EXIT_PAD)) {
    sunfish.active = false;
  }
}

void scheduleSeahorseSpawn(unsigned long now) {
  unsigned long interval = seahorseSpawnIntervalMs();
  for (int si = 0; si < 2; si++) {
    seahorses[si].nextSpawnMs = (interval > 0) ? now + interval + si * 4000UL : 0;
  }
}

void spawnSeahorseInto(Seahorse& sh, unsigned long now, bool fromLeft, float baseY) {
  sh.active = true;
  sh.depth = frand(0.92f, 1.0f);  // seadragons always read in the foreground
  sh.facingRight = fromLeft;
  sh.vx = fromLeft ? frand(1.0f, 1.9f) * SEAHORSE_SPEED_BOOST
                   : -frand(1.0f, 1.9f) * SEAHORSE_SPEED_BOOST;
  sh.x = fromLeft ? -SEAHORSE_EXIT_PAD : (SCREEN_W + SEAHORSE_EXIT_PAD);
  sh.baseY = baseY;
  sh.y = baseY;
  sh.phase = frand(0.0f, 6.28318f);
  sh.finPhase = frand(0.0f, 6.28318f);
}

void spawnSeahorse(unsigned long now) {
  for (int si = 0; si < 2; si++) {
    if (seahorses[si].active) continue;
    bool fromLeft = (random(100) < 50);
    spawnSeahorseInto(seahorses[si], now, fromLeft,
                      frand(34.0f, (float)SEA_LEVEL_Y - 56.0f));
    return;
  }
}

static int8_t gPairCoral = -1;  // the pair hangs around one coral cluster

void spawnSeahorseAtCenter(unsigned long now) {
  gPairCoral = -1;  // force a fresh coral choice on next update
  for (int si = 0; si < 2; si++) {
    Seahorse& sh = seahorses[si];
    sh.active = true;
    sh.depth = frand(0.92f, 1.0f);  // seadragons always read in the foreground
    sh.facingRight = (random(100) < 50);
    sh.x = SCREEN_W * 0.5f + si * 36.0f - 18.0f;
    sh.baseY = SEA_LEVEL_Y * 0.68f;
    sh.y = sh.baseY;
    sh.vx = 0.0f;
    sh.phase = frand(0.0f, 6.28318f);
    sh.finPhase = frand(0.0f, 6.28318f);
    sh.dwellUntilMs = 0;
    sh.coralIdx = -1;
  }
}

static void pickPairCoral(unsigned long now) {
  if (gCoralCount <= 0) return;
  int8_t next = (int8_t)random(0, gCoralCount);
  if (gCoralCount > 1 && next == gPairCoral) next = (int8_t)((next + 1) % gCoralCount);
  gPairCoral = next;
  const CoralGroup& g = gCorals[next];
  for (int si = 0; si < 2; si++) {
    Seahorse& sh = seahorses[si];
    sh.coralIdx = next;
    sh.targetX = g.baseX + frand(-16.0f, 16.0f) + si * frand(22.0f, 30.0f) * (si ? 1.0f : -1.0f);
    sh.targetX = clampVal(sh.targetX, 19.0f, (float)SCREEN_W - 19.0f);
    sh.targetY = g.baseY - frand(6.0f, 20.0f);
    sh.dwellUntilMs = now + (unsigned long)frand(25000.0f, 55000.0f);
  }
}

void updateSeahorseOne(Seahorse& sh, unsigned long now, float dt, int si) {
  if (!sh.active) {
    if (normalizeCreatureFrequency(seahorseFrequency) <= 0) {
      sh.nextSpawnMs = 0;
      return;
    }
    if (sh.nextSpawnMs == 0) {
      sh.nextSpawnMs = now + seahorseSpawnIntervalMs();
    } else if (timeReached(now, sh.nextSpawnMs)) {
      spawnSeahorse(now);
    }
    return;
  }

  // Pair anchor: stay near a random coral, relocate the pair every ~25-55s
  if (gPairCoral < 0 || gPairCoral >= gCoralCount || timeReached(now, sh.dwellUntilMs)) {
    pickPairCoral(now);
  }

  float t = now * 0.001f;
  float pulse = 0.6f + sinf(t * 0.55f + sh.phase) * 0.25f;  // gentle fin drive

  // Follower keeps a soft offset behind the leader for the paired look
  float tx = sh.targetX;
  float ty = sh.targetY;
  if (si == 1 && seahorses[0].active) {
    Seahorse& lead = seahorses[0];
    tx = lead.x + (lead.facingRight ? -24.0f : 24.0f) + sinf(t * 0.4f + sh.phase) * 5.0f;
    ty = lead.baseY + frand(0.0f, 0.0f) + cosf(t * 0.33f + sh.phase) * 6.0f;
  }
  // slow bobbing around the perch
  ty += sinf(t * 0.5f + sh.phase * 1.3f) * 4.0f;

  float dx = tx - sh.x;
  float dy = ty - sh.baseY;
  float dist = sqrtf(dx * dx + dy * dy) + 0.0001f;
  float drive = clampVal(dist * 0.02f, 0.0f, 2.2f);  // px/s toward the perch
  sh.vx = (dx / dist) * drive;
  sh.baseY += (dy / dist) * drive * dt * (dist > 6.0f ? 1.0f : 0.2f);
  sh.baseY = clampVal(sh.baseY, (float)SEA_LEVEL_Y * 0.45f, (float)SCREEN_H - 34.0f);
  sh.facingRight = (fabsf(dx) > 2.0f) ? (dx > 0.0f) : sh.facingRight;

  sh.x += sh.vx * pulse * dt;
  sh.y = sh.baseY + sinf(t * 0.82f + sh.phase) * 4.5f +
         sinf(t * 2.15f + sh.phase * 1.7f) * 0.9f;
  sh.x = clampVal(sh.x, 19.0f, (float)SCREEN_W - 19.0f);
}

void updateSeahorse(unsigned long now, float dt) {
  for (int si = 0; si < 2; si++) updateSeahorseOne(seahorses[si], now, dt, si);
}



void scheduleSnailSpawn(unsigned long now) {
  unsigned long interval = snailSpawnIntervalMs();
  snail.nextSpawnMs = (interval > 0) ? now + interval : 0;
}

void spawnSnail(unsigned long now) {
  bool fromLeft = (random(100) < 50);
  snail.active = true;
  snail.depth = frand(0.90f, 1.0f);  // crabs always crawl the near bank
  snail.facingRight = fromLeft;
  snail.vx = fromLeft ? frand(1.3f, 2.2f) : -frand(1.3f, 2.2f);
  snail.x = fromLeft ? -SNAIL_EXIT_PAD : (SCREEN_W + SNAIL_EXIT_PAD);
  snail.y = terrainTopAt(snail.x) - 4.0f;
  snail.phase = frand(0.0f, 6.28318f);
  scheduleSnailSpawn(now);
}

void spawnSnailAtCenter(unsigned long now) {
  snail.active = true;
  snail.depth = frand(0.90f, 1.0f);  // crabs always crawl the near bank
  snail.facingRight = (random(100) < 50);
  snail.x = SCREEN_W * 0.5f - SNAIL_CENTER_X_OFFSET;
  snail.y = terrainTopAt(snail.x) - 4.0f;
  snail.vx = snail.facingRight ? frand(1.2f, 2.0f) : -frand(1.2f, 2.0f);
  snail.phase = frand(0.0f, 6.28318f);
  scheduleSnailSpawn(now);
}

void updateSnail(unsigned long now, float dt) {
  if (!snail.active) {
    if (normalizeCreatureFrequency(snailFrequency) <= 0) {
      snail.nextSpawnMs = 0;
      return;
    }
    if (snail.nextSpawnMs == 0) {
      scheduleSnailSpawn(now);
    } else if (timeReached(now, snail.nextSpawnMs)) {
      spawnSnail(now);
    }
    return;
  }

  float t = now * 0.001f;
  float scoot = 1.0f + sinf(t * 2.2f + snail.phase) * 0.18f;
  snail.x += snail.vx * scoot * dt;
  snail.y = terrainTopAt(snail.x) - 4.0f;

  if ((snail.vx > 0.0f && snail.x > SCREEN_W - 10.0f) ||
      (snail.vx < 0.0f && snail.x < 10.0f)) {
    snail.vx = -snail.vx;
    snail.facingRight = !snail.facingRight;
  }
}

void scheduleJellyfishSpawn(unsigned long now) {
  unsigned long interval = jellyfishSpawnIntervalMs();
  jellyfish.nextSpawnMs = (interval > 0) ? now + interval : 0;
}

void spawnJellyfish(unsigned long now) {
  bool fromLeft = (random(100) < 50);
  jellyfish.active = true;
  jellyfish.depth = randomCreatureDepth();
  jellyfish.x = fromLeft ? -34.0f : (SCREEN_W + 34.0f);
  jellyfish.baseY = SEA_LEVEL_Y * 0.48f;
  jellyfish.y = jellyfish.baseY;
  jellyfish.vx = fromLeft ? frand(0.7f, 1.3f) : -frand(0.7f, 1.3f);
  jellyfish.phase = frand(0.0f, 6.28318f);
  scheduleJellyfishSpawn(now);
}

void spawnJellyfishAtCenter(unsigned long now) {
  jellyfish.active = true;
  jellyfish.depth = randomCreatureDepth();
  jellyfish.x = SCREEN_W * 0.5f - JELLYFISH_CENTER_X_OFFSET;
  jellyfish.baseY = SEA_LEVEL_Y * 0.48f;
  jellyfish.y = jellyfish.baseY;
  jellyfish.vx = (random(100) < 50) ? -frand(0.7f, 1.3f) : frand(0.7f, 1.3f);
  jellyfish.phase = frand(0.0f, 6.28318f);
  scheduleJellyfishSpawn(now);
}

void spawnDebugJellyfish(unsigned long now) {
  spawnJellyfishAtCenter(now);
}

void updateJellyfish(unsigned long now, float dt) {
  if (!jellyfish.active) {
    if (normalizeCreatureFrequency(jellyfishFrequency) <= 0) {
      jellyfish.nextSpawnMs = 0;
      return;
    }
    if (jellyfish.nextSpawnMs == 0) {
      scheduleJellyfishSpawn(now);
    } else if (timeReached(now, jellyfish.nextSpawnMs)) {
      spawnJellyfish(now);
    }
    return;
  }

  float t = now * 0.001f;
  float pulseWave = sinf(t * 0.95f + jellyfish.phase);
  float pulse = pulseWave > 0.0f ? pulseWave * pulseWave : 0.0f;
  jellyfish.x += (jellyfish.vx + sinf(t * 0.38f + jellyfish.phase) * 2.0f) * dt;
  jellyfish.baseY -= pulse * 2.4f * dt;
  jellyfish.baseY += sinf(t * 0.22f + jellyfish.phase) * 0.42f * dt;
  jellyfish.y = jellyfish.baseY + sinf(t * 0.72f + jellyfish.phase) * 5.0f - pulse * 2.5f;
  jellyfish.y = clampVal(jellyfish.y, 24.0f, (float)SEA_LEVEL_Y - 34.0f);

  if (jellyfish.x < 20.0f) { jellyfish.x = 20.0f; jellyfish.vx = fabsf(jellyfish.vx); }
  if (jellyfish.x > SCREEN_W - 20.0f) { jellyfish.x = SCREEN_W - 20.0f; jellyfish.vx = -fabsf(jellyfish.vx); }
  if (jellyfish.baseY < 26.0f) jellyfish.baseY += 12.0f * dt;
}

void spawnSquidAtCenter(unsigned long now) {
  bool fromLeft = (random(100) < 50);
  squid.active = true;
  squid.depth = randomCreatureDepth();
  squid.facingRight = fromLeft;
  squid.x = SCREEN_W * 0.5f - SQUID_CENTER_X_OFFSET;
  squid.baseY = SEA_LEVEL_Y * 0.42f;
  squid.y = squid.baseY;
  squid.vx = fromLeft ? 1.0f : -1.0f;
  squid.phase = frand(0.0f, 6.28318f);
  squid.burstPhase = frand(0.0f, 6.28318f);
}

void updateSquid(unsigned long now, float dt) {
  if (!squid.active) return;

  float t = now * 0.001f;
  float burstWave = sinf(t * 2.0f + squid.burstPhase);
  float burst = burstWave > 0.45f ? (burstWave - 0.45f) / 0.55f : 0.0f;
  burst *= burst * burst;
  float speed = 5.0f + burst * 44.0f;
  squid.x += squid.vx * speed * dt;
  squid.y = squid.baseY + sinf(t * 1.25f + squid.phase) * 3.5f + burst * sinf(t * 9.0f + squid.phase) * 1.5f;

  if ((squid.vx > 0.0f && squid.x > SCREEN_W + SQUID_EXIT_PAD) ||
      (squid.vx < 0.0f && squid.x < -SQUID_EXIT_PAD)) {
    squid.active = false;
  }
}

void keepVisitorsSeparated() {
  if (!sunfish.active) return;
  float octoCenterX = sunfish.x;
  float octoCenterY = sunfish.y + SUNFISH_CENTER_Y_OFFSET;
  for (int si = 0; si < 2; si++) {
    Seahorse& sh = seahorses[si];
    if (!sh.active) continue;
    float horseCenterX = sh.x + SEAHORSE_CENTER_X_OFFSET;
    float horseCenterY = sh.y + SEAHORSE_CENTER_Y_OFFSET;
    float dx = horseCenterX - octoCenterX;
    float dy = horseCenterY - octoCenterY;
    float sx = dx / VISITOR_CLEAR_RADIUS_X;
    float sy = dy / VISITOR_CLEAR_RADIUS_Y;
    float scaledD2 = sx * sx + sy * sy;
    if (scaledD2 >= 1.0f) continue;

    if (scaledD2 <= 0.0001f) {
      dx = (sh.vx >= sunfish.vx) ? 1.0f : -1.0f;
      dy = 0.35f;
      scaledD2 = (dx / VISITOR_CLEAR_RADIUS_X) * (dx / VISITOR_CLEAR_RADIUS_X) +
                 (dy / VISITOR_CLEAR_RADIUS_Y) * (dy / VISITOR_CLEAR_RADIUS_Y);
    }

    float scale = 1.0f / sqrtf(scaledD2);
    float pushX = (octoCenterX + dx * scale - horseCenterX) * 0.18f;
    float pushY = (octoCenterY + dy * scale - horseCenterY) * 0.22f;

    sh.x += pushX;
    sh.baseY = clampVal(sh.baseY + pushY, 24.0f, (float)SEA_LEVEL_Y - 54.0f);
    sh.y += pushY;
    sunfish.x -= pushX * 0.55f;
    sunfish.baseY = clampVal(sunfish.baseY - pushY * 0.55f, 26.0f, (float)SEA_LEVEL_Y - 40.0f);
    sunfish.y -= pushY * 0.55f;
  }
}

// ------------------------------ Drawing --------------------------------------
void seaweedPointAt(float u, float bx, int y0, float bladeHeight, float sway, float tSec, int bladeIndex, float& x, float& y) {
  u = clampVal(u, 0.0f, 1.0f);
  float bodyWave = wrappedSinf(tSec * (1.05f + bladeIndex * 0.025f) * seaweedSwaySpeed - u * 5.1f + bladeIndex * 0.72f);
  float ripple = wrappedSinf(tSec * 0.72f * seaweedSwaySpeed + u * 9.0f + bladeIndex * 1.31f);
  float bend = sway * u * (0.20f + u * 0.80f);
  float travel = bodyWave * (1.5f + bladeHeight * 0.055f) * u * u;
  float detail = ripple * 1.2f * u;
  x = bx + bend + travel + detail;
  y = y0 - bladeHeight * u;
}

void drawSeaweedBranches(TFT_eSprite& s, int bladeIndex, float bladeHeight, float sway, float tSec,
                         float bx, int y0) {
  int branchCount = clampVal((int)(bladeHeight / 14.0f), 2, 5);
  for (int b = 0; b < branchCount; ++b) {
    float u = 0.30f + b * 0.14f + ((bladeIndex + b) % 3) * 0.018f;
    if (u > 0.88f) u = 0.88f;

    float px, py;
    seaweedPointAt(u, bx, y0, bladeHeight, sway, tSec, bladeIndex, px, py);

    float side = ((bladeIndex + b) & 1) ? 1.0f : -1.0f;
    float branchLen = 5.5f + ((bladeIndex * 3 + b * 5) % 5);
    float branchWiggle = wrappedSinf(tSec * (1.1f + bladeIndex * 0.03f) * seaweedSwaySpeed + bladeIndex + b * 1.7f) * 1.2f;
    int ex = (int)(px + side * (branchLen * 0.58f + fabsf(sway) * 0.05f) + branchWiggle);
    int ey = (int)(py - branchLen * 0.78f);
    uint16_t color = (b & 1) ? scaleRgb565(neon::kWeedTip, 0.45f) : neon::kWeedTip;
    s.drawLine((int)px, (int)py, ex, ey, color);
  }
}

void drawFarTerrain(TFT_eSprite& s) {
  const uint16_t fill = RGB565(12, 30, 40);
  const uint16_t rim = RGB565(22, 60, 68);
  for (int x = 0; x < SCREEN_W; x++) {
    int top = gFarTerrainTop[x];
    s.drawFastVLine(x, top, SCREEN_H - top, fill);
  }
  int prevY = gFarTerrainTop[0];
  for (int x = 1; x < SCREEN_W; x++) {
    int y = gFarTerrainTop[x];
    s.drawLine(x - 1, prevY, x, y, rim);
    prevY = y;
  }
}

void drawForeTerrain(TFT_eSprite& s) {
  const uint16_t fill = RGB565(4, 12, 18);
  const uint16_t rim = RGB565(14, 40, 48);
  for (int x = 0; x < SCREEN_W; x++) {
    int top = gForeTerrainTop[x];
    s.drawFastVLine(x, top, SCREEN_H - top, fill);
  }
  int prevY = gForeTerrainTop[0];
  for (int x = 1; x < SCREEN_W; x++) {
    int y = gForeTerrainTop[x];
    s.drawLine(x - 1, prevY, x, y, rim);
    prevY = y;
  }
}

void drawForeReef(TFT_eSprite& s, float tSec) {
  const float kPI = 3.14159265f;
  for (int i = 0; i < gForeReefCount; i++) {
    const ForeReef& f = gForeReefs[i];
    const uint16_t c = f.col;
    const float sway = sinf(tSec * 0.30f + f.phase) * 2.0f;
    const int x0 = (int)f.x;
    const int y0 = (int)f.baseY;
    if (f.type == 0) {  // dome rock
      int px = x0 - (int)f.w;
      int py = y0;
      for (int k = 1; k <= 8; k++) {
        float a = kPI + (float)k / 8.0f * kPI;
        int nx = x0 + (int)(cosf(a) * f.w);
        int ny = y0 + (int)(sinf(a) * f.h * 0.55f);
        s.drawLine(px, py, nx, ny, c);
        px = nx; py = ny;
      }
    } else if (f.type == 1) {  // branching coral
      int tx = x0 + (int)sway;
      int ty = y0 - (int)f.h;
      s.drawLine(x0, y0, tx, ty, c);
      s.drawLine(tx, ty, tx - (int)(f.w * 0.6f), ty - (int)(f.h * 0.35f), c);
      s.drawLine(tx, ty, tx + (int)(f.w * 0.6f), ty - (int)(f.h * 0.30f), c);
      s.drawLine(x0, y0 - (int)(f.h * 0.5f), x0 - (int)(f.w * 0.5f) + (int)sway,
                 y0 - (int)(f.h * 0.72f), c);
    } else if (f.type == 2) {  // tube cluster
      for (int k = 0; k < 3; k++) {
        int ox = (k - 1) * (int)(f.w * 0.45f);
        float hh = f.h * (0.68f + 0.32f * sinf(k * 2.1f + f.phase));
        int txx = x0 + ox + (int)(sway * 0.6f);
        int tyy = y0 - (int)hh;
        s.drawLine(x0 + ox, y0, txx, tyy, c);
        s.drawPixel(txx, tyy, c);
      }
    } else if (f.type == 3) {  // fan coral
      for (int k = 0; k < 7; k++) {
        float a = kPI + (float)k / 6.0f * kPI;
        s.drawLine(x0, y0, x0 + (int)(cosf(a) * f.w * 1.3f) + (int)sway,
                   y0 + (int)(sinf(a) * f.h), c);
      }
    } else if (f.type == 4) {  // anemone
      for (int k = 0; k < 9; k++) {
        float a = kPI + (float)k / 8.0f * kPI;
        s.drawLine(x0, y0, x0 + (int)(cosf(a) * f.w) + (int)sway,
                   y0 + (int)(sinf(a) * f.h * 0.7f), c);
      }
      s.drawLine(x0 - (int)f.w, y0, x0 + (int)f.w, y0, c);
    } else {  // sponge cluster
      for (int k = 0; k < 3; k++) {
        int ox = (k - 1) * (int)(f.w * 0.5f);
        int hh = (int)(f.h * (0.55f + 0.45f * sinf(k * 1.7f + f.phase)));
        s.drawFastVLine(x0 + ox, y0 - hh, hh, c);
        s.drawCircle(x0 + ox, y0 - hh, 2, c);
      }
    }
  }
}

void drawBackKelp(TFT_eSprite& s, float tSec) {
  const uint16_t fill = RGB565(7, 18, 26);
  const uint16_t rim = RGB565(15, 50, 54);
  const float kw = clampVal(seaweedSwaySpeed, 0.2f, 2.0f);
  for (int bi = 0; bi < gBackKelpCount; bi++) {
    const BackKelp& b = gBackKelps[bi];
    for (int j = 0; j < b.straps; j++) {
      const float ph2 = b.phase + j * 1.7f;
      const float xoff = (float)j * 9.0f - 4.0f;
      const float frondH = b.h * (0.62f + 0.38f * ((float)((j * 3 + bi) % 5) / 4.0f));
      const int segs = 14;
      float Lx[15], Rx[15], Cy[15];
      for (int i = 0; i <= segs; i++) {
        float u = (float)i / (float)segs;
        float cxp = b.x + xoff * (1.0f + u * 0.6f) +
                    sinf(tSec * 0.28f * kw + ph2 + u * 3.2f) * (1.0f + u * u * 6.0f);
        float env = u / 0.16f;
        if (env > 1.0f) env = 1.0f;
        env = env * env * (3.0f - 2.0f * env);
        if (u > 0.82f) {
          float tt = (u - 0.82f) / 0.18f;
          float q = 1.0f - tt * tt;
          env *= sqrtf(q > 0.0f ? q : 0.0f);
        }
        float hw = (1.8f + (12.5f - 1.8f) * env) *
                   (0.88f + 0.12f * sinf(u * 9.0f + ph2 + tSec * 0.6f));
        Lx[i] = cxp - hw;
        Rx[i] = cxp + hw;
        Cy[i] = (float)SCREEN_H + 2.0f - frondH * u;
      }
      for (int i = 0; i < segs; i++) {
        float ya = Cy[i], yb = Cy[i + 1];
        float dy = yb - ya;
        int y0f = (int)ya, y1f = (int)yb;
        int ylo = (y0f < y1f) ? y0f : y1f;
        int yhi = (y0f < y1f) ? y1f : y0f;
        for (int yy = ylo; yy <= yhi; yy++) {
          float f = (fabsf(dy) > 0.001f) ? (yy - ya) / dy : 0.0f;
          f = clampVal(f, 0.0f, 1.0f);
          int xa = (int)(Lx[i] + (Lx[i + 1] - Lx[i]) * f);
          int xb = (int)(Rx[i] + (Rx[i + 1] - Rx[i]) * f);
          if (xb >= xa) s.drawFastHLine(xa, yy, xb - xa + 1, fill);
        }
        s.drawLine((int)Lx[i], (int)Cy[i], (int)Lx[i + 1], (int)Cy[i + 1], rim);
        s.drawLine((int)Rx[i], (int)Cy[i], (int)Rx[i + 1], (int)Cy[i + 1], rim);
      }
    }
  }

  // ---- grey-shifted flora on the far ridge ----
  const float kPI = 3.14159265f;
  for (int i = 0; i < gBackPlantCount; i++) {
    const BackPlant& p = gBackPlants[i];
    const uint16_t c = p.col;
    const float sway = sinf(tSec * 0.24f + p.phase) * 1.0f;
    const int x0 = (int)p.x;
    const int y0 = (int)p.baseY;
    if (p.type == 0) {  // branch coral
      int tx = x0 + (int)sway;
      int ty = y0 - (int)p.h;
      s.drawLine(x0, y0, tx, ty, c);
      s.drawLine(tx, ty, tx - (int)p.w, ty - (int)(p.h * 0.3f), c);
      s.drawLine(tx, ty, tx + (int)p.w, ty - (int)(p.h * 0.25f), c);
    } else if (p.type == 1) {  // anemone
      for (int k = 0; k < 7; k++) {
        float a = kPI + (float)k / 6.0f * kPI;
        s.drawLine(x0, y0, x0 + (int)(cosf(a) * p.w) + (int)sway,
                   y0 + (int)(sinf(a) * p.h * 0.8f), c);
      }
      s.drawLine(x0 - (int)p.w, y0, x0 + (int)p.w, y0, c);
    } else if (p.type == 2) {  // sponge tubes
      for (int k = 0; k < 2; k++) {
        int ox = (k == 0) ? -(int)(p.w * 0.5f) : (int)(p.w * 0.5f);
        int hh = (int)(p.h * (k == 0 ? 1.0f : 0.7f));
        s.drawFastVLine(x0 + ox, y0 - hh, hh, c);
        s.drawCircle(x0 + ox, y0 - hh, 2, c);
      }
    } else if (p.type == 3) {  // sea fan
      for (int k = 0; k < 5; k++) {
        float a = kPI * 1.15f + (float)k / 4.0f * kPI * 0.7f;
        s.drawLine(x0, y0, x0 + (int)(cosf(a) * p.w * 1.4f) + (int)sway,
                   y0 + (int)(sinf(a) * p.h), c);
      }
    } else {  // sprout
      s.drawLine(x0, y0, x0 + (int)sway, y0 - (int)p.h, c);
      s.drawLine(x0, y0 - (int)(p.h * 0.5f), x0 - (int)(p.w * 0.6f), y0 - (int)(p.h * 0.8f), c);
    }
  }
}

void drawSeaweed(TFT_eSprite& s, float tSec) {  // sea floor + reef
  const float scale = clampVal(seaweedLength, 0.55f, 1.9f);
  const int lvl = neonGlowMode;

  // ---- sea floor: dark fill columns + rim line ----
  const uint16_t soilDeep = RGB565(10, 26, 34);
  const uint16_t soilRim = RGB565(26, 88, 96);
  for (int x = 0; x < SCREEN_W; x++) {
    int top = gTerrainTop[x];
    s.drawFastVLine(x, top, SCREEN_H - top, soilDeep);
  }
  int prevY = gTerrainTop[0];
  for (int x = 1; x < SCREEN_W; x++) {
    int y = gTerrainTop[x];
    s.drawLine(x - 1, prevY, x, y, soilRim);
    prevY = y;
  }

  // ---- specks of gravel ----
  for (int k = 0; k < gSpeckCount; k++)
    s.drawPixel(gSpecks[k].x, gSpecks[k].y, gSpecks[k].col);

  // ---- rocks: faceted domes with a lit edge ----
  for (int ri = 0; ri < gRockCount; ri++) {
    const Rock& r = gRocks[ri];
    s.drawLine(r.vx[0], r.vy[0], r.vx[r.n - 1], r.vy[r.n - 1], scaleRgb565(r.col, 0.5f));  // baseline
    for (int k = 1; k < r.n; k++) {
      uint16_t c = (k * 2 < r.n) ? blendRgb565(r.col, 0xFFFF, 30, 100) : r.col;
      neon::lineGlow(s, r.vx[k - 1], r.vy[k - 1], r.vx[k], r.vy[k], c,
                     scaleRgb565(c, 0.20f), c, lvl >= neon::kGlowFull ? neon::kGlowLite : lvl);
    }
    // one interior facet line for volume
    int mid = r.n / 2;
    s.drawLine(r.vx[1], r.vy[1], r.vx[mid], (int)(r.y - r.h * 0.2f), scaleRgb565(r.col, 0.7f));
  }

  // ---- kelp: wide ruffled blade ribbons behind the coral skyline ----
  {
    const float ksway = clampVal(seaweedSwaySpeed, 0.2f, 2.0f);
    const float kw = 0.35f + ksway * 0.25f;
    for (int ki = 0; ki < gKelpCount; ki++) {
      const Kelp& k = gKelps[ki];
      const int straps = 2 + (k.blades & 1);   // 2-3 broad fronds per plant
      for (int j = 0; j < straps; j++) {
        const float ph2 = k.phase + j * 1.35f;
        const float xoff = ((float)j - (straps - 1) * 0.5f) * 10.0f;
        const float maxHW = 7.6f + (j % 2) * 2.2f + (float)(k.blades % 3) * 0.7f;
        float hFac = 0.56f + 0.44f * ((float)((j * 5 + ki * 3 + k.blades) % 7) / 6.0f);
        if (j == 1 && straps == 3) hFac = 0.92f;
        const float frondH = k.h * hFac;
        const uint16_t blade = (j == 1) ? blendRgb565(k.col, neon::kAcidGreen, 40, 100) : k.col;
        const uint16_t face = scaleRgb565(blade, 0.22f);
        const float seed = k.phase + j * 1.9f;
        int segs = clampVal((int)(frondH / 5.5f), 14, 28);
        float Lx[32], Rx[32], Cx[32], Cy[32];
        const float cycles1 = 4.2f + frondH * 0.009f;
        const float cycles2 = 5.0f + frondH * 0.011f;
        for (int i = 0; i <= segs; i++) {
          float u = (float)i / (float)segs;
          float sway = sinf(tSec * kw + ph2 + u * 2.6f) * (0.8f + u * u * 11.0f);
          float cxp = k.x + xoff * (1.0f + u * 0.55f) + sway;
          float Y = k.baseY - frondH * u;
          float env = u / 0.13f;
          if (env > 1.0f) env = 1.0f;
          env = env * env * (3.0f - 2.0f * env);
          if (u > 0.84f) {
            float tt = (u - 0.84f) / 0.16f;
            float q = 1.0f - tt * tt;
            env *= sqrtf(q > 0.0f ? q : 0.0f);
          }
          float pleat = 0.88f + 0.12f * sinf(u * cycles2 * 6.28318f + seed * 1.3f + tSec * 0.8f);
          float hw = (1.6f + (maxHW - 1.6f) * env) * pleat;
          float ra = 0.25f + 1.55f * env;
          float rL = ra * (0.65f * sinf(u * cycles1 * 6.28318f + seed + tSec * 1.15f) +
                           0.35f * sinf(u * cycles1 * 12.56f + seed * 2.0f - tSec * 0.7f));
          float rR = ra * (0.65f * sinf(u * cycles1 * 6.28318f + seed + 2.2f - tSec * 1.05f) +
                           0.35f * sinf(u * cycles1 * 12.56f + seed * 2.0f + 1.3f + tSec * 0.85f));
          Lx[i] = cxp - hw - rL;
          Rx[i] = cxp + hw + rR;
          Cx[i] = cxp;
          Cy[i] = Y;
        }
        // dark leaf fill: every scanline between consecutive samples
        for (int i = 0; i < segs; i++) {
          float ya = Cy[i], yb = Cy[i + 1];
          float dy = yb - ya;
          int ylo = (int)ya, yhi = (int)yb;
          int y0 = (ylo < yhi) ? ylo : yhi;
          int y1 = (ylo < yhi) ? yhi : ylo;
          for (int yy = y0; yy <= y1; yy++) {
            float f = (fabsf(dy) > 0.001f) ? (yy - ya) / dy : 0.0f;
            f = clampVal(f, 0.0f, 1.0f);
            float x0 = Lx[i] + (Lx[i + 1] - Lx[i]) * f;
            float x1 = Rx[i] + (Rx[i + 1] - Rx[i]) * f;
            int ix0 = (int)x0, ix1 = (int)x1;
            if (ix1 >= ix0) s.drawFastHLine(ix0, yy, ix1 - ix0 + 1, face);
          }
        }
        // midrib
        const uint16_t midc = scaleRgb565(blendRgb565(blade, k.tipCol, 55, 45), 0.88f);
        for (int i = 0; i < segs; i++) {
          float u = ((float)i + 0.5f) / (float)segs;
          uint16_t mc = (u < 0.78f) ? midc : k.tipCol;
          s.drawLine((int)Cx[i], (int)Cy[i], (int)Cx[i + 1], (int)Cy[i + 1], mc);
        }
        // ruffled margins
        for (int i = 0; i < segs; i++) {
          float u = (float)(i + 1) / (float)segs;
          uint16_t ecol = (u >= 0.80f) ? k.tipCol : blade;
          s.drawLine((int)Lx[i], (int)Cy[i], (int)Lx[i + 1], (int)Cy[i + 1], ecol);
          s.drawLine((int)Rx[i], (int)Cy[i], (int)Rx[i + 1], (int)Cy[i + 1], ecol);
        }
        // rounded tip highlight
        float tipX = (Lx[segs] + Rx[segs]) * 0.5f;
        s.drawLine((int)Lx[segs], (int)Cy[segs], (int)Rx[segs], (int)Cy[segs], k.tipCol);
        s.drawPixel((int)tipX, (int)Cy[segs] - 1, scaleRgb565(neon::kCoreWhite, kReefTierBright[k.depthTier]));
        // pneumatocyst bladder near the lower blade
        if (j != 1 || straps == 2) {
          const float bu = 0.18f;
          float bsway = sinf(tSec * kw + ph2 + bu * 2.6f) * (0.8f + bu * bu * 11.0f);
          int bxx = (int)(k.x + xoff * (1.0f + bu * 0.55f) + bsway + maxHW * 0.50f);
          int byy = (int)(k.baseY - frondH * bu);
          s.drawCircle(bxx, byy, 2, k.tipCol);
          s.drawPixel(bxx - 1, byy - 1, scaleRgb565(neon::kCoreWhite, kReefTierBright[k.depthTier]));
        }
      }
    }
  }

  // ---- corals ----
  for (int ci = 0; ci < gCoralCount; ci++) {
    const CoralGroup& g = gCorals[ci];
    for (int k = 0; k < g.segCount; k++) {
      const ReefSeg& seg = gReefSegs[g.segStart + k];
      int X0 = (int)(g.baseX + (seg.x0 - g.baseX) * scale);
      int Y0 = (int)(g.baseY + (seg.y0 - g.baseY) * scale);
      int X1 = (int)(g.baseX + (seg.x1 - g.baseX) * scale);
      int Y1 = (int)(g.baseY + (seg.y1 - g.baseY) * scale);
      uint16_t c = seg.tip ? blendRgb565(seg.col, 0xFFFF, 60, 100) : seg.col;
      uint16_t glow = scaleRgb565(c, 0.24f);
      if (lvl >= neon::kGlowFull) {
        s.drawLine(X0 + 1, Y0, X1 + 1, Y1, glow);
        s.drawLine(X0 - 1, Y0, X1 - 1, Y1, glow);
      }
      s.drawLine(X0, Y0, X1, Y1, c);
      if (seg.tip) s.drawPixel(X1, Y1, scaleRgb565(neon::kCoreWhite, kReefTierBright[g.depthTier]));
    }
  }

  // ---- anemones ----
  const float swayK = clampVal(seaweedSwaySpeed, 0.2f, 2.0f);
  for (int ai = 0; ai < gAnemoneCount; ai++) {
    const Anemone& a = gAnemones[ai];
    int px = (int)(a.x - a.r), py = (int)a.y;
    for (int k = 1; k <= 5; k++) {
      float ang = 3.14159f - 3.14159f * k / 5.0f;
      int X = (int)(a.x + cosf(ang) * a.r);
      int Y = (int)(a.y - sinf(ang) * (a.r * 0.55f));
      neon::lineGlow(s, px, py, X, Y, a.col, scaleRgb565(a.col, 0.26f), a.col, lvl);
      px = X; py = Y;
    }
    for (int layer = 0; layer < (a.inner ? 2 : 1); layer++) {
      const int n = layer == 0 ? a.tentacles : (a.tentacles > 8 ? a.tentacles - 6 : a.tentacles);
      const float lr = layer == 0 ? 1.0f : 0.55f;
      uint16_t col = layer == 0 ? a.tipCol : blendRgb565(a.tipCol, 0xFFFF, 45, 100);
      for (int k = 0; k < n; k++) {
        float f = n > 1 ? (float)k / (float)(n - 1) : 0.5f;
        float ang = 3.14159f - 3.14159f * f;
        float wob = sinf(tSec * (0.45f + swayK * 0.5f) + a.phase + k * 0.62f + layer * 1.7f);
        float len1 = a.r * 1.05f * lr;
        float len2 = (a.r * 0.9f + wob * 2.0f) * lr;
        float sx = a.x + cosf(ang) * a.r * 0.45f;
        float sy = a.y - a.r * 0.35f;
        float mx = a.x + cosf(ang) * len1 + wob * 0.9f;
        float my = a.y - a.r * 0.5f - sinf(ang) * len1;
        float tx = mx + cosf(ang) * len2 * 0.55f + wob * 1.8f;
        float ty = my - sinf(ang) * len2 * 0.5f - 1.0f * lr;
        if (lvl >= neon::kGlowLite && layer == 0)
          s.drawLine((int)mx + 1, (int)my, (int)tx + 1, (int)ty, scaleRgb565(col, 0.24f));
        s.drawLine((int)sx, (int)sy, (int)mx, (int)my, a.col);
        s.drawLine((int)mx, (int)my, (int)tx, (int)ty, col);
        if (k % 2 == 0) s.drawPixel((int)tx, (int)ty, scaleRgb565(neon::kCoreWhite, kReefTierBright[a.depthTier]));
      }
    }
  }
}

void drawFlakes(TFT_eSprite& s) {
  const float t = aquariumTimeSec();
  for (int i = 0; i < MAX_FLAKES; i++) {
    if (!flakes[i].active) continue;
    int x = (int)flakes[i].x;
    int y = (int)flakes[i].y;
    uint16_t c = flakes[i].color;
    uint16_t g = scaleRgb565(c, 0.32f);
    float wig = sinf(t * 1.7f + (float)i) * 1.2f;
    int w = (int)wig;
    int r = 1 + (flakes[i].bites * 2) / 5;  // solid blob, shrinks as it is nibbled
    bool fresh = (aquariumNowMs - flakes[i].lastBiteMs) < 150UL;
    uint16_t cc = fresh ? blendRgb565(c, 0xFFFF, 60, 100) : c;
    s.fillCircle(x + w, y, r, cc);
    s.drawPixel(x + w - 1, y - r + 1, g);          // dim rim echo
    if (r >= 3) s.drawPixel(x + w + 1, y - 1, blendRgb565(cc, 0xFFFF, 55, 100));  // specular
  }
}

void drawBubbles(TFT_eSprite& s) {
  int bubbleCount = activeBubbleLimit();
  for (int i = 0; i < bubbleCount; i++) {
    if (!bubbles[i].active) continue;
    int x = (int)bubbles[i].x;
    int y = (int)bubbles[i].y;
    uint16_t c = bubbles[i].color;
    uint16_t g = scaleRgb565(c, 0.35f);
    int r = (int)(bubbles[i].r + 0.5f);
    s.drawCircle(x + 1, y, r + 1, g);
    s.drawCircle(x, y, r, c);
    if (r >= 3) s.drawCircle(x, y, r - 2, scaleRgb565(c, 0.18f));
    s.drawPixel(x - (r > 1 ? 1 : 0), y - (r - 1), c);
  }
}

static void drawFishAscii(TFT_eSprite& s) {
  s.setTextSize(1);
  s.setTextDatum(TL_DATUM);
  const float t = aquariumTimeSec();
  const float waveBase = t * FISH_SWIM_WAVE_SPEED;
  static const float waveStepSin = sinf(FISH_SWIM_WAVE_SPACING);
  static const float waveStepCos = cosf(FISH_SWIM_WAVE_SPACING);
  int fishCount = activeFishLimit();
  for (int i = 0; i < fishCount; i++) {
    Fish& f = fishPool[i];
    if (!f.active) continue;
    if (!CYBERFISH_ASCII_FISH_FULL && ((neonFishMask >> f.type) & 1)) continue;
    const char* txt = fishGlyphDrawing(f);
    const int16_t* glyphOffsets = fishGlyphOffsets(f);
    uint8_t len = fishGlyphLength(f);
    float waveAngle = waveBase + f.phase;
    float wave = sinf(waveAngle);
    float waveCos = cosf(waveAngle);
    s.setTextColor(f.renderColor);
    for (uint8_t c = 0; c < len; ++c) {
      if (txt[c] != ' ') {
        float yOffset = wave * FISH_SWIM_WAVE_AMPLITUDE;
        int charX = (int)f.x + glyphOffsets[c];
        int charY = (int)f.y + (int)(yOffset + ((yOffset >= 0.0f) ? 0.5f : -0.5f));
        s.drawChar((uint16_t)txt[c], charX, charY);
      }

      float nextWave = wave * waveStepCos + waveCos * waveStepSin;
      waveCos = waveCos * waveStepCos - wave * waveStepSin;
      wave = nextWave;
    }
  }
}

void drawFish(TFT_eSprite& s) {
#if defined(CYBERFISH_ASCII_FISH)
  drawFishAscii(s);
  return;
#else
  const float t = aquariumTimeSec();
  int fishCount = activeFishLimit();
  for (int i = 0; i < fishCount; i++) {
    Fish& f = fishPool[i];
    if (!f.active) continue;
    if (!((neonFishMask >> f.type) & 1)) continue;
    float dep = f.depthBrightness;
    int lvl = neonGlowMode;
    if (dep < 0.60f && lvl >= neon::kGlowFull) lvl = neon::kGlowLite;
    uint16_t body = scaleRgb565(f.displayColor, dep);
    uint16_t bodyGlow = scaleRgb565(f.displayColor, dep * 0.30f);
    uint16_t bodyHi = blendRgb565(body, 0xFFFF, 60, 100);
    uint16_t accBase = neon::kSpeciesAccent[clampVal(f.type, 0, 11)];
    uint16_t acc = scaleRgb565(accBase, dep);
    uint16_t accGlow = scaleRgb565(accBase, dep * 0.30f);
    uint16_t back = scaleRgb565(f.displayColor, dep * 0.22f);
    neon::drawCritter(s, neon::kFishDefs[f.type], f.x, f.y, f.phase, f.vx >= 0,
                      body, bodyGlow, bodyHi, acc, accGlow, back,
                      scaleRgb565(neon::kCoreWhite, dep), lvl, t);
  }
  drawFishAscii(s);
#endif
}

uint16_t sunfishColor(float tSec) {
  int r = 205 + (int)(42.0f * sinf(tSec * 0.18f + sunfish.colorPhase));
  int g = 78 + (int)(38.0f * sinf(tSec * 0.13f + sunfish.colorPhase + 2.1f));
  int b = 178 + (int)(58.0f * sinf(tSec * 0.16f + sunfish.colorPhase + 4.2f));
  return rgb565From888(r, g, b);
}

uint16_t cthulhuColor(float tSec) {
  int r = 8 + (int)(5.0f * sinf(tSec * 0.10f + sunfish.colorPhase));
  int g = 82 + (int)(24.0f * sinf(tSec * 0.13f + sunfish.colorPhase + 1.7f));
  int b = 34 + (int)(10.0f * sinf(tSec * 0.09f + sunfish.colorPhase + 3.1f));
  return rgb565From888(r, g, b);
}

void drawSunfishGlyph(TFT_eSprite& s, const char* glyph, int x, int y) {
  if (!glyph || glyph[0] == '\0') return;
  s.drawChar((uint16_t)glyph[0], x, y);
}

void drawCthulhu(TFT_eSprite& s, float t, int cx, int cy) {
  // Superseded by the cthulhu branch in drawSunfish(); kept as a no-op.
  (void)s; (void)t; (void)cx; (void)cy;
}

void drawSunfish(TFT_eSprite& s) {
  if (!sunfish.active) return;
  const float t = aquariumTimeSec();
  const int lvl = neonGlowMode;
  const float x = sunfish.x;
  const float y = sunfish.y;
  const float ph = sunfish.phase;
  const bool cth = sunfish.cthulhu;
  const float dep = sunfish.depth;
  const uint16_t body = scaleRgb565(cth ? neon::kCthulhuBody : neon::kSunfishBody, dep);
  const uint16_t tent = scaleRgb565(cth ? scaleRgb565(neon::kCthulhuBody, 0.65f) : neon::kSunfishTent, dep);
  const uint16_t eye = scaleRgb565(cth ? neon::kNeonRed : neon::kSunfishEye, dep);
  const uint16_t bc = blendRgb565(body, 0xFFFF, 12 + (int)(14.0f * sinf(t * 0.4f + sunfish.colorPhase)), 100);
  const uint16_t glow = scaleRgb565(bc, 0.30f);
  const uint16_t hi = blendRgb565(bc, 0xFFFF, 32, 100);
  const uint16_t tglow = scaleRgb565(tent, 0.26f);
  const uint16_t thi = blendRgb565(tent, 0xFFFF, 28, 100);
  const float bob = sinf(t * 1.2f + ph) * 1.4f;
  const float dirsign = sunfish.vx >= 0.0f ? 1.0f : -1.0f;

  if (cth) {
    // Iconic Cthulhu bust: egg-shaped crested head, heavy brow, narrow red
    // slit eyes, a drooping face-tentacle mass, bat wings and clawed arms.
    const float hx = x;
    const float hy = y + bob - 6.0f;
    const float rx = 10.0f;
    const float ry = 12.5f;
    const uint16_t wingMem = scaleRgb565(body, 0.12f);
    const uint16_t wingEdge = blendRgb565(body, tent, 55, 100);
    const uint16_t wingGlow = scaleRgb565(wingEdge, 0.28f);
    const uint16_t wingHi = blendRgb565(wingEdge, 0xFFFF, 23, 100);
    const uint16_t fill = scaleRgb565(body, 0.18f);
    const uint16_t browc = scaleRgb565(bc, 0.85f);
    const uint16_t socket = scaleRgb565(body, 0.08f);

    // ---- bat wings behind the body ----
    for (int side = -1; side <= 1; side += 2) {
      const float flap = sinf(t * 1.5f + ph + (side > 0 ? 0.0f : 0.55f)) * 2.4f;
      const float shx = hx + side * 5.5f;
      const float shy = hy + 3.0f;
      const float elx = hx + side * 14.0f;
      const float ely = hy - 10.0f - flap * 0.6f;
      const float tipx = hx + side * 22.0f;
      const float tipy = hy - 14.0f - flap;
      const float p1x = hx + side * 19.0f;
      const float p1y = hy - 2.0f - flap * 0.4f;
      const float p2x = hx + side * 13.5f;
      const float p2y = hy + 2.0f;
      const float p3x = hx + side * 8.0f;
      const float p3y = hy + 4.5f;
      const float polyX[6] = {shx, elx, tipx, p1x, p2x, p3x};
      const float polyY[6] = {shy, ely, tipy, p1y, p2y, p3y};
      float ymin = polyY[0], ymax = polyY[0];
      for (int i = 1; i < 6; i++) {
        if (polyY[i] < ymin) ymin = polyY[i];
        if (polyY[i] > ymax) ymax = polyY[i];
      }
      for (int yy = (int)floorf(ymin); yy <= (int)ceilf(ymax); yy++) {
        float xs[6];
        int cnt = 0;
        for (int i = 0; i < 6; i++) {
          const float y0 = polyY[i];
          const float y1 = polyY[(i + 1) % 6];
          if ((y0 <= yy && yy < y1) || (y1 <= yy && yy < y0)) {
            xs[cnt++] = polyX[i] + ((float)yy - y0) * (polyX[(i + 1) % 6] - polyX[i]) / (y1 - y0);
          }
        }
        for (int a = 0; a < cnt; a++)
          for (int b = a + 1; b < cnt; b++)
            if (xs[b] < xs[a]) { const float tmp = xs[a]; xs[a] = xs[b]; xs[b] = tmp; }
        for (int i = 0; i + 1 < cnt; i += 2) {
          const int xa = (int)lroundf(xs[i]);
          const int xb = (int)lroundf(xs[i + 1]);
          if (xb >= xa) s.drawFastHLine(xa, yy, xb - xa + 1, wingMem);
        }
      }
      neon::lineGlow(s, (int)lroundf(shx), (int)lroundf(shy), (int)lroundf(elx), (int)lroundf(ely), wingEdge, wingGlow, wingEdge, lvl);
      neon::lineGlow(s, (int)lroundf(elx), (int)lroundf(ely), (int)lroundf(tipx), (int)lroundf(tipy), wingEdge, wingGlow, wingEdge, lvl);
      neon::lineGlow(s, (int)lroundf(tipx), (int)lroundf(tipy), (int)lroundf(p1x), (int)lroundf(p1y), wingEdge, wingGlow, wingEdge, lvl);
      neon::lineGlow(s, (int)lroundf(p1x), (int)lroundf(p1y), (int)lroundf(p2x), (int)lroundf(p2y), wingEdge, wingGlow, wingEdge, lvl);
      neon::lineGlow(s, (int)lroundf(p2x), (int)lroundf(p2y), (int)lroundf(p3x), (int)lroundf(p3y), wingEdge, wingGlow, wingEdge, lvl);
      // wing ribs fanning from the elbow
      s.drawLine((int)lroundf(elx), (int)lroundf(ely), (int)lroundf(p1x), (int)lroundf(p1y), wingGlow);
      s.drawLine((int)lroundf(elx), (int)lroundf(ely), (int)lroundf(p2x), (int)lroundf(p2y), wingGlow);
      s.drawPixel((int)lroundf(tipx), (int)lroundf(tipy), wingHi);
    }

    // ---- torso below the head ----
    {
      const float trx = 7.0f, try_ = 6.0f;
      const int tcx = (int)lroundf(hx);
      const int tcy = (int)lroundf(hy + ry * 0.82f);
      for (int dy = -(int)try_; dy <= (int)try_; dy++) {
        const float fy = (float)dy / try_;
        const float q = 1.0f - fy * fy;
        if (q <= 0.0f) continue;
        const int hw = (int)(trx * sqrtf(q) * (1.0f - 0.18f * (fy + 1.0f) * 0.5f));
        s.drawFastHLine(tcx - hw, tcy + dy, hw * 2 + 1, fill);
      }
      float prevX = 0.0f, prevY = 0.0f;
      for (int i = 0; i <= 14; i++) {
        const float a = 6.2831853f * (float)i / 14.0f;
        const float qx = hx + cosf(a) * trx * (1.0f - 0.18f * (sinf(a) + 1.0f) * 0.5f);
        const float qy = (float)tcy + sinf(a) * try_;
        if (i > 0) neon::lineGlow(s, (int)lroundf(prevX), (int)lroundf(prevY), (int)lroundf(qx), (int)lroundf(qy), bc, glow, hi, lvl);
        prevX = qx; prevY = qy;
      }
    }

    // ---- eight curling arms from the torso ----
    for (int k = 0; k < 8; k++) {
      const float sv = ((float)k - 3.5f) / 3.5f;
      const float sideSign = (k < 4) ? -1.0f : 1.0f;
      float px = x + sv * 7.0f;
      float py = hy + ry * 0.82f + 4.5f;
      const float segLen = 3.4f + 0.4f * cosf(sv * 1.3f);
      const float curlAmt = 0.50f + 0.45f * fabsf(sv);
      for (int j = 0; j < 6; j++) {
        float ang = 1.5707964f - sv * (0.56f + 0.14f * j);
        ang += sinf(t * 1.35f + ph + k * 0.82f + j * 0.50f) * (0.08f + 0.07f * j);
        if (j >= 4) ang -= sideSign * curlAmt * ((j == 4) ? 0.65f : 1.45f);
        const float ln = segLen * ((j == 5) ? 0.84f : 1.0f);
        const float nX = px + cosf(ang) * ln;
        const float nY = py + sinf(ang) * ln;
        uint16_t tc = tent;
        uint16_t tg = tglow;
        if (j < 2) {
          tc = blendRgb565(body, tent, 74 - j * 9, 100);
          tg = scaleRgb565(tc, 0.26f);
        }
        neon::lineGlow(s, (int)lroundf(px), (int)lroundf(py), (int)lroundf(nX), (int)lroundf(nY), tc, tg, tc, lvl);
        px = nX; py = nY;
      }
      s.drawPixel((int)lroundf(px), (int)lroundf(py), thi);
    }

    // ---- clawed hands on the chest ----
    for (int side = -1; side <= 1; side += 2) {
      const float ax = hx + side * 5.5f;
      const float ay = hy + ry * 0.82f + 2.0f;
      for (int c = 0; c < 3; c++) {
        const float ca = 1.5707964f + (float)(c - 1) * 0.55f;
        s.drawLine((int)lroundf(ax), (int)lroundf(ay),
                   (int)lroundf(ax + cosf(ca) * 3.2f), (int)lroundf(ay + sinf(ca) * 3.2f), thi);
      }
    }

    // ---- egg-shaped head: narrow at the crown, wide at the jaw ----
    {
      const int icx = (int)lroundf(hx);
      const int icy = (int)lroundf(hy);
      for (int dy = -(int)ry; dy <= (int)ry; dy++) {
        const float fy = (float)dy / ry;
        const float q = 1.0f - fy * fy;
        if (q <= 0.0f) continue;
        const float shrink = 0.74f + 0.26f * (fy + 1.0f) * 0.5f;
        const int hw = (int)(rx * sqrtf(q) * shrink);
        s.drawFastHLine(icx - hw, icy + dy, hw * 2 + 1, fill);
      }
      float prevX = 0.0f, prevY = 0.0f;
      for (int i = 0; i <= 20; i++) {
        const float a = 6.2831853f * (float)i / 20.0f;
        const float fy = sinf(a);
        const float shrink = 0.74f + 0.26f * (fy + 1.0f) * 0.5f;
        const float qx = hx + cosf(a) * rx * shrink;
        const float qy = hy + fy * ry;
        if (i > 0) neon::lineGlow(s, (int)lroundf(prevX), (int)lroundf(prevY), (int)lroundf(qx), (int)lroundf(qy), bc, glow, hi, lvl);
        prevX = qx; prevY = qy;
      }
      // crown spike
      neon::lineGlow(s, (int)lroundf(hx - 1.5f), (int)lroundf(hy - ry + 1.0f),
                     (int)lroundf(hx + 1.0f), (int)lroundf(hy - ry - 3.5f), bc, glow, hi, lvl);
    }

    // ---- heavy brow ----
    neon::lineGlow(s, (int)lroundf(hx - 8.0f), (int)lroundf(hy - 6.0f), (int)lroundf(hx - 1.5f), (int)lroundf(hy - 4.0f),
                   browc, scaleRgb565(browc, 0.3f), browc, lvl);
    neon::lineGlow(s, (int)lroundf(hx + 8.0f), (int)lroundf(hy - 6.0f), (int)lroundf(hx + 1.5f), (int)lroundf(hy - 4.0f),
                   browc, scaleRgb565(browc, 0.3f), browc, lvl);

    // ---- narrow red slit eyes ----
    for (int side = -1; side <= 1; side += 2) {
      const int ex = (int)lroundf(hx + side * 4.6f);
      const int ey = (int)lroundf(hy - 2.6f);
      s.drawLine(ex - 2, ey, ex + 2, ey, eye);
      s.drawPixel(ex - 2, ey + 1, scaleRgb565(eye, 0.55f));
      s.drawPixel(ex + 2, ey - 1, scaleRgb565(eye, 0.55f));
      s.drawPixel(ex + ((dirsign > 0.0f) ? 1 : -1), ey, blendRgb565(eye, 0xFFFF, 34, 100));
      s.drawPixel(ex, ey - 1, socket);
    }

    // ---- face tentacle mass: hangs over the lower head ----
    const uint16_t faceTc = blendRgb565(body, tent, 65, 100);
    const uint16_t faceTg = scaleRgb565(faceTc, 0.28f);
    for (int k = 0; k < 6; k++) {
      const float f = ((float)k - 2.5f) * 2.4f;
      float px = hx + f;
      float py = hy + 1.5f - fabsf(f) * 0.12f;
      const int segs = (fabsf(f) < 3.0f) ? 5 : 4;
      for (int j = 0; j < segs; j++) {
        const float sw = sinf(t * 1.55f + ph + k * 0.9f + j * 0.75f) * (0.9f + j * 0.55f);
        const float nX = px + (f / 2.4f) * 0.7f + sw * 0.75f;
        const float nY = py + 2.8f;
        const uint16_t tc = (j < 2) ? faceTc : tent;
        const uint16_t tg = (j < 2) ? faceTg : tglow;
        neon::lineGlow(s, (int)lroundf(px), (int)lroundf(py), (int)lroundf(nX), (int)lroundf(nY), tc, tg, tc, lvl);
        px = nX; py = nY;
      }
      s.drawPixel((int)lroundf(px), (int)lroundf(py), thi);
    }
    return;
  }


  // Non-Cthulhu visitor of this slot: neon ocean sunfish (mola mola), side view -
  // an elongated silver oval with a clipped rear face, tall swept-back shark-like
  // dorsal and anal sails, a frilly clavus rudder, beak mouth and small eye.
  const uint16_t sfBody = blendRgb565(neon::kSeafoam, neon::kCyan, 25, 100);
  const uint16_t sfLine = blendRgb565(sfBody, 0xFFFF, 18, 100);
  const uint16_t sfHi = blendRgb565(sfBody, 0xFFFF, 48, 100);
  const uint16_t sfGlow = scaleRgb565(sfBody, 0.28f);
  const uint16_t sfTop = scaleRgb565(sfBody, 0.42f);
  const uint16_t sfBot = scaleRgb565(sfBody, 0.18f);
  const uint16_t sfFin = neon::kLilac;
  const uint16_t sfRim = blendRgb565(sfFin, 0xFFFF, 16, 100);
  const uint16_t sfFinGlow = scaleRgb565(sfFin, 0.25f);
  const uint16_t sfFinTop = scaleRgb565(sfFin, 0.50f);
  const uint16_t sfFinBot = scaleRgb565(sfFin, 0.28f);

  const float ty = y + sinf(t * 1.1f + ph) * 1.3f;
  const float sfRx = 21.5f;  // body half length
  const float sfRy = 14.5f;  // body half height
  const float sfXr = -14.0f;  // rear cut plane of the body
  const float sfQr = sqrtf(fmaxf(0.0f, 1.0f - (sfXr / sfRx) * (sfXr / sfRx)));
  const float sfYr = sfRy * sfQr;  // half height of the rear chord
  const float sfAc = acosf(fmaxf(-1.0f, fminf(1.0f, sfXr / sfRx)));

  auto sfP = [&](float fx, float fy, float& ox, float& oy) {
    ox = x + dirsign * fx;
    oy = ty + fy;
  };
  auto sfDisc = [&](float cx, float cy, float r, uint16_t col) {
    if (r <= 0.0f) {
      s.drawPixel((int)lroundf(cx), (int)lroundf(cy), col);
      return;
    }
    const int ix0 = (int)floorf(cx - r), ix1 = (int)ceilf(cx + r);
    const int iy0 = (int)floorf(cy - r), iy1 = (int)ceilf(cy + r);
    const float rr = r * r;
    for (int yy = iy0; yy <= iy1; yy++) {
      for (int xx = ix0; xx <= ix1; xx++) {
        const float ddx = (float)xx - cx;
        const float ddy = (float)yy - cy;
        if (ddx * ddx + ddy * ddy <= rr) s.drawPixel(xx, yy, col);
      }
    }
  };
  auto sfChain = [&](const float* px_, const float* py_, const float* pw_, int nSeg,
                     uint16_t ca, uint16_t cb) {
    for (int k = 0; k < nSeg; k++) {
      const float ax = px_[k], ay = py_[k], bx = px_[k + 1], by = py_[k + 1];
      const float dx = bx - ax, dy = by - ay;
      const int steps = (int)fmaxf(1.0f, ceilf(sqrtf(dx * dx + dy * dy) / 0.55f));
      for (int i = 0; i <= steps; i++) {
        const float u = (float)i / (float)steps;
        float cx, cy;
        sfP(ax + dx * u, ay + dy * u, cx, cy);
        sfDisc(cx, cy, pw_[k] + (pw_[k + 1] - pw_[k]) * u,
               blendRgb565(ca, cb, (int)lroundf((float)(k + 1) / (float)nSeg * 100.0f), 100));
      }
    }
  };
  auto sfStroke = [&](const float* px_, const float* py_, int nPts, uint16_t core,
                      uint16_t gl, uint16_t high) {
    for (int i = 0; i + 1 < nPts; i++) {
      float ax, ay, bx, by;
      sfP(px_[i], py_[i], ax, ay);
      sfP(px_[i + 1], py_[i + 1], bx, by);
      neon::lineGlow(s, (int)lroundf(ax), (int)lroundf(ay), (int)lroundf(bx), (int)lroundf(by),
                     core, gl, high, lvl);
    }
  };
  // body top profile (positive = downward half) at a head-side abscissa
  auto sfTopAt = [&](float fx) {
    return sfRy * sqrtf(fmaxf(0.0f, 1.0f - (fx / sfRx) * (fx / sfRx)));
  };

  // ---- tall swept-back dorsal and anal sails ----
  for (int side = -1; side <= 1; side += 2) {
    const float rock = sinf(t * 1.3f + ph + (side < 0 ? 0.0f : 0.7f)) * 1.6f;
    float spX[5], spY[5], spW[5];
    spX[0] = -4.5f;
    spY[0] = (float)side * sfTopAt(-4.5f) * 0.96f;
    spX[1] = -10.5f;
    spY[1] = (float)side * (sfTopAt(-10.5f) * 0.90f + 9.4f + 0.45f * rock);
    spX[2] = -16.0f;
    spY[2] = (float)side * (sfTopAt(-16.0f) * 0.70f + 17.0f + rock);
    spX[3] = -19.2f;
    spY[3] = (float)side * (sfTopAt(-19.2f) * 0.55f + 10.0f + 0.8f * rock);
    spX[4] = sfXr + 0.3f;
    spY[4] = (float)side * sfYr * 0.88f;
    spW[0] = 1.3f; spW[1] = 3.0f; spW[2] = 3.5f; spW[3] = 2.5f; spW[4] = 1.3f;
    sfChain(spX, spY, spW, 4, sfFinTop, sfFinBot);
    sfStroke(spX, spY, 5, sfRim, sfFinGlow, scaleRgb565(sfFin, 0.9f));
    for (int i = 1; i <= 3; i++) {
      const float fx = (spX[i] + spX[i - 1]) * 0.5f;
      float ax, ay, bx, by;
      sfP(fx, (float)side * sfTopAt(fx) * 0.72f, ax, ay);
      sfP(spX[i], spY[i] * 0.92f, bx, by);
      neon::lineGlow(s, (int)lroundf(ax), (int)lroundf(ay), (int)lroundf(bx), (int)lroundf(by),
                     scaleRgb565(sfFin, 0.45f), 0, 0, lvl);
    }
  }

  // ---- clavus: frilly rudder band closing the rear ----
  {
    float clX[11], clY[11], clW[11];
    for (int i = 0; i < 11; i++) {
      const float u = (float)i / 10.0f;
      clY[i] = -sfYr * 0.92f + 2.0f * sfYr * 0.92f * u;
      clX[i] = sfXr - 2.6f * sinf(3.1415927f * u) + 0.8f * sinf(4.0f * 3.1415927f * u);
      clW[i] = 2.2f;
    }
    sfChain(clX, clY, clW, 10, sfFinTop, sfFinBot);
    sfStroke(clX, clY, 11, sfRim, sfFinGlow, scaleRgb565(sfFin, 0.9f));
  }

  // ---- elongated body oval with a clipped rear face ----
  {
    const int n = 52;
    float arcX[53], arcY[53];
    for (int i = 0; i <= n; i++) {
      const float a = -sfAc + (6.2831853f - 2.0f * sfAc) * (float)i / (float)n;
      arcX[i] = sfRx * cosf(a);
      arcY[i] = -sfRy * sinf(a);
    }
    for (int ix = -(int)sfRx; ix <= (int)sfRx; ix++) {
      const float q = sqrtf(fmaxf(0.0f, 1.0f - ((float)ix / sfRx) * ((float)ix / sfRx)));
      float yt = -sfRy * q, yb = sfRy * q;
      if ((float)ix < sfXr) { yt = -sfYr; yb = sfYr; }
      for (int iy = (int)ceilf(yt); iy <= (int)floorf(yb); iy++) {
        float px, py;
        sfP((float)ix, (float)iy, px, py);
        const float fy = ((float)iy - yt) / fmaxf(1.0f, yb - yt);
        s.drawPixel((int)lroundf(px), (int)lroundf(py),
                    blendRgb565(sfTop, sfBot, (int)lroundf(fy * 100.0f), 100));
      }
    }
    sfStroke(arcX, arcY, n + 1, sfLine, sfGlow, sfHi);
    float chX[7], chY[7];
    for (int i = 0; i < 7; i++) { chX[i] = sfXr; chY[i] = -sfYr + 2.0f * sfYr * (float)i / 6.0f; }
    sfStroke(chX, chY, 7, scaleRgb565(sfLine, 0.75f), 0, 0);
    // depth seam along the rear crescent
    float snX[15], snY[15];
    for (int i = 0; i < 15; i++) {
      const float a = sfAc - 0.3f + (6.2831853f - 2.0f * sfAc + 0.6f) * (float)i / 14.0f;
      snX[i] = sfRx * 0.80f * cosf(a);
      snY[i] = -sfRy * 0.80f * sinf(a);
    }
    sfStroke(snX, snY, 15, scaleRgb565(sfBody, 0.40f), 0, 0);
  }

  // ---- small eye high on the head ----
  {
    float ex, ey;
    sfP(14.0f, -6.4f, ex, ey);
    const int iex = (int)lroundf(ex), iey = (int)lroundf(ey);
    const uint16_t sclera = blendRgb565(neon::kCyan, 0xFFFF, 70, 100);
    const uint16_t pupil = scaleRgb565(sfBody, 0.08f);
    const int dirI = (dirsign > 0.0f) ? 1 : -1;
    for (int ddx = -2; ddx <= 2; ddx++)
      for (int ddy = -2; ddy <= 2; ddy++)
        if (abs(ddx) + abs(ddy) <= 2) s.drawPixel(iex + ddx, iey + ddy, sclera);
    s.drawPixel(iex + dirI, iey, pupil);
    s.drawPixel(iex + 2 * dirI, iey, pupil);
    s.drawPixel(iex - dirI, iey - 1, scaleRgb565(neon::kCoreWhite, dep));
  }

  // ---- blunt beak mouth at the front ----
  {
    float moX[4] = {sfRx - 1.4f, sfRx - 0.3f, sfRx - 2.2f, sfRx - 6.4f};
    float moY[4] = {-1.4f, 0.7f, 3.0f, 3.9f};
    sfStroke(moX, moY, 4, scaleRgb565(sfBody, 0.30f), 0, 0);
    float mpx, mpy;
    sfP(sfRx - 0.6f, 0.4f, mpx, mpy);
    s.drawPixel((int)lroundf(mpx), (int)lroundf(mpy), sfHi);
  }

  // ---- gill slit ----
  {
    float gX[7], gY[7];
    for (int i = 0; i < 7; i++) {
      const float u = (float)i / 6.0f;
      gX[i] = 10.2f + 1.2f * sinf(3.1415927f * u);
      gY[i] = -1.4f + u * 6.4f;
    }
    sfStroke(gX, gY, 7, scaleRgb565(sfBody, 0.55f), 0, 0);
  }

  // ---- small pectoral blade ----
  {
    float pcX[3] = {8.0f, 4.6f, 1.6f};
    float pcY[3] = {3.7f, 6.4f, 5.7f};
    float pcW[3] = {1.4f, 1.8f, 0.9f};
    sfChain(pcX, pcY, pcW, 2, scaleRgb565(sfBody, 0.50f), scaleRgb565(sfBody, 0.30f));
    sfStroke(pcX, pcY, 3, scaleRgb565(sfLine, 0.8f), 0, 0);
  }

  // ---- skin speckles ----
  {
    static const float kSpots[9][2] = {{-9.0f, -7.0f}, {0.0f, -9.5f},  {9.0f, -7.0f},
                                       {-12.0f, 3.5f}, {-3.0f, 7.0f},  {7.5f, 4.5f},
                                       {-6.0f, -1.0f}, {3.0f, 0.0f},   {13.0f, 1.0f}};
    for (int i = 0; i < 9; i++) {
      const float tw = 0.5f + 0.5f * sinf(t * 1.7f + ph + (float)i * 1.1f);
      float px, py;
      sfP(kSpots[i][0], kSpots[i][1], px, py);
      s.drawPixel((int)lroundf(px), (int)lroundf(py),
                  blendRgb565(sfHi, 0xFFFF, (int)lroundf((0.25f + 0.45f * tw) * 100.0f), 100));
    }
  }

}

uint16_t seahorseColor(float tSec) {
  int r = 238 + (int)(12.0f * sinf(tSec * 0.11f + seahorses[0].phase));
  int g = 142 + (int)(18.0f * sinf(tSec * 0.16f + seahorses[0].phase + 1.4f));
  int b = 48 + (int)(12.0f * sinf(tSec * 0.13f + seahorses[0].phase + 2.8f));
  return rgb565From888(r, g, b);
}

char mirrorSeahorseGlyph(char glyph) {
  switch (glyph) {
    case '/': return '\\';
    case '\\': return '/';
    case '[': return ']';
    case ']': return '[';
    case '(': return ')';
    case ')': return '(';
    case '<': return '>';
    case '>': return '<';
    default: return glyph;
  }
}

void drawSeahorseGlyph(TFT_eSprite& s, char glyph, int x, int y) {
  s.drawChar((uint16_t)glyph, x, y);
}

static void fillSeadragonPoly(TFT_eSprite& s, const float* px, const float* py, int m,
                              uint16_t col) {
  if (m < 3) return;
  float miny = py[0], maxy = py[0];
  for (int i = 1; i < m; i++) {
    if (py[i] < miny) miny = py[i];
    if (py[i] > maxy) maxy = py[i];
  }
  int y0 = (int)floorf(miny);
  int y1 = (int)ceilf(maxy);
  if (y0 < 0) y0 = 0;
  if (y1 > SCREEN_H - 1) y1 = SCREEN_H - 1;
  for (int yy = y0; yy <= y1; yy++) {
    float xs[32];
    int cnt = 0;
    const float yf = (float)yy;
    for (int i = 0; i < m; i++) {
      const int j = (i + 1 == m) ? 0 : i + 1;
      const float ya = py[i], yb = py[j];
      if ((ya <= yf && yf < yb) || (yb <= yf && yf < ya)) {
        if (cnt < 32) xs[cnt++] = px[i] + (yf - ya) * (px[j] - px[i]) / (yb - ya);
      }
    }
    for (int a = 0; a < cnt; a++) {
      for (int b = a + 1; b < cnt; b++) {
        if (xs[b] < xs[a]) { const float tmp = xs[a]; xs[a] = xs[b]; xs[b] = tmp; }
      }
    }
    for (int i = 0; i + 1 < cnt; i += 2) {
      int xa = (int)lroundf(xs[i]);
      int xb = (int)lroundf(xs[i + 1]);
      if (xb < xa) { const int tmp = xa; xa = xb; xb = tmp; }
      if (xb < 0 || xa >= SCREEN_W) continue;
      if (xa < 0) xa = 0;
      if (xb >= SCREEN_W) xb = SCREEN_W - 1;
      s.drawFastHLine(xa, yy, xb - xa + 1, col);
    }
  }
}

static void drawSeadragonLeaf(TFT_eSprite& s, float bx, float by, float ang, float L, float W,
                              float curve, int n, uint16_t rim, uint16_t fill, uint16_t vein,
                              uint16_t hi) {
  float midx[12], midy[12], topx[12], topy[12], botx[12], boty[12];
  const float ca = cosf(ang), sa = sinf(ang);
  const float pxn = -sa, pyn = ca;
  const float kPi = 3.14159265f;
  for (int i = 0; i <= n; i++) {
    const float u = (float)i / (float)n;
    const float bend = curve * L * u * u;
    const float ax = bx + ca * L * u - sa * bend;
    const float ay = by + sa * L * u + ca * bend;
    midx[i] = ax;
    midy[i] = ay;
    float sw = sinf(kPi * powf(u, 0.85f));
    if (sw < 0.0f) sw = 0.0f;
    const float w = W * 0.5f * powf(sw, 0.95f);
    topx[i] = ax + pxn * w;
    topy[i] = ay + pyn * w;
    botx[i] = ax - pxn * w;
    boty[i] = ay - pyn * w;
  }
  float polyx[24], polyy[24];
  int m = 0;
  for (int i = 0; i <= n; i++) { polyx[m] = topx[i]; polyy[m] = topy[i]; m++; }
  for (int i = n; i >= 0; i--) { polyx[m] = botx[i]; polyy[m] = boty[i]; m++; }
  fillSeadragonPoly(s, polyx, polyy, m, fill);
  for (int i = 0; i < n; i++) {
    s.drawLine((int)lroundf(topx[i]), (int)lroundf(topy[i]),
               (int)lroundf(topx[i + 1]), (int)lroundf(topy[i + 1]), rim);
    s.drawLine((int)lroundf(botx[i]), (int)lroundf(boty[i]),
               (int)lroundf(botx[i + 1]), (int)lroundf(boty[i + 1]), rim);
  }
  int vn = (int)(n * 0.80f);
  if (vn < 1) vn = 1;
  if (vn > n) vn = n;
  for (int i = 0; i < vn; i++) {
    s.drawLine((int)lroundf(midx[i]), (int)lroundf(midy[i]),
               (int)lroundf(midx[i + 1]), (int)lroundf(midy[i + 1]), vein);
  }
  s.drawPixel((int)lroundf(midx[n]), (int)lroundf(midy[n]), hi);
}

void drawSeahorseOne(TFT_eSprite& s, const Seahorse& sh, float t) {
  // Ruby leafy seadragon: long tubular snout, crown of leaf lobes, paired
  // ruby leaves along trunk and tail, drifting in a diagonal seahorse pose.
  int lvl = neonGlowMode;
  if (lvl > neon::kGlowLite) lvl = neon::kGlowLite;  // small silhouette: keep strokes crisp
  const float x = sh.x;
  const float y = sh.y;
  const float sg = sh.facingRight ? -1.0f : 1.0f;  // local design faces left
  const float ph = sh.phase;
  const float S = 0.70f;  // compact silhouette (~33px wide)
  const float sd = sh.depth;
  const uint16_t core = scaleRgb565(neon::kSeahorseBody, sd);
  const uint16_t glow = scaleRgb565(core, 0.30f);
  const uint16_t hi = blendRgb565(core, neon::kCoreWhite, 50, 100);
  const uint16_t body_fill = scaleRgb565(core, 0.18f);
  const uint16_t rim = scaleRgb565(blendRgb565(neon::kNeonRed, neon::kCoreWhite, 30, 100), sd);
  const uint16_t leaf_fill = scaleRgb565(blendRgb565(neon::kNeonRed, neon::kCoreWhite, 10, 100), sd);
  const uint16_t vein = scaleRgb565(core, 0.62f);
  const uint16_t leaf_hi = blendRgb565(core, neon::kCoreWhite, 85, 100);

  // ---- spine: head top-left, humped trunk, curling tail tip ----
  static const float base[11][3] = {
      {-10.5f, -7.2f, 4.6f},  // head
      {-6.4f, -7.4f, 2.8f},   // neck
      {-2.2f, -6.8f, 3.0f},   // chest
      {2.2f, -5.6f, 4.2f},    // hump
      {6.2f, -3.4f, 5.2f},    // trunk
      {9.4f, 0.0f, 5.0f},     // belly
      {11.0f, 3.6f, 3.4f},    // tail root
      {12.2f, 6.6f, 2.4f},    // tail 1
      {14.2f, 9.2f, 1.8f},    // tail 2
      {17.0f, 10.8f, 1.3f},   // tail 3
      {20.0f, 11.2f, 1.0f},   // tail tip
  };
  const int n = 11;
  float wx[11], wy[11], ww[11];
  for (int i = 0; i < n; i++) {
    const float u = (float)i / (float)(n - 1);
    const float sway = sinf(t * 1.1f + ph + u * 2.0f) * 1.35f * u * u;
    wx[i] = x + sg * base[i][0] * S + sway;
    wy[i] = y + base[i][1] * S + cosf(t * 0.9f + ph + u * 1.4f) * 0.26f * u;
    ww[i] = base[i][2] * S;
  }

  // ---- tube walls: offset +-w/2 along the spine normal ----
  float lx[11], ly[11], rx[11], ry[11];
  for (int i = 0; i < n; i++) {
    const int a = (i > 0) ? i - 1 : i;
    const int b = (i < n - 1) ? i + 1 : i;
    const float txv = wx[b] - wx[a];
    const float tyv = wy[b] - wy[a];
    const float tl = sqrtf(txv * txv + tyv * tyv) + 0.0001f;
    const float nx = -tyv / tl, ny = txv / tl;
    const float hw = ww[i] * 0.5f;
    lx[i] = wx[i] + nx * hw;
    ly[i] = wy[i] + ny * hw;
    rx[i] = wx[i] - nx * hw;
    ry[i] = wy[i] - ny * hw;
  }

  // wall sample + outward normal at a fractional spine position
  auto wallAt = [&](int idx, float fr, bool dorsal, float& ox, float& oy,
                    float& nx, float& ny) {
    const int i1 = (idx + 1 < n) ? idx + 1 : n - 1;
    const float cx0 = wx[idx] + (wx[i1] - wx[idx]) * fr;
    const float cy0 = wy[idx] + (wy[i1] - wy[idx]) * fr;
    const int a = (idx > 0) ? idx - 1 : idx;
    const int b = (idx + 2 < n) ? idx + 2 : n - 1;
    const float txv = wx[b] - wx[a];
    const float tyv = wy[b] - wy[a];
    const float tl = sqrtf(txv * txv + tyv * tyv) + 0.0001f;
    float nnx = sg * (tyv / tl);
    float nny = -sg * (txv / tl);
    const float nl = sqrtf(nnx * nnx + nny * nny) + 0.0001f;
    nnx /= nl;
    nny /= nl;
    if (!dorsal) {
      nnx = -nnx;
      nny = -nny;
    }
    const float cw = ww[idx] + (ww[i1] - ww[idx]) * fr;
    nx = nnx;
    ny = nny;
    ox = cx0 + nx * cw * 0.5f;
    oy = cy0 + ny * cw * 0.5f;
  };

  // ---- leaves (drawn first, body walls on top) ----
  {
    const float tipang = atan2f(wy[n - 1] - wy[n - 2], wx[n - 1] - wx[n - 2]);
    drawSeadragonLeaf(s, wx[n - 1], wy[n - 1], tipang, 5.6f * S, 3.0f * S, 0.12f, 7,
                      rim, leaf_fill, vein, leaf_hi);
  }
  {
    static const float dors[4][8] = {
        {3, 0.0f, 11.5f, 6.2f, 0.28f, 0.16f, 0.18f, 1.1f},
        {5, 0.15f, 11.8f, 6.4f, 0.40f, 0.18f, 0.18f, 2.6f},
        {7, 0.10f, 8.6f, 4.8f, 0.46f, 0.16f, 0.16f, 4.0f},
        {9, 0.0f, 5.6f, 3.2f, 0.50f, 0.12f, 0.12f, 5.2f},
    };
    for (int k = 0; k < 4; k++) {
      float bx, by, nx, ny;
      wallAt((int)dors[k][0], dors[k][1], true, bx, by, nx, ny);
      const float sw = sinf(t * 1.5f + ph + dors[k][7]) * dors[k][5];
      const float ang = atan2f(ny, nx) + sg * (dors[k][4] + sw);
      drawSeadragonLeaf(s, bx, by, ang, dors[k][2] * S, dors[k][3] * S, dors[k][6] * sg,
                        9, rim, leaf_fill, vein, leaf_hi);
    }
  }
  {
    static const float crest[2][7] = {
        {-8.8f, -9.2f, -1.28f, 7.2f, 4.0f, 0.16f, 0.4f},
        {-6.8f, -9.4f, -0.96f, 6.0f, 3.4f, 0.14f, 1.5f},
    };
    for (int k = 0; k < 2; k++) {
      const float awx = x + sg * crest[k][0] * S;
      const float awy = y + crest[k][1] * S;
      const float aww = crest[k][2] * sg + sinf(t * 1.5f + ph + crest[k][6]) * 0.15f * sg;
      drawSeadragonLeaf(s, awx, awy, aww, crest[k][3] * S, crest[k][4] * S, crest[k][5] * sg,
                        8, rim, leaf_fill, vein, leaf_hi);
    }
  }
  {
    static const float vent[4][8] = {
        {2, 0.25f, 8.4f, 4.6f, 0.26f, 0.14f, 0.16f, 1.8f},
        {4, 0.10f, 11.0f, 6.0f, 0.34f, 0.18f, 0.18f, 3.0f},
        {6, 0.0f, 8.8f, 4.8f, 0.38f, 0.16f, 0.16f, 4.2f},
        {8, 0.0f, 6.0f, 3.4f, 0.40f, 0.12f, 0.12f, 5.4f},
    };
    for (int k = 0; k < 4; k++) {
      float bx, by, nx, ny;
      wallAt((int)vent[k][0], vent[k][1], false, bx, by, nx, ny);
      const float sw = sinf(t * 1.5f + ph + 1.0f + vent[k][7]) * vent[k][5];
      const float ang = atan2f(ny, nx) - sg * (vent[k][4] + sw);
      drawSeadragonLeaf(s, bx, by, ang, vent[k][2] * S, vent[k][3] * S, -vent[k][6] * sg,
                        9, rim, leaf_fill, vein, leaf_hi);
    }
  }
  {
    const float cbx = x + sg * (-11.8f * S);
    const float cby = y + (-6.6f * S);
    const float cang = atan2f(0.55f, -0.83f) * sg + sinf(t * 1.5f + ph + 0.8f) * 0.15f * sg;
    drawSeadragonLeaf(s, cbx, cby, cang, 6.4f * S, 3.4f * S, 0.14f * sg,
                      8, rim, leaf_fill, vein, leaf_hi);
  }

  // ---- dark body fill ----
  {
    float polyx[24], polyy[24];
    int m = 0;
    for (int i = 0; i < n; i++) { polyx[m] = lx[i]; polyy[m] = ly[i]; m++; }
    for (int i = n - 1; i >= 0; i--) { polyx[m] = rx[i]; polyy[m] = ry[i]; m++; }
    fillSeadragonPoly(s, polyx, polyy, m, body_fill);
  }

  // ---- body tube walls ----
  for (int i = 1; i < n; i++) {
    neon::lineGlow(s, (int)lroundf(lx[i - 1]), (int)lroundf(ly[i - 1]),
                   (int)lroundf(lx[i]), (int)lroundf(ly[i]), core, glow, core, lvl);
    neon::lineGlow(s, (int)lroundf(rx[i - 1]), (int)lroundf(ry[i - 1]),
                   (int)lroundf(rx[i]), (int)lroundf(ry[i]), core, glow, core, lvl);
  }
  s.drawLine((int)lroundf(lx[0]), (int)lroundf(ly[0]), (int)lroundf(rx[0]), (int)lroundf(ry[0]), core);
  s.drawLine((int)lroundf(lx[n - 1]), (int)lroundf(ly[n - 1]),
             (int)lroundf(rx[n - 1]), (int)lroundf(ry[n - 1]), hi);
  s.drawPixel((int)lroundf((lx[n - 1] + rx[n - 1]) * 0.5f),
              (int)lroundf((ly[n - 1] + ry[n - 1]) * 0.5f), scaleRgb565(neon::kCoreWhite, sd));

  // ---- snout: long slender tube, upturned white tip ----
  {
    const float sbx = x + sg * (-11.8f * S), sby = y + (-7.0f * S);
    const float stx = x + sg * (-20.6f * S), sty = y + (-5.4f * S);
    const float dx = stx - sbx, dy = sty - sby;
    const float dl = sqrtf(dx * dx + dy * dy) + 0.001f;
    const float nx = -dy / dl * 1.15f * S;
    const float ny = dx / dl * 1.15f * S;
    neon::lineGlow(s, (int)lroundf(sbx + nx), (int)lroundf(sby + ny),
                   (int)lroundf(stx + nx * 0.40f), (int)lroundf(sty + ny * 0.40f),
                   core, glow, core, lvl);
    neon::lineGlow(s, (int)lroundf(sbx - nx), (int)lroundf(sby - ny),
                   (int)lroundf(stx - nx * 0.40f), (int)lroundf(sty - ny * 0.40f),
                   core, glow, core, lvl);
    s.drawLine((int)lroundf(stx + nx * 0.40f), (int)lroundf(sty + ny * 0.40f),
               (int)lroundf(stx - nx * 0.40f), (int)lroundf(sty - ny * 0.40f), core);
    s.drawPixel((int)lroundf(stx), (int)lroundf(sty), scaleRgb565(neon::kCoreWhite, sd));
    s.drawPixel((int)lroundf(stx + sg * 0.9f), (int)lroundf(sty - 0.8f), hi);
    s.drawLine((int)lroundf(sbx + nx), (int)lroundf(sby + ny),
               (int)lroundf(sbx - nx), (int)lroundf(sby - ny), scaleRgb565(core, 0.55f));
  }

  // ---- eye ----
  {
    const float ex = x + sg * (-10.6f * S);
    const float ey = y + (-7.4f * S);
    const int iex = (int)lroundf(ex), iey = (int)lroundf(ey);
    const uint16_t sclera = scaleRgb565(blendRgb565(neon::kHotPink, neon::kCoreWhite, 55, 100), sd);
    const int dirI = (sg > 0.0f) ? 1 : -1;
    for (int ddx = -1; ddx <= 1; ddx++)
      for (int ddy = -1; ddy <= 1; ddy++)
        if (abs(ddx) + abs(ddy) <= 1)
          s.drawPixel(iex + ddx * dirI, iey + ddy, sclera);
    s.drawPixel(iex + dirI, iey, scaleRgb565(core, 0.10f));
    s.drawPixel(iex - dirI, iey - 1, scaleRgb565(neon::kCoreWhite, sd));
  }

  // ---- trunk + tail segment bands ----
  {
    const uint16_t band = scaleRgb565(core, 0.56f);
    for (int idx = 3; idx <= 5; idx++) {
      const float d0 = (idx == 4) ? 0.55f : 0.66f;
      s.drawLine((int)lroundf(wx[idx] + (lx[idx] - wx[idx]) * d0),
                 (int)lroundf(wy[idx] + (ly[idx] - wy[idx]) * d0),
                 (int)lroundf(wx[idx] + (rx[idx] - wx[idx]) * d0),
                 (int)lroundf(wy[idx] + (ry[idx] - wy[idx]) * d0), band);
    }
    const uint16_t tailBand = scaleRgb565(core, 0.48f);
    for (int i = 7; i <= 9; i++) {
      s.drawLine((int)lroundf(wx[i] + (lx[i] - wx[i]) * 0.66f),
                 (int)lroundf(wy[i] + (ly[i] - wy[i]) * 0.66f),
                 (int)lroundf(wx[i] + (rx[i] - wx[i]) * 0.66f),
                 (int)lroundf(wy[i] + (ry[i] - wy[i]) * 0.66f), tailBand);
    }
  }
}

void drawSeahorse(TFT_eSprite& s) {
  const float t = aquariumTimeSec();
  for (int si = 0; si < 2; si++) {
    if (seahorses[si].active) drawSeahorseOne(s, seahorses[si], t);
  }
}

uint16_t snailColor(float tSec) {
  int r = 228 + (int)(14.0f * sinf(tSec * 0.16f + snail.phase));
  int g = 116 + (int)(16.0f * sinf(tSec * 0.13f + snail.phase + 1.3f));
  int b = 34 + (int)(8.0f * sinf(tSec * 0.11f + snail.phase + 2.6f));
  return rgb565From888(r, g, b);
}

void drawSnail(TFT_eSprite& s) {  // crab (resident bottom crawler)
  if (!snail.active) return;
  const float t = aquariumTimeSec();
  const int lvl = neonGlowMode;
  const float x = snail.x;
  const float y = snail.y;
  const float sign = snail.facingRight ? 1.0f : -1.0f;
  const uint16_t shell = scaleRgb565(neon::kNeonRed, snail.depth);
  const uint16_t sglow = scaleRgb565(shell, 0.28f);
  const uint16_t shi = blendRgb565(shell, 0xFFFF, 45, 100);
  const uint16_t limb = scaleRgb565(neon::kPlasma, snail.depth);
  const uint16_t lglow = scaleRgb565(limb, 0.26f);
  const uint16_t lhi = blendRgb565(limb, 0xFFFF, 40, 100);
  const uint16_t eye = neon::kSunfishEye;

  const float cx = x;
  const float cy = y - 7.0f;
  const float rx = 10.5f;
  const float ry = 5.8f;

  // Carapace: dark solid dome with a neon rim
  const uint16_t fill = scaleRgb565(shell, 0.20f);
  for (int dy = -(int)ry; dy <= (int)ry; dy++) {
    float q = 1.0f - ((float)dy / ry) * ((float)dy / ry);
    if (q <= 0.0f) continue;
    int hw = (int)(rx * sqrtf(q));
    s.drawFastHLine((int)cx - hw, (int)cy + dy, 2 * hw + 1, fill);
  }
  int px = (int)(cx + rx), py = (int)cy;
  for (int i = 1; i <= 12; i++) {
    float a = 6.2831853f * (float)i / 12.0f;
    int nx = (int)(cx + cosf(a) * rx);
    int ny = (int)(cy + sinf(a) * ry);
    neon::lineGlow(s, px, py, nx, ny, shell, sglow, shi, lvl);
    px = nx; py = ny;
  }
  // top gloss arcs
  for (int ai = 0; ai < 2; ai++) {
    float a0 = (ai == 0) ? 3.50f : 4.15f;
    float a1 = (ai == 0) ? 4.05f : 4.55f;
    float qx = cx + cosf(a0) * (rx - 1.8f);
    float qy = cy + sinf(a0) * (ry - 1.8f);
    for (int k = 1; k <= 3; k++) {
      float a = a0 + (a1 - a0) * (float)k / 3.0f;
      int nx = (int)(cx + cosf(a) * (rx - 1.8f));
      int ny = (int)(cy + sinf(a) * (ry - 1.8f));
      s.drawLine((int)qx, (int)qy, nx, ny, shi);
      qx = nx; qy = ny;
    }
  }
  // shell creases + specks
  const uint16_t dim = scaleRgb565(shell, 0.55f);
  s.drawLine((int)cx, (int)(cy - 4.5f), (int)cx, (int)(cy + 4.0f), dim);
  s.drawLine((int)(cx - 3.2f), (int)(cy - 3.0f), (int)(cx - 5.0f), (int)(cy + 2.0f), dim);
  s.drawLine((int)(cx + 3.2f), (int)(cy - 3.0f), (int)(cx + 5.0f), (int)(cy + 2.0f), dim);
  for (int k = 0; k < 4; k++) {
    float sx = (k < 2 ? -1.0f : 1.0f) * (k % 2 ? 5.8f : 3.0f);
    s.drawPixel((int)(cx + sx), (int)(cy - 1.0f), shi);
  }
  s.drawPixel((int)cx, (int)(cy + 2.2f), sglow);

  // Three walking legs per side, scuttling
  const float facePhase = (sign > 0.0f) ? 0.0f : 1.57f;
  for (int side = -1; side <= 1; side += 2) {
    for (int k = 0; k < 3; k++) {
      float ph = sinf(t * 5.0f + snail.phase + k * 2.1f + side * 1.57f + facePhase);
      float ax = cx + side * (3.5f + k * 2.4f);
      float ux = (3.5f + k * 2.4f) / rx;
      float ay = cy + ry * sqrtf(1.0f - ux * ux) - 0.8f;
      float kx = ax + side * (4.0f + k * 0.6f) + ph * 0.7f + sign * ph * 0.5f;
      float ky = ay + 2.6f;
      float fx = kx + side * (1.6f + k * 0.5f) - sign * ph * 0.9f;
      float fy = y + 4.0f - (ph > 0.0f ? ph : 0.0f) * 1.4f;
      fx = clampVal(fx, cx - 16.5f, cx + 16.5f);
      neon::lineGlow(s, (int)ax, (int)ay, (int)kx, (int)ky, limb, lglow, limb, lvl);
      neon::lineGlow(s, (int)kx, (int)ky, (int)fx, (int)fy, limb, lglow, limb, lvl);
    }
  }

  // Raised claws with pinching pincers
  const float openv = 0.5f + 0.5f * sinf(t * 1.9f + snail.phase);
  for (int side = -1; side <= 1; side += 2) {
    float shx = cx + side * 8.2f, shy = cy - 0.5f;
    float elx = cx + side * 12.4f, ely = cy - 4.0f;
    float wrx = cx + side * 14.2f, wry = cy - 7.6f;
    neon::lineGlow(s, (int)shx, (int)shy, (int)elx, (int)ely, limb, lglow, limb, lvl);
    neon::lineGlow(s, (int)elx, (int)ely, (int)wrx, (int)wry, limb, lglow, limb, lvl);
    int iwx = (int)wrx, iwy = (int)wry;
    static const int8_t kPalm[5][2] = {{0, -1}, {-1, 0}, {0, 0}, {1, 0}, {0, 1}};
    for (int k = 0; k < 5; k++) s.drawPixel(iwx + kPalm[k][0], iwy + kPalm[k][1], limb);
    s.drawPixel(iwx, iwy - 1, lhi);
    float bx = wrx + side * 0.4f, by = wry - 2.0f;
    float aOut = 50.0f * 0.0174533f;
    float aIn = (63.0f + openv * 34.0f) * 0.0174533f;
    const float lenO = 6.8f, lenI = 6.0f, mid = 0.55f;
    float ox0 = bx + side * cosf(aOut + 0.15f) * lenO * mid;
    float oy0 = by - sinf(aOut + 0.15f) * lenO * mid;
    float ox1 = bx + side * cosf(aOut - 0.03f) * lenO;
    float oy1 = by - sinf(aOut - 0.03f) * lenO;
    float ix0 = bx + side * cosf(aIn - 0.10f) * lenI * mid;
    float iy0 = by - sinf(aIn - 0.10f) * lenI * mid;
    float ix1 = bx + side * cosf(aIn) * lenI;
    float iy1 = by - sinf(aIn) * lenI;
    neon::lineGlow(s, (int)bx, (int)by, (int)ox0, (int)oy0, limb, lglow, limb, lvl);
    neon::lineGlow(s, (int)ox0, (int)oy0, (int)ox1, (int)oy1, limb, lglow, limb, lvl);
    neon::lineGlow(s, (int)bx, (int)by, (int)ix0, (int)iy0, limb, lglow, limb, lvl);
    neon::lineGlow(s, (int)ix0, (int)iy0, (int)ix1, (int)iy1, limb, lglow, limb, lvl);
    s.drawPixel((int)ox1, (int)oy1, neon::kCoreWhite);
    s.drawPixel((int)ix1, (int)iy1, neon::kCoreWhite);
  }

  // Eyestalks with bright square eyes
  for (int k = -1; k <= 1; k += 2) {
    float ex = cx + k * 3.6f;
    float sway = sinf(t * 1.2f + snail.phase + k * 0.8f) * 0.7f;
    float txx = ex + k * 1.3f + sway;
    float tyy = cy - ry - 3.6f - k * 0.2f;
    neon::lineGlow(s, (int)ex, (int)(cy - ry + 0.6f), (int)txx, (int)tyy, shell, sglow, shell, lvl);
    int ix = (int)txx - 1;
    int iy = (int)tyy - 1;
    s.drawFastHLine(ix, iy, 2, eye);
    s.drawFastHLine(ix, iy + 1, 2, eye);
    s.drawPixel(ix, iy, neon::kCoreWhite);
  }

  // Mouth
  s.drawLine((int)(cx - 2.0f), (int)(cy + 3.2f), (int)cx, (int)(cy + 4.2f), dim);
  s.drawLine((int)(cx + 2.0f), (int)(cy + 3.2f), (int)cx, (int)(cy + 4.2f), dim);
}

uint16_t jellyfishColor(float tSec) {
  int r = 92 + (int)(20.0f * sinf(tSec * 0.12f + jellyfish.phase));
  int g = 188 + (int)(24.0f * sinf(tSec * 0.16f + jellyfish.phase + 1.2f));
  int b = 236 + (int)(16.0f * sinf(tSec * 0.10f + jellyfish.phase + 2.5f));
  return rgb565From888(r, g, b);
}

void drawJellyfish(TFT_eSprite& s) {
  if (!jellyfish.active) return;
  const float t = aquariumTimeSec();
  const int lvl = neonGlowMode;
  const float x = jellyfish.x;
  const float y = jellyfish.y;
  const float ph = jellyfish.phase;
  const float pul = 1.0f + 0.14f * sinf(t * 1.6f + ph);
  const float Rx = 16.0f * pul;
  const float Ry = 13.0f * pul;
  const uint16_t bell = scaleRgb565(neon::kJellyBell, jellyfish.depth);
  const uint16_t bglow = scaleRgb565(bell, 0.30f);
  const uint16_t tent = scaleRgb565(neon::kJellyTent, jellyfish.depth);

  // Outer bell dome
  int px = (int)(x - Rx), py = (int)y;
  for (int i = 1; i <= 9; i++) {
    float a = 3.14159f - 3.14159f * i / 9.0f;
    int X = (int)(x + cosf(a) * Rx);
    int Y = (int)(y - sinf(a) * Ry);
    neon::lineGlow(s, px, py, X, Y, bell, bglow, bell, lvl);
    px = X; py = Y;
  }
  // Inner dome (second wireframe shell for depth)
  int qx = (int)(x - Rx * 0.62f), qy = (int)(y - 1.0f);
  for (int i = 1; i <= 7; i++) {
    float a = 3.14159f - 3.14159f * i / 7.0f;
    int X = (int)(x + cosf(a) * Rx * 0.62f);
    int Y = (int)(y - 1.0f - sinf(a) * Ry * 0.55f);
    neon::lineGlow(s, qx, qy, X, Y, scaleRgb565(bell, 0.5f), 0, 0, neon::kGlowOff);
    qx = X; qy = Y;
  }
  // Frilled skirt
  px = (int)(x - Rx);
  for (int i = 1; i <= 7; i++) {
    int X = (int)(x - Rx + i * (2.0f * Rx) / 7.0f);
    int Y = (int)(y + sinf(t * 1.3f + ph + i * 1.25f) * 2.2f);
    neon::lineGlow(s, px, py, X, Y, bell, bglow, bell, lvl);
    px = X; py = Y;
  }
  // Trailing tentacles with unequal lengths, cyan -> violet fade
  static const float kTentLen[8] = {24.0f, 44.0f, 30.0f, 52.0f, 27.0f, 38.0f, 22.0f, 47.0f};
  for (int k = 0; k < 8; k++) {
    float bx = x - 14.0f + k * 4.0f;
    float X0 = bx, Y0 = y + 1.0f;
    int segs = (int)(kTentLen[k] / 6.0f);
    float gap = kTentLen[k] / (float)segs;
    for (int seg = 0; seg < segs; seg++) {
      float sw = sinf(t * 0.7f + ph + k * 1.05f + seg * 0.75f) * (1.0f + seg * 0.8f);
      float X1 = bx + sw;
      float Y1 = y + 1.0f + (seg + 1) * gap;
      uint16_t c = blendRgb565(tent, bell, seg * 18, 100);
      neon::lineGlow(s, (int)X0, (int)Y0, (int)X1, (int)Y1, c, scaleRgb565(c, 0.24f), c, lvl);
      X0 = X1; Y0 = Y1;
    }
  }
  // Two long oral arms
  for (int k = 0; k < 2; k++) {
    float bx = x - 3.0f + k * 6.0f;
    float X0 = bx, Y0 = y + 2.0f;
    for (int seg = 0; seg < 4; seg++) {
      float sw = sinf(t * 0.55f + ph + k * 2.2f + seg * 1.1f) * (1.6f + seg * 0.9f);
      float X1 = bx + sw;
      float Y1 = y + 2.0f + (seg + 1) * 7.5f;
      neon::lineGlow(s, (int)X0, (int)Y0, (int)X1, (int)Y1, neon::kLilac, scaleRgb565(neon::kLilac, 0.22f), neon::kLilac, lvl);
      X0 = X1; Y0 = Y1;
    }
  }
  // Gentle core lights
  s.drawPixel((int)(x - 4), (int)(y - Ry * 0.45f), neon::kCoreWhite);
  s.drawPixel((int)(x + 4), (int)(y - Ry * 0.45f), neon::kCoreWhite);
}

uint16_t squidColor(float tSec) {
  int r = 116 + (int)(22.0f * sinf(tSec * 0.20f + squid.phase));
  int g = 186 + (int)(24.0f * sinf(tSec * 0.16f + squid.phase + 2.1f));
  int b = 228 + (int)(20.0f * sinf(tSec * 0.18f + squid.phase + 4.2f));
  return rgb565From888(r, g, b);
}

void drawSquid(TFT_eSprite& s) {
  if (!squid.active) return;
  const float t = aquariumTimeSec();
  const int lvl = neonGlowMode;
  const float x = squid.x;
  const float y = squid.y;
  const float sign = squid.facingRight ? 1.0f : -1.0f;
  const uint16_t body = scaleRgb565(neon::kSquidBody, squid.depth);
  const uint16_t glow = scaleRgb565(body, 0.30f);
  const uint16_t tent = scaleRgb565(neon::kSquidTent, squid.depth);
  const uint16_t tglow = scaleRgb565(tent, 0.28f);

  // Mantle cone (tip forward)
  neon::lineGlow(s, (int)(x + 13 * sign), (int)y, (int)(x - 5 * sign), (int)(y - 5), body, glow, body, lvl);
  neon::lineGlow(s, (int)(x - 5 * sign), (int)(y - 5), (int)(x - 14 * sign), (int)(y - 1), body, glow, body, lvl);
  neon::lineGlow(s, (int)(x - 14 * sign), (int)(y - 1), (int)(x - 14 * sign), (int)(y + 1), body, glow, body, lvl);
  neon::lineGlow(s, (int)(x - 14 * sign), (int)(y + 1), (int)(x - 5 * sign), (int)(y + 5), body, glow, body, lvl);
  neon::lineGlow(s, (int)(x - 5 * sign), (int)(y + 5), (int)(x + 13 * sign), (int)y, body, glow, body, lvl);
  // Side fins
  neon::lineGlow(s, (int)(x - 8 * sign), (int)(y - 4), (int)(x - 15 * sign), (int)(y - 7), tent, tglow, tent, lvl);
  neon::lineGlow(s, (int)(x - 8 * sign), (int)(y + 4), (int)(x - 15 * sign), (int)(y + 7), tent, tglow, tent, lvl);
  // Five converging tentacles
  for (int k = 0; k < 5; k++) {
    float ang = -0.55f + k * 0.28f;
    float wig = sinf(t * 1.9f + squid.phase + k) * 1.2f;
    float bx = x + 10 * sign;
    float by = y - 3.0f + k * 1.5f;
    float tx2 = bx + cosf(ang) * 9.0f * sign;
    float ty2 = by + sinf(ang) * 9.0f + wig;
    neon::lineGlow(s, (int)bx, (int)by, (int)tx2, (int)ty2, tent, tglow, tent, lvl);
  }
  s.drawCircle((int)(x + 7 * sign), (int)y, 2, neon::kCoreWhite);
  // Jet pulse behind when bursting
  if (sinf(t * 2.0f + squid.burstPhase) > 0.35f) {
    uint16_t jc = scaleRgb565(neon::kElecBlue, 0.8f);
    neon::lineGlow(s, (int)(x - 16 * sign), (int)(y - 2), (int)(x - 21 * sign), (int)(y - 3), jc, 0, 0, lvl);
    neon::lineGlow(s, (int)(x - 16 * sign), (int)(y + 2), (int)(x - 21 * sign), (int)(y + 3), jc, 0, 0, lvl);
  }
}

void drawAsciiClockBackground(TFT_eSprite& s) {
  if (!clockVisible || clockDisplayStyle != CLOCK_STYLE_ASCII) return;

  char timeText[16];
  formatClockTimeOnly(timeText, sizeof(timeText), false);
  const AsciiClockFont& font = currentAsciiClockFont();
  int artCols = asciiClockTextCols(timeText, font);
  int artPixelW = artCols * ASCII_CLOCK_CHAR_W;
  int x = (SCREEN_W - artPixelW) / 2;
  if (x < 0) x = 0;
  int y = ASCII_CLOCK_Y;

  s.setTextFont(1);
  s.setTextSize(1);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(currentAsciiClockTextColor());

  for (int row = 0; row < font.rowCount; ++row) {
    char rowBuf[96] = "";
    for (size_t i = 0; timeText[i] != '\0'; ++i) {
      if (i > 0) {
        for (int gap = 0; gap < font.glyphGap; ++gap) appendCharSafe(rowBuf, sizeof(rowBuf), ' ');
      }
      appendAsciiClockGlyphRow(rowBuf, sizeof(rowBuf), font, asciiClockGlyphFor(font, timeText[i]), row);
    }
    if (clockFlipHorizontal) {
      mirrorClockTextInPlace(rowBuf);
    }
    trimTrailingSpaces(rowBuf);
    if (rowBuf[0] != '\0') drawUiText(s, uiT(rowBuf), x, y + row * ASCII_CLOCK_ROW_H);
  }

  s.setTextFont(2);
}

void drawMirroredSmallClock(TFT_eSprite& s, const char* line, int y) {
  if (!clockFlipSpriteReady) {
    char fallback[32];
    copySafe(fallback, sizeof(fallback), line);
    mirrorClockTextInPlace(fallback);
    s.setTextDatum(TC_DATUM);
    drawUiText(s, uiT(fallback), SCREEN_W / 2, y);
    return;
  }

  clockFlipSprite.setTextFont(2);
  clockFlipSprite.setTextSize(1);
  clockFlipSprite.setTextDatum(TL_DATUM);
  clockFlipSprite.fillSprite(CLOCK_FLIP_TRANSPARENT);
  uint16_t transparentKey = clockFlipSprite.readPixel(0, CLOCK_FLIP_SPRITE_H - 1);
  clockFlipSprite.setTextColor(currentSmallClockTextColor(), CLOCK_FLIP_TRANSPARENT);
  clockFlipSprite.drawString(line, 0, 0);

  int textW = clockFlipSprite.textWidth(line);
  if (textW <= 0) return;
  int drawW = clampVal(textW, 1, CLOCK_FLIP_SPRITE_W);
  int destX = (SCREEN_W - drawW) / 2;

  for (int py = 0; py < CLOCK_FLIP_SPRITE_H; ++py) {
    int destY = y + py;
    if (destY < 0 || destY >= SCREEN_H) continue;
    for (int px = 0; px < drawW; ++px) {
      uint16_t color = clockFlipSprite.readPixel(px, py);
      if (color != transparentKey) {
        s.drawPixel(destX + drawW - 1 - px, destY, color);
      }
    }
  }
}

void drawClock(TFT_eSprite& s) {
  if (!clockVisible || clockDisplayStyle != CLOCK_STYLE_SMALL_TEXT) return;
  char line[32];
  formatClockDisplay(line, sizeof(line));
  s.setTextSize(1);
  s.setTextDatum(TC_DATUM);
  s.setTextColor(currentSmallClockTextColor());
  int y = (clockSmallPosition == CLOCK_SMALL_TOP) ? 4 : (SCREEN_H - 18);
  if (clockFlipHorizontal) {
    drawMirroredSmallClock(s, line, y);
  } else {
    drawUiText(s, uiT(line), SCREEN_W / 2, y);
  }
}

bool hudButtonFlashActive(unsigned long untilMs) {
  return millis() < untilMs;
}

void drawHud(TFT_eSprite& s) {
  if (!hudVisible) return;
  constexpr int kHudTextYStart = 32;   // Below corners so long labels avoid H overlap
  constexpr int kHudTextLineDY = 16;   // Font 2-ish second line spacing
  constexpr int kHudTextX = 8;
  constexpr bool kShowHudHardwareStats = false;  // Re-enable when diagnosing sprite memory or PSRAM.

  s.setTextSize(1);
  s.setTextColor(TFT_WHITE, BG_COLOR);
  s.setTextDatum(TL_DATUM);

  // Draw hidden HUD chrome first.
  drawButton(s, DEBUG_BUTTON_X, CORNER_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "D", TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, BACKLIGHT_BUTTON_X, CORNER_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "B",
             backlightPanelOpen ? TFT_NAVY : TFT_WHITE, backlightPanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, CAPTURE_BUTTON_X, CORNER_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "P",
             capturePanelOpen ? TFT_NAVY : TFT_WHITE, capturePanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, WIFI_BUTTON_X, CORNER_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "W",
             wifiPanelOpen ? TFT_NAVY : TFT_WHITE, wifiPanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_CORNER_BUTTON_X, CORNER_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "S",
             settingsOpen ? TFT_NAVY : TFT_WHITE, settingsOpen ? TFT_CYAN : TFT_DARKGREEN);
  bool respawnFlash = hudButtonFlashActive(respawnButtonFlashUntilMs);
  bool seahorseFlash = hudButtonFlashActive(seahorseButtonFlashUntilMs);
  bool sunfishFlash = hudButtonFlashActive(sunfishButtonFlashUntilMs);
  bool snailFlash = hudButtonFlashActive(snailButtonFlashUntilMs);
  bool cthulhuFlash = hudButtonFlashActive(cthulhuButtonFlashUntilMs);
  bool jellyfishFlash = hudButtonFlashActive(jellyfishButtonFlashUntilMs);
  drawButton(s, SETTINGS_CORNER_BUTTON_X, RESPAWN_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "R",
             respawnFlash ? TFT_NAVY : TFT_WHITE, respawnFlash ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SEAHORSE_TEST_BUTTON_X, SEAHORSE_TEST_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "L",
             seahorseFlash ? TFT_NAVY : TFT_WHITE, seahorseFlash ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SUNFISH_TEST_BUTTON_X, SUNFISH_TEST_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "M",
             sunfishFlash ? TFT_NAVY : TFT_WHITE, sunfishFlash ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SNAIL_TEST_BUTTON_X, SNAIL_TEST_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "C",
             snailFlash ? TFT_NAVY : TFT_WHITE, snailFlash ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, CTHULHU_TEST_BUTTON_X, CTHULHU_TEST_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "U",
             cthulhuFlash ? TFT_NAVY : TFT_WHITE, cthulhuFlash ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, JELLYFISH_TEST_BUTTON_X, JELLYFISH_TEST_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "J",
             jellyfishFlash ? TFT_NAVY : TFT_WHITE, jellyfishFlash ? TFT_CYAN : TFT_DARKGREEN);
  if (SQUID_ENABLED) {
    bool squidFlash = hudButtonFlashActive(squidButtonFlashUntilMs);
    drawButton(s, SQUID_TEST_BUTTON_X, SQUID_TEST_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H, "Q",
               squidFlash ? TFT_NAVY : TFT_WHITE, squidFlash ? TFT_CYAN : TFT_DARKGREEN);
  }
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, BG_COLOR);

  char title[48];
  snprintf(title, sizeof(title), "Cyberfish %s", kSketchVersionLabel);
  drawUiText(s, uiT(title), kHudTextX, kHudTextYStart);

  char line[64];
  int visibleFish = activeFishLimit();
  if (visibleFish == fishTargetCount) {
    snprintf(line, sizeof(line), "Fish:%d  FPS:%2.1f", fishTargetCount, fps);
  } else {
    snprintf(line, sizeof(line), "Fish:%d/%d  FPS:%2.1f", visibleFish, fishTargetCount, fps);
  }
  drawUiText(s, uiT(line), kHudTextX, kHudTextYStart + kHudTextLineDY);

  if (kShowHudHardwareStats) {
    snprintf(line, sizeof(line), "Canvas:%db %dx%d", mainCanvasActualColorDepth, SCREEN_W, mainCanvasRenderHeight);
    drawUiText(s, uiT(line), kHudTextX, kHudTextYStart + kHudTextLineDY * 2);

    snprintf(line, sizeof(line), "Heap:%lu/%luK", (unsigned long)(ESP.getFreeHeap() / 1024UL),
             (unsigned long)(ESP.getHeapSize() / 1024UL));
    drawUiText(s, uiT(line), kHudTextX, kHudTextYStart + kHudTextLineDY * 3);

    uint32_t psramSize = ESP.getPsramSize();
    if (psramSize > 0) {
      snprintf(line, sizeof(line), "PSRAM:%lu/%luK", (unsigned long)(ESP.getFreePsram() / 1024UL),
               (unsigned long)(psramSize / 1024UL));
    } else {
      snprintf(line, sizeof(line), "PSRAM: none");
    }
    drawUiText(s, uiT(line), kHudTextX, kHudTextYStart + kHudTextLineDY * 4);
  }
}

void drawButton(TFT_eSprite& s, int x, int y, int w, int h, const char* label, uint16_t fg, uint16_t bg) {
  s.fillRoundRect(x, y, w, h, 4, bg);
  s.drawRoundRect(x, y, w, h, 4, fg);
  s.setTextColor(fg, bg);
  s.setTextDatum(MC_DATUM);
  drawUiText(s, uiT(label), x + w / 2, y + h / 2);
}

void drawSettingRow(TFT_eSprite& s, int rowY, const char* label, const char* value) {
  const int controlY = rowY;
  const int centerY = controlY + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), SETTINGS_PANEL_X + 12, centerY);

  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(value), SETTINGS_VALUE_RIGHT_X, centerY);

  drawButton(s, SETTINGS_MINUS_X, controlY, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, "-", TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, SETTINGS_PLUS_X, controlY, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, "+", TFT_WHITE, TFT_DARKGREEN);
}

void formatHourlyFrequency(char* buf, size_t len, int frequency) {
  if (frequency <= 0) {
    copySafe(buf, len, uiT("Off"));
    return;
  }
  if (uiLang) snprintf(buf, len, "%d/时", frequency);
  else snprintf(buf, len, "%d/hr", frequency);
}

void drawEventFrequencyRow(TFT_eSprite& s, int rowY, const char* label, int frequency) {
  char value[12];
  formatHourlyFrequency(value, sizeof(value), frequency);
  const int centerY = rowY + EVENTS_BUTTON_H / 2;

  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), EVENTS_LABEL_X, centerY);

  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(value), EVENTS_VALUE_RIGHT_X, centerY);

  drawButton(s, EVENTS_MINUS_X, rowY, EVENTS_BUTTON_W, EVENTS_BUTTON_H, "-", TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, EVENTS_PLUS_X, rowY, EVENTS_BUTTON_W, EVENTS_BUTTON_H, "+", TFT_WHITE, TFT_DARKGREEN);
}

void drawEventActionRow(TFT_eSprite& s, int rowY, const char* label, const char* actionLabel) {
  const int centerY = rowY + EVENTS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), EVENTS_LABEL_X, centerY);
  drawButton(s, EVENTS_ACTION_X, rowY, EVENTS_ACTION_W, EVENTS_BUTTON_H, actionLabel, TFT_CYAN, TFT_DARKGREEN);
}

void drawCreatureFrequencyRow(TFT_eSprite& s, int rowY, const char* label, int frequency) {
  char value[12];
  formatHourlyFrequency(value, sizeof(value), frequency);
  const int centerY = rowY + CREATURES_BUTTON_H / 2;

  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), CREATURES_LABEL_X, centerY);

  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(value), CREATURES_VALUE_RIGHT_X, centerY);

  drawButton(s, CREATURES_MINUS_X, rowY, CREATURES_BUTTON_W, CREATURES_BUTTON_H, "-", TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, CREATURES_PLUS_X, rowY, CREATURES_BUTTON_W, CREATURES_BUTTON_H, "+", TFT_WHITE, TFT_DARKGREEN);
}

void drawSettingToggleRow(TFT_eSprite& s, int rowY, const char* label, const char* leftLabel, const char* rightLabel,
                          bool leftActive, bool rightActive) {
  const int controlY = rowY;
  const int centerY = controlY + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), SETTINGS_PANEL_X + 12, centerY);

  drawButton(s, SETTINGS_MINUS_X, controlY, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, leftLabel,
             leftActive ? TFT_NAVY : TFT_WHITE, leftActive ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_PLUS_X, controlY, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, rightLabel,
             rightActive ? TFT_NAVY : TFT_WHITE, rightActive ? TFT_CYAN : TFT_DARKGREEN);
}

void drawSettingStatusRow(TFT_eSprite& s, int rowY, const char* label, const char* value) {
  const int centerY = rowY + SETTINGS_BUTTON_H / 2;
  char shortValue[18];
  formatShortText(shortValue, sizeof(shortValue), value, 14);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), SETTINGS_PANEL_X + 12, centerY);
  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(shortValue), SETTINGS_PANEL_X + SETTINGS_PANEL_W - 16, centerY);
}

void drawWifiPanelBase(TFT_eSprite& s, const char* title) {
  s.fillRoundRect(WIFI_PANEL_X, WIFI_PANEL_Y, WIFI_PANEL_W, WIFI_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(WIFI_PANEL_X, WIFI_PANEL_Y, WIFI_PANEL_W, WIFI_PANEL_H, 8, TFT_CYAN);
  s.setTextSize(1);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(title), WIFI_PANEL_X + 10, WIFI_PANEL_Y + 10);
  drawButton(s, WIFI_CLOSE_X, WIFI_CLOSE_Y, WIFI_CLOSE_W, WIFI_CLOSE_H, "X", TFT_WHITE, TFT_RED);
}

void drawWifiToggleRow(TFT_eSprite& s, int rowY, const char* label, bool offActive, bool onActive) {
  int centerY = rowY + WIFI_ROW_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), WIFI_LABEL_X, centerY);
  drawButton(s, WIFI_OFF_X, rowY, WIFI_TOGGLE_W, WIFI_ROW_H, "OFF",
             offActive ? TFT_NAVY : TFT_WHITE, offActive ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, WIFI_ON_X, rowY, WIFI_TOGGLE_W, WIFI_ROW_H, "ON",
             onActive ? TFT_NAVY : TFT_WHITE, onActive ? TFT_CYAN : TFT_DARKGREEN);
}

void drawWifiStatusRow(TFT_eSprite& s, int rowY, const char* label, const char* value) {
  char shortValue[24];
  int centerY = rowY + WIFI_ROW_H / 2;
  formatShortText(shortValue, sizeof(shortValue), value, 19);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), WIFI_LABEL_X, centerY);
  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(shortValue), WIFI_PANEL_X + WIFI_PANEL_W - 16, centerY);
}

void drawWifiActionRow(TFT_eSprite& s, int rowY, const char* label, const char* value, const char* actionLabel) {
  char shortValue[18];
  int centerY = rowY + WIFI_ROW_H / 2;
  formatShortText(shortValue, sizeof(shortValue), value, 13);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), WIFI_LABEL_X, centerY);
  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(shortValue), WIFI_VALUE_RIGHT_X, centerY);
  drawButton(s, WIFI_ACTION_X, rowY, WIFI_ACTION_W, WIFI_ROW_H, actionLabel, TFT_CYAN, TFT_DARKGREEN);
}

void drawWifiStepRow(TFT_eSprite& s, int rowY, const char* label, const char* value) {
  char shortValue[20];
  int centerY = rowY + WIFI_ROW_H / 2;
  formatShortText(shortValue, sizeof(shortValue), value, 15);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), WIFI_LABEL_X, centerY);
  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(shortValue), WIFI_VALUE_RIGHT_X, centerY);
  drawButton(s, WIFI_OFF_X, rowY, WIFI_TOGGLE_W, WIFI_ROW_H, "-", TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, WIFI_ON_X, rowY, WIFI_TOGGLE_W, WIFI_ROW_H, "+", TFT_WHITE, TFT_DARKGREEN);
}

const char* keyboardRowText(int row) {
  static const char* lowerRows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
  static const char* upperRows[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
  static const char* symbolRows[] = {"!@#$%^&*()", "-_=+[]{}", ";:'\",.<>", "/\\?|~`"};
  if (row < 0 || row >= 4) return "";
  if (keyboardMode == KEYBOARD_UPPER) return upperRows[row];
  if (keyboardMode == KEYBOARD_SYMBOLS) return symbolRows[row];
  return lowerRows[row];
}

void keyboardKeyBounds(int row, int keyIndex, int& x, int& y, int& w, int& h) {
  const char* keys = keyboardRowText(row);
  int keyCount = strlen(keys);
  int totalGap = (keyCount - 1) * WIFI_KEY_GAP;
  w = (WIFI_PANEL_W - 22 - totalGap) / keyCount;
  h = WIFI_KEY_H;
  int totalW = w * keyCount + totalGap;
  x = WIFI_PANEL_X + (WIFI_PANEL_W - totalW) / 2 + keyIndex * (w + WIFI_KEY_GAP);
  y = WIFI_KEY_START_Y + row * (WIFI_KEY_H + WIFI_KEY_GAP);
}

void drawKeyboardKeys(TFT_eSprite& s) {
  for (int row = 0; row < 4; ++row) {
    const char* keys = keyboardRowText(row);
    int keyCount = strlen(keys);
    for (int i = 0; i < keyCount; ++i) {
      int x, y, w, h;
      keyboardKeyBounds(row, i, x, y, w, h);
      char label[2] = {keys[i], '\0'};
      drawButton(s, x, y, w, h, label, TFT_WHITE, TFT_DARKGREEN);
    }
  }

  drawButton(s, WIFI_PANEL_X + 18, WIFI_KEYBOARD_SPECIAL_Y, 56, 22, keyboardMode == KEYBOARD_UPPER ? "lower" : "SHIFT",
             keyboardMode == KEYBOARD_UPPER ? TFT_NAVY : TFT_WHITE, keyboardMode == KEYBOARD_UPPER ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, WIFI_PANEL_X + 82, WIFI_KEYBOARD_SPECIAL_Y, 48, 22, keyboardMode == KEYBOARD_SYMBOLS ? "ABC" : "SYM",
             keyboardMode == KEYBOARD_SYMBOLS ? TFT_NAVY : TFT_WHITE, keyboardMode == KEYBOARD_SYMBOLS ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, WIFI_PANEL_X + 138, WIFI_KEYBOARD_SPECIAL_Y, 86, 22, "Space", TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, WIFI_PANEL_X + 232, WIFI_KEYBOARD_SPECIAL_Y, 56, 22, "Del", TFT_WHITE, TFT_DARKGREEN);
}

void drawWifiMainPanel(TFT_eSprite& s) {
  char ssidLabel[24];
  const char* shownSsid = wifiConnecting ? pendingWifiSsid : wifiSsid;
  formatShortText(ssidLabel, sizeof(ssidLabel), shownSsid[0] ? shownSsid : "(none)", 18);

  drawWifiPanelBase(s, "WiFi");
  drawWifiToggleRow(s, WIFI_ROW_START_Y, "WiFi", !wifiEnabled, wifiEnabled);
  drawWifiActionRow(s, WIFI_ROW_START_Y + WIFI_ROW_GAP, "Network", ssidLabel,
                    wifiScanInProgress ? "Wait" : "List");
  drawWifiStatusRow(s, WIFI_ROW_START_Y + WIFI_ROW_GAP * 2, "Status", wifiStatusText);
  drawWifiStatusRow(s, WIFI_ROW_START_Y + WIFI_ROW_GAP * 3, "Time", internetTimeStatus());
  drawWifiStepRow(s, WIFI_ROW_START_Y + WIFI_ROW_GAP * 4, "Timezone", currentTimezone().label);
}

void drawWifiNetworksPanel(TFT_eSprite& s) {
  drawWifiPanelBase(s, "WiFi Networks");
  if (wifiScanInProgress) {
    s.setTextDatum(MC_DATUM);
    s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
    drawUiText(s, uiT("Scanning..."), SCREEN_W / 2, WIFI_PANEL_Y + 92);
  } else if (wifiNetworkCount == 0) {
    s.setTextDatum(MC_DATUM);
    s.setTextColor(TFT_WHITE, TFT_NAVY);
    drawUiText(s, uiT("No networks found"), SCREEN_W / 2, WIFI_PANEL_Y + 84);
  } else {
    int start = wifiNetworkPage * WIFI_LIST_ROW_COUNT;
    int end = start + WIFI_LIST_ROW_COUNT;
    if (end > wifiNetworkCount) end = wifiNetworkCount;
    for (int i = start; i < end; ++i) {
      int row = i - start;
      int y = WIFI_LIST_ROW_Y + row * WIFI_LIST_ROW_H;
      char ssidShort[24];
      char rssiText[10];
      formatShortText(ssidShort, sizeof(ssidShort), wifiNetworkNames[i], wifiNetworkOpen[i] ? 15 : 18);
      snprintf(rssiText, sizeof(rssiText), "%ddB", wifiNetworkRssi[i]);
      s.fillRoundRect(WIFI_PANEL_X + 12, y, WIFI_PANEL_W - 24, WIFI_LIST_ROW_H - 2, 4, TFT_DARKGREEN);
      s.drawRoundRect(WIFI_PANEL_X + 12, y, WIFI_PANEL_W - 24, WIFI_LIST_ROW_H - 2, 4, TFT_CYAN);
      s.setTextDatum(ML_DATUM);
      s.setTextColor(TFT_WHITE, TFT_DARKGREEN);
      drawUiText(s, uiT(ssidShort), WIFI_PANEL_X + 20, y + (WIFI_LIST_ROW_H - 2) / 2);
      if (wifiNetworkOpen[i]) {
        s.setTextColor(TFT_GREENYELLOW, TFT_DARKGREEN);
        drawUiText(s, uiT("open"), WIFI_PANEL_X + 166, y + (WIFI_LIST_ROW_H - 2) / 2);
      }
      s.setTextDatum(MR_DATUM);
      s.setTextColor(TFT_CYAN, TFT_DARKGREEN);
      drawUiText(s, uiT(rssiText), WIFI_PANEL_X + WIFI_PANEL_W - 22, y + (WIFI_LIST_ROW_H - 2) / 2);
    }
  }

  int bottomY = WIFI_PANEL_Y + WIFI_PANEL_H - 30;
  drawButton(s, WIFI_PANEL_X + 18, bottomY, 58, 22, "Back", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, WIFI_PANEL_X + 84, bottomY, 58, 22, "Scan", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, WIFI_PANEL_X + 184, bottomY, 54, 22, "Prev", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, WIFI_PANEL_X + 246, bottomY, 54, 22, "Next", TFT_CYAN, TFT_DARKGREEN);
}

void drawWifiPasswordPanel(TFT_eSprite& s) {
  char title[42];
  char ssidShort[22];
  char passShort[34];
  formatShortText(ssidShort, sizeof(ssidShort), pendingWifiSsid, 15);
  formatShortText(passShort, sizeof(passShort), wifiPasswordBuffer, 29);
  snprintf(title, sizeof(title), uiLang ? "WiFi密码：%s" : "WiFi Password: %s", ssidShort);

  drawWifiPanelBase(s, title);
  s.setTextDatum(TL_DATUM);
  s.fillRoundRect(WIFI_PANEL_X + 12, WIFI_PANEL_Y + 35, WIFI_PANEL_W - 24, 22, 4, TFT_BLACK);
  s.drawRoundRect(WIFI_PANEL_X + 12, WIFI_PANEL_Y + 35, WIFI_PANEL_W - 24, 22, 4, TFT_CYAN);
  s.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
  drawUiText(s, uiT(passShort[0] ? passShort : "password"), WIFI_PANEL_X + 18, WIFI_PANEL_Y + 39);

  drawKeyboardKeys(s);
  drawButton(s, WIFI_PANEL_X + 18, WIFI_KEYBOARD_ACTION_Y, 76, 22, "Cancel", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, WIFI_PANEL_X + 226, WIFI_KEYBOARD_ACTION_Y, 76, 22, "Join", TFT_CYAN, TFT_DARKGREEN);
}

void drawWifiPanel(TFT_eSprite& s) {
  if (!wifiPanelOpen) return;
  if (wifiPanelMode == WIFI_PANEL_NETWORKS) {
    drawWifiNetworksPanel(s);
  } else if (wifiPanelMode == WIFI_PANEL_PASSWORD) {
    drawWifiPasswordPanel(s);
  } else {
    drawWifiMainPanel(s);
  }
}

void drawCaptureValueRow(TFT_eSprite& s, int rowY, const char* label, const char* value, const char* actionLabel) {
  char valueShort[22];
  formatShortText(valueShort, sizeof(valueShort), value, actionLabel && actionLabel[0] ? 15 : 20);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), CAPTURE_LABEL_X, rowY + 4);
  s.setTextDatum(TR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(valueShort), CAPTURE_VALUE_RIGHT_X, rowY + 4);
  s.setTextDatum(TL_DATUM);
  if (actionLabel && actionLabel[0]) {
    drawButton(s, CAPTURE_ACTION_X, rowY, CAPTURE_ACTION_W, CAPTURE_ROW_H, actionLabel, TFT_CYAN, TFT_DARKGREEN);
  }
}

void drawCapturePanel(TFT_eSprite& s) {
  if (!capturePanelOpen) return;
  s.fillRoundRect(CAPTURE_PANEL_X, CAPTURE_PANEL_Y, CAPTURE_PANEL_W, CAPTURE_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(CAPTURE_PANEL_X, CAPTURE_PANEL_Y, CAPTURE_PANEL_W, CAPTURE_PANEL_H, 8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Capture"), CAPTURE_PANEL_X + 10, CAPTURE_PANEL_Y + 10);
  drawButton(s, CAPTURE_CLOSE_X, CAPTURE_CLOSE_Y, CAPTURE_CLOSE_W, CAPTURE_CLOSE_H, "X", TFT_WHITE, TFT_RED);

  char fpsLabel[12];
  snprintf(fpsLabel, sizeof(fpsLabel), "%lu", captureNextSequenceIndex);
  drawCaptureValueRow(s, CAPTURE_ROW_START_Y, "SD", captureStatusText, "Check");
  drawCaptureValueRow(s, CAPTURE_ROW_START_Y + CAPTURE_ROW_GAP, "Frames", "Every frame", "Save");
  drawCaptureValueRow(s, CAPTURE_ROW_START_Y + CAPTURE_ROW_GAP * 2, "Next", fpsLabel, "");
  drawCaptureValueRow(s, CAPTURE_ROW_START_Y + CAPTURE_ROW_GAP * 3, "Last", captureLastFile[0] ? captureLastFile : "None", "");
}

void drawCaptureToast(TFT_eSprite& s) {
  unsigned long now = millis();
  if (capturePanelOpen || now >= captureToastUntilMs) return;
  const int w = 190;
  const int h = 38;
  const int x = (SCREEN_W - w) / 2;
  const int y = 32;
  s.fillRoundRect(x, y, w, h, 8, TFT_NAVY);
  s.drawRoundRect(x, y, w, h, 8, TFT_CYAN);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(captureStatusText), x + w / 2, y + h / 2);
  s.setTextDatum(TL_DATUM);
}

void drawSettingsTabs(TFT_eSprite& s) {
  bool tankActive = (activeSettingsTab == SETTINGS_TAB_TANK);
  bool seaweedActive = (activeSettingsTab == SETTINGS_TAB_SEAWEED);
  bool clockActive = (activeSettingsTab == SETTINGS_TAB_CLOCK);
  bool backgroundActive = (activeSettingsTab == SETTINGS_TAB_BACKGROUND);
  drawButton(s, SETTINGS_TANK_TAB_X, SETTINGS_TAB_Y, SETTINGS_TANK_TAB_W, SETTINGS_TAB_H, "Tank",
             tankActive ? TFT_NAVY : TFT_CYAN, tankActive ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_SEAWEED_TAB_X, SETTINGS_TAB_Y, SETTINGS_SEAWEED_TAB_W, SETTINGS_TAB_H, "Seaweed",
             seaweedActive ? TFT_NAVY : TFT_CYAN, seaweedActive ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_CLOCK_TAB_X, SETTINGS_TAB_Y, SETTINGS_CLOCK_TAB_W, SETTINGS_TAB_H, "Clock",
             clockActive ? TFT_NAVY : TFT_CYAN, clockActive ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_BACKGROUND_TAB_X, SETTINGS_TAB_Y, SETTINGS_BACKGROUND_TAB_W, SETTINGS_TAB_H, "Backgrd",
             backgroundActive ? TFT_NAVY : TFT_CYAN, backgroundActive ? TFT_CYAN : TFT_DARKGREEN);
}

void drawClockEnableStyleRow(TFT_eSprite& s) {
  const int centerY = CLOCK_ROW_1_Y + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Clock"), SETTINGS_PANEL_X + 12, centerY);

  drawButton(s, CLOCK_STYLE_BUTTON_X, CLOCK_ROW_1_Y, CLOCK_STYLE_BUTTON_W, SETTINGS_BUTTON_H, "Style",
             clockStylePanelOpen ? TFT_NAVY : TFT_CYAN, clockStylePanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_MINUS_X, CLOCK_ROW_1_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, "OFF",
             !clockVisible ? TFT_NAVY : TFT_WHITE, !clockVisible ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_PLUS_X, CLOCK_ROW_1_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, "ON",
             clockVisible ? TFT_NAVY : TFT_WHITE, clockVisible ? TFT_CYAN : TFT_DARKGREEN);
}

void drawClockSettings(TFT_eSprite& s) {
  char buf[24];
  drawClockEnableStyleRow(s);
  drawSettingToggleRow(s, CLOCK_ROW_2_Y, "Time", "Man", "Net", !clockUseInternetTime, clockUseInternetTime);
  drawSettingToggleRow(s, CLOCK_ROW_3_Y, "Format", "12h", "24h", !clockUse24Hour, clockUse24Hour);

  if (clockUseInternetTime) {
    drawSettingStatusRow(s, CLOCK_ROW_4_Y, "Internet", internetTimeStatus());
    drawSettingRow(s, CLOCK_ROW_5_Y, "Timezone", currentTimezone().label);
    return;
  }

  formatClockFieldValue(buf, sizeof(buf));
  drawSettingRow(s, CLOCK_ROW_4_Y, clockFieldName(), buf);
  drawSettingRow(s, CLOCK_ROW_5_Y, "Timezone", currentTimezone().label);
  drawButton(s, CLOCK_FIELD_PREV_X, CLOCK_FIELD_NAV_Y, CLOCK_FIELD_NAV_W, CLOCK_FIELD_NAV_H, "Prev", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, CLOCK_FIELD_NEXT_X, CLOCK_FIELD_NAV_Y, CLOCK_FIELD_NAV_W, CLOCK_FIELD_NAV_H, "Next", TFT_CYAN, TFT_DARKGREEN);
}

void drawRainbowSwatch(TFT_eSprite& s, int x, int y, int w, int h, int radius);

void drawClockStyleChoiceRow(TFT_eSprite& s, int rowY, const char* label, const char* leftLabel, const char* rightLabel,
                             bool leftActive, bool rightActive) {
  const int centerY = rowY + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), CLOCK_STYLE_LABEL_X, centerY);
  drawButton(s, CLOCK_STYLE_LEFT_X, rowY, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H, leftLabel,
             leftActive ? TFT_NAVY : TFT_WHITE, leftActive ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, CLOCK_STYLE_RIGHT_X, rowY, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H, rightLabel,
             rightActive ? TFT_NAVY : TFT_WHITE, rightActive ? TFT_CYAN : TFT_DARKGREEN);
}

void drawClockStyleColorRow(TFT_eSprite& s) {
  const int centerY = CLOCK_STYLE_ROW_4_Y + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Colour"), CLOCK_STYLE_LABEL_X, centerY);

  uint16_t color = activeClockTextColor();
  if (activeClockTextRainbowEnabled()) {
    drawRainbowSwatch(s, CLOCK_STYLE_SWATCH_X, CLOCK_STYLE_ROW_4_Y + 3, CLOCK_STYLE_SWATCH_W,
                      SETTINGS_BUTTON_H - 6, 3);
  } else {
    s.fillRoundRect(CLOCK_STYLE_SWATCH_X, CLOCK_STYLE_ROW_4_Y + 3, CLOCK_STYLE_SWATCH_W, SETTINGS_BUTTON_H - 6, 3,
                    color);
  }
  s.drawRoundRect(CLOCK_STYLE_SWATCH_X, CLOCK_STYLE_ROW_4_Y + 3, CLOCK_STYLE_SWATCH_W, SETTINGS_BUTTON_H - 6, 3,
                  (!activeClockTextRainbowEnabled() && color == TFT_WHITE) ? TFT_DARKGREY : TFT_WHITE);
  drawButton(s, CLOCK_STYLE_COLOR_BUTTON_X, CLOCK_STYLE_ROW_4_Y, CLOCK_STYLE_COLOR_BUTTON_W, SETTINGS_BUTTON_H,
             "Pick", clockColorPanelOpen ? TFT_NAVY : TFT_CYAN, clockColorPanelOpen ? TFT_CYAN : TFT_DARKGREEN);
}

void drawClockStyleFontRow(TFT_eSprite& s) {
  const int centerY = CLOCK_STYLE_ROW_2_Y + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Font"), CLOCK_STYLE_LABEL_X, centerY);

  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(currentAsciiClockFont().label), CLOCK_STYLE_FONT_VALUE_RIGHT_X, centerY);
  drawButton(s, CLOCK_STYLE_FONT_MINUS_X, CLOCK_STYLE_ROW_2_Y, CLOCK_STYLE_FONT_BUTTON_W, SETTINGS_BUTTON_H, "-",
             TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, CLOCK_STYLE_FONT_PLUS_X, CLOCK_STYLE_ROW_2_Y, CLOCK_STYLE_FONT_BUTTON_W, SETTINGS_BUTTON_H, "+",
             TFT_WHITE, TFT_DARKGREEN);
}

void drawClockColorPanel(TFT_eSprite& s) {
  if (!clockColorPanelOpen) return;

  s.fillRoundRect(CLOCK_COLOR_PANEL_X, CLOCK_COLOR_PANEL_Y, CLOCK_COLOR_PANEL_W, CLOCK_COLOR_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(CLOCK_COLOR_PANEL_X, CLOCK_COLOR_PANEL_Y, CLOCK_COLOR_PANEL_W, CLOCK_COLOR_PANEL_H, 8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Clock Colour"), CLOCK_COLOR_PANEL_X + 12, CLOCK_COLOR_PANEL_Y + 12);

  uint16_t selected = storedActiveClockTextColor();
  const int totalSwatches = BACKGROUND_COLOR_COUNT + 1;
  for (int i = 0; i < totalSwatches; ++i) {
    int col = i % CLOCK_COLOR_SWATCH_COLS;
    int row = i / CLOCK_COLOR_SWATCH_COLS;
    int x = CLOCK_COLOR_GRID_X + col * (CLOCK_COLOR_SWATCH_W + CLOCK_COLOR_SWATCH_GAP_X);
    int y = CLOCK_COLOR_GRID_Y + row * (CLOCK_COLOR_SWATCH_H + CLOCK_COLOR_SWATCH_GAP_Y);
    bool isRainbow = (i == 0);
    uint16_t swatchColor = isRainbow ? TFT_BLACK : kBackgroundColorPalette[i - 1];
    bool isSelected = isRainbow ? activeClockTextRainbowEnabled()
                                : (!activeClockTextRainbowEnabled() && swatchColor == selected);

    if (isSelected) {
      s.drawRoundRect(x - 3, y - 3, CLOCK_COLOR_SWATCH_W + 6, CLOCK_COLOR_SWATCH_H + 6, 5, TFT_WHITE);
    }
    if (isRainbow) {
      drawRainbowSwatch(s, x, y, CLOCK_COLOR_SWATCH_W, CLOCK_COLOR_SWATCH_H, 4);
    } else {
      s.fillRoundRect(x, y, CLOCK_COLOR_SWATCH_W, CLOCK_COLOR_SWATCH_H, 4, swatchColor);
    }
    s.drawRoundRect(x, y, CLOCK_COLOR_SWATCH_W, CLOCK_COLOR_SWATCH_H, 4, isSelected ? TFT_YELLOW : TFT_CYAN);
    if (!isRainbow && swatchColor == TFT_WHITE) {
      s.drawRoundRect(x + 1, y + 1, CLOCK_COLOR_SWATCH_W - 2, CLOCK_COLOR_SWATCH_H - 2, 3, TFT_DARKGREY);
    }
  }

  drawButton(s, CLOCK_COLOR_CLOSE_X, CLOCK_COLOR_CLOSE_Y, CLOCK_COLOR_CLOSE_W, CLOCK_COLOR_CLOSE_H, "X", TFT_WHITE, TFT_RED);
}

void drawRainbowSwatch(TFT_eSprite& s, int x, int y, int w, int h, int radius) {
  s.fillRoundRect(x, y, w, h, radius, TFT_BLACK);
  for (int i = 1; i < w - 1; ++i) {
    uint16_t color = colorWheel565((uint16_t)((i * 1536) / max(1, w - 2)));
    s.drawFastVLine(x + i, y + 1, h - 2, color);
  }
}

void drawBackgroundColorRow(TFT_eSprite& s, int rowY) {
  const int centerY = rowY + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Colour"), SETTINGS_PANEL_X + 12, centerY);

  if (backgroundRainbowEnabled) {
    drawRainbowSwatch(s, BACKGROUND_COLOR_SWATCH_X, rowY + 3, BACKGROUND_COLOR_SWATCH_W, SETTINGS_BUTTON_H - 6, 3);
  } else {
    s.fillRoundRect(BACKGROUND_COLOR_SWATCH_X, rowY + 3, BACKGROUND_COLOR_SWATCH_W, SETTINGS_BUTTON_H - 6, 3,
                    backgroundGradientColor);
  }
  s.drawRoundRect(BACKGROUND_COLOR_SWATCH_X, rowY + 3, BACKGROUND_COLOR_SWATCH_W, SETTINGS_BUTTON_H - 6, 3,
                  (!backgroundRainbowEnabled && backgroundGradientColor == TFT_WHITE) ? TFT_DARKGREY : TFT_WHITE);
  drawButton(s, BACKGROUND_COLOR_BUTTON_X, rowY, BACKGROUND_COLOR_BUTTON_W, SETTINGS_BUTTON_H, "Pick",
             backgroundColorPanelOpen ? TFT_NAVY : TFT_CYAN, backgroundColorPanelOpen ? TFT_CYAN : TFT_DARKGREEN);
}

bool backgroundColorPickerEditingAutoSky() {
  return activeAutoSkyColorSlot != AUTO_SKY_SLOT_NONE;
}

void drawBackgroundAutoSkyRow(TFT_eSprite& s, int rowY) {
  const int centerY = rowY + SETTINGS_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Auto Sky"), SETTINGS_PANEL_X + 12, centerY);

  if (autoSkyEnabled) {
    drawButton(s, AUTO_SKY_PICK_X, rowY, AUTO_SKY_PICK_W, SETTINGS_BUTTON_H, "Pick",
               autoSkyPanelOpen ? TFT_NAVY : TFT_CYAN, autoSkyPanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  }
  drawButton(s, SETTINGS_MINUS_X, rowY, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, "Off",
             !autoSkyEnabled ? TFT_NAVY : TFT_WHITE, !autoSkyEnabled ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, SETTINGS_PLUS_X, rowY, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H, "On",
             autoSkyEnabled ? TFT_NAVY : TFT_WHITE, autoSkyEnabled ? TFT_CYAN : TFT_DARKGREEN);
}

void drawBackgroundColorPanel(TFT_eSprite& s) {
  if (!backgroundColorPanelOpen) return;

  s.fillRoundRect(BACKGROUND_COLOR_PANEL_X, BACKGROUND_COLOR_PANEL_Y, BACKGROUND_COLOR_PANEL_W, BACKGROUND_COLOR_PANEL_H,
                  8, TFT_NAVY);
  s.drawRoundRect(BACKGROUND_COLOR_PANEL_X, BACKGROUND_COLOR_PANEL_Y, BACKGROUND_COLOR_PANEL_W, BACKGROUND_COLOR_PANEL_H,
                  8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  char title[28];
  if (backgroundColorPickerEditingAutoSky()) {
    snprintf(title, sizeof(title), "%s Colour", autoSkySlotName(activeAutoSkyColorSlot));
  } else {
    snprintf(title, sizeof(title), "Background Colour");
  }
  drawUiText(s, uiT(title), BACKGROUND_COLOR_PANEL_X + 12, BACKGROUND_COLOR_PANEL_Y + 12);

  bool includeRainbow = !backgroundColorPickerEditingAutoSky();
  uint16_t selectedColor = backgroundColorPickerEditingAutoSky() ? autoSkySlotColor(activeAutoSkyColorSlot)
                                                                 : backgroundGradientColor;
  const int totalSwatches = BACKGROUND_COLOR_COUNT + (includeRainbow ? 1 : 0);
  for (int i = 0; i < totalSwatches; ++i) {
    int col = i % BACKGROUND_COLOR_SWATCH_COLS;
    int row = i / BACKGROUND_COLOR_SWATCH_COLS;
    int x = BACKGROUND_COLOR_GRID_X + col * (BACKGROUND_COLOR_SWATCH_GRID_W + BACKGROUND_COLOR_SWATCH_GAP_X);
    int y = BACKGROUND_COLOR_GRID_Y + row * (BACKGROUND_COLOR_SWATCH_GRID_H + BACKGROUND_COLOR_SWATCH_GAP_Y);
    bool isRainbow = includeRainbow && (i == 0);
    int paletteIndex = includeRainbow ? i - 1 : i;
    uint16_t swatchColor = isRainbow ? TFT_BLACK : kBackgroundColorPalette[paletteIndex];
    bool isSelected = isRainbow ? backgroundRainbowEnabled
                                : (!backgroundRainbowEnabled && swatchColor == selectedColor);

    if (isSelected) {
      s.drawRoundRect(x - 3, y - 3, BACKGROUND_COLOR_SWATCH_GRID_W + 6, BACKGROUND_COLOR_SWATCH_GRID_H + 6, 5,
                      TFT_WHITE);
    }
    if (isRainbow) {
      drawRainbowSwatch(s, x, y, BACKGROUND_COLOR_SWATCH_GRID_W, BACKGROUND_COLOR_SWATCH_GRID_H, 4);
    } else {
      s.fillRoundRect(x, y, BACKGROUND_COLOR_SWATCH_GRID_W, BACKGROUND_COLOR_SWATCH_GRID_H, 4, swatchColor);
    }
    s.drawRoundRect(x, y, BACKGROUND_COLOR_SWATCH_GRID_W, BACKGROUND_COLOR_SWATCH_GRID_H, 4,
                    isSelected ? TFT_YELLOW : TFT_CYAN);
    if (!isRainbow && swatchColor == TFT_WHITE) {
      s.drawRoundRect(x + 1, y + 1, BACKGROUND_COLOR_SWATCH_GRID_W - 2, BACKGROUND_COLOR_SWATCH_GRID_H - 2, 3,
                      TFT_DARKGREY);
    }
  }

  drawButton(s, BACKGROUND_COLOR_CLOSE_X, BACKGROUND_COLOR_CLOSE_Y, BACKGROUND_COLOR_CLOSE_W, BACKGROUND_COLOR_CLOSE_H,
             "X", TFT_WHITE, TFT_RED);
}

void drawAutoSkyPanel(TFT_eSprite& s) {
  if (!autoSkyPanelOpen) return;

  s.fillRoundRect(AUTO_SKY_PANEL_X, AUTO_SKY_PANEL_Y, AUTO_SKY_PANEL_W, AUTO_SKY_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(AUTO_SKY_PANEL_X, AUTO_SKY_PANEL_Y, AUTO_SKY_PANEL_W, AUTO_SKY_PANEL_H, 8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Pick the colours for time of day"), AUTO_SKY_PANEL_X + 10, AUTO_SKY_PANEL_Y + 12);

  drawButton(s, AUTO_SKY_BUTTON_LEFT_X, AUTO_SKY_BUTTON_TOP_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H,
             "Sunrise", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, AUTO_SKY_BUTTON_RIGHT_X, AUTO_SKY_BUTTON_TOP_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H,
             "Day", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, AUTO_SKY_BUTTON_LEFT_X, AUTO_SKY_BUTTON_BOTTOM_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H,
             "Sunset", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, AUTO_SKY_BUTTON_RIGHT_X, AUTO_SKY_BUTTON_BOTTOM_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H,
             "Night", TFT_CYAN, TFT_DARKGREEN);
  drawButton(s, AUTO_SKY_CLOSE_X, AUTO_SKY_CLOSE_Y, AUTO_SKY_CLOSE_W, AUTO_SKY_CLOSE_H, "X", TFT_WHITE, TFT_RED);
}

void drawBacklightValueRow(TFT_eSprite& s, int rowY, const char* label, const char* value) {
  int centerY = rowY + BACKLIGHT_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), BACKLIGHT_LABEL_X, centerY);

  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(value), BACKLIGHT_VALUE_RIGHT_X, centerY);
  drawButton(s, BACKLIGHT_MINUS_X, rowY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H, "-", TFT_WHITE, TFT_DARKGREEN);
  drawButton(s, BACKLIGHT_PLUS_X, rowY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H, "+", TFT_WHITE, TFT_DARKGREEN);
}

void drawBacklightToggleRow(TFT_eSprite& s, int rowY, const char* label, const char* leftLabel, const char* rightLabel,
                            bool leftActive, bool rightActive) {
  int centerY = rowY + BACKLIGHT_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), BACKLIGHT_LABEL_X, centerY);
  drawButton(s, BACKLIGHT_MINUS_X, rowY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H, leftLabel,
             leftActive ? TFT_NAVY : TFT_WHITE, leftActive ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, BACKLIGHT_PLUS_X, rowY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H, rightLabel,
             rightActive ? TFT_NAVY : TFT_WHITE, rightActive ? TFT_CYAN : TFT_DARKGREEN);
}

void formatScheduleHour(char* out, size_t outCap, int hour) {
  hour = clampVal(hour, 0, 23);
  int displayHour = hour % 12;
  if (displayHour == 0) displayHour = 12;
  snprintf(out, outCap, "%d%s", displayHour, hour < 12 ? "am" : "pm");
}

void formatScheduleDimTime(char* out, size_t outCap) {
  if (lightScheduleDimMinutes >= 60) {
    copySafe(out, outCap, uiLang ? "1时" : "1h");
  } else if (uiLang) {
    snprintf(out, outCap, "%d分", lightScheduleDimMinutes);
  } else {
    snprintf(out, outCap, "%dm", lightScheduleDimMinutes);
  }
}

void drawLightScheduleValueRow(TFT_eSprite& s, int rowY, const char* label, const char* value) {
  int centerY = rowY + LIGHT_SCHEDULE_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT(label), LIGHT_SCHEDULE_LABEL_X, centerY);

  s.setTextDatum(MR_DATUM);
  s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
  drawUiText(s, uiT(value), LIGHT_SCHEDULE_VALUE_RIGHT_X, centerY);

  drawButton(s, LIGHT_SCHEDULE_MINUS_X, rowY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H, "-", TFT_WHITE,
             TFT_DARKGREEN);
  drawButton(s, LIGHT_SCHEDULE_PLUS_X, rowY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H, "+", TFT_WHITE,
             TFT_DARKGREEN);
}

void drawLightScheduleToggleRow(TFT_eSprite& s, int rowY) {
  int centerY = rowY + LIGHT_SCHEDULE_BUTTON_H / 2;
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Schedule"), LIGHT_SCHEDULE_LABEL_X, centerY);
  drawButton(s, LIGHT_SCHEDULE_MINUS_X, rowY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H, "OFF",
             !lightScheduleEnabled ? TFT_NAVY : TFT_WHITE, !lightScheduleEnabled ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, LIGHT_SCHEDULE_PLUS_X, rowY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H, "ON",
             lightScheduleEnabled ? TFT_NAVY : TFT_WHITE, lightScheduleEnabled ? TFT_CYAN : TFT_DARKGREEN);
}

void drawBacklightColorRow(TFT_eSprite& s, int rowY) {
  int centerY = rowY + BACKLIGHT_BUTTON_H / 2;
  uint16_t color = activeAmbientLightColor();
  bool showRainbow = (ambientLightLinkedToBackground && backgroundRainbowEnabled) ||
                     (!ambientLightLinkedToBackground && ambientLightRainbowEnabled);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Colour"), BACKLIGHT_LABEL_X, centerY);
  if (showRainbow) {
    drawRainbowSwatch(s, BACKLIGHT_COLOR_SWATCH_X, rowY + 3, BACKLIGHT_COLOR_SWATCH_W, BACKLIGHT_BUTTON_H - 6, 3);
  } else {
    s.fillRoundRect(BACKLIGHT_COLOR_SWATCH_X, rowY + 3, BACKLIGHT_COLOR_SWATCH_W, BACKLIGHT_BUTTON_H - 6, 3, color);
  }
  s.drawRoundRect(BACKLIGHT_COLOR_SWATCH_X, rowY + 3, BACKLIGHT_COLOR_SWATCH_W, BACKLIGHT_BUTTON_H - 6, 3,
                  (!showRainbow && color == TFT_WHITE) ? TFT_DARKGREY : TFT_WHITE);
  if (ambientLightLinkedToBackground) {
    s.setTextDatum(MR_DATUM);
    s.setTextColor(TFT_GREENYELLOW, TFT_NAVY);
    drawUiText(s, uiT("BG Linked"), BACKLIGHT_PANEL_X + BACKLIGHT_PANEL_W - 12, centerY);
  } else {
    drawButton(s, BACKLIGHT_ACTION_X, rowY, BACKLIGHT_ACTION_W, BACKLIGHT_BUTTON_H, "Pick",
               ambientColorPanelOpen ? TFT_NAVY : TFT_CYAN, ambientColorPanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  }
}

void drawBacklightPanel(TFT_eSprite& s) {
  if (!backlightPanelOpen) return;

  s.fillRoundRect(BACKLIGHT_PANEL_X, BACKLIGHT_PANEL_Y, BACKLIGHT_PANEL_W, BACKLIGHT_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(BACKLIGHT_PANEL_X, BACKLIGHT_PANEL_Y, BACKLIGHT_PANEL_W, BACKLIGHT_PANEL_H, 8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Backlight"), BACKLIGHT_PANEL_X + 10, BACKLIGHT_PANEL_Y + 10);

  char value[16];
  snprintf(value, sizeof(value), "%d%%", lcdBacklightBrightness);
  drawBacklightValueRow(s, BACKLIGHT_ROW_START_Y, "LCD Bright", value);
  drawBacklightToggleRow(s, BACKLIGHT_ROW_START_Y + BACKLIGHT_ROW_GAP, "Ambient", "OFF", "ON",
                         !ambientLightEnabled, ambientLightEnabled);
  snprintf(value, sizeof(value), "%d%%", ambientLightBrightness);
  drawBacklightValueRow(s, BACKLIGHT_ROW_START_Y + BACKLIGHT_ROW_GAP * 2, "Amb Bright", value);
  drawButton(s, BACKLIGHT_COLOUR_MODE_X, BACKLIGHT_BOTTOM_BUTTON_Y, BACKLIGHT_BOTTOM_BUTTON_W, BACKLIGHT_BUTTON_H,
             "Colour Mode", lightColorModePanelOpen ? TFT_NAVY : TFT_CYAN,
             lightColorModePanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, BACKLIGHT_SCHEDULE_X, BACKLIGHT_BOTTOM_BUTTON_Y, BACKLIGHT_BOTTOM_BUTTON_W, BACKLIGHT_BUTTON_H,
             "Schedule", lightSchedulePanelOpen ? TFT_NAVY : TFT_CYAN,
             lightSchedulePanelOpen ? TFT_CYAN : TFT_DARKGREEN);
  drawButton(s, BACKLIGHT_CLOSE_X, BACKLIGHT_CLOSE_Y, BACKLIGHT_CLOSE_W, BACKLIGHT_CLOSE_H, "X", TFT_WHITE, TFT_RED);
}

void drawLightColorModePanel(TFT_eSprite& s) {
  if (!lightColorModePanelOpen) return;

  s.fillRoundRect(LIGHT_COLOR_PANEL_X, LIGHT_COLOR_PANEL_Y, LIGHT_COLOR_PANEL_W, LIGHT_COLOR_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(LIGHT_COLOR_PANEL_X, LIGHT_COLOR_PANEL_Y, LIGHT_COLOR_PANEL_W, LIGHT_COLOR_PANEL_H, 8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Colour Mode"), LIGHT_COLOR_PANEL_X + 10, LIGHT_COLOR_PANEL_Y + 10);

  drawBacklightToggleRow(s, LIGHT_COLOR_ROW_START_Y, "Mode", "BG", "Pick",
                         ambientLightLinkedToBackground, !ambientLightLinkedToBackground);
  drawBacklightColorRow(s, LIGHT_COLOR_ROW_START_Y + LIGHT_COLOR_ROW_GAP);
  drawButton(s, LIGHT_COLOR_CLOSE_X, LIGHT_COLOR_CLOSE_Y, LIGHT_COLOR_CLOSE_W, LIGHT_COLOR_CLOSE_H, "X",
             TFT_WHITE, TFT_RED);
}

void drawLightSchedulePanel(TFT_eSprite& s) {
  if (!lightSchedulePanelOpen) return;

  s.fillRoundRect(LIGHT_SCHEDULE_PANEL_X, LIGHT_SCHEDULE_PANEL_Y, LIGHT_SCHEDULE_PANEL_W, LIGHT_SCHEDULE_PANEL_H, 8,
                  TFT_NAVY);
  s.drawRoundRect(LIGHT_SCHEDULE_PANEL_X, LIGHT_SCHEDULE_PANEL_Y, LIGHT_SCHEDULE_PANEL_W, LIGHT_SCHEDULE_PANEL_H, 8,
                  TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Light Schedule"), LIGHT_SCHEDULE_PANEL_X + 10, LIGHT_SCHEDULE_PANEL_Y + 10);

  drawLightScheduleToggleRow(s, LIGHT_SCHEDULE_ROW_START_Y);
  if (lightScheduleEnabled) {
    char value[16];
    formatScheduleHour(value, sizeof(value), lightScheduleStartHour);
    drawLightScheduleValueRow(s, LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP, "Start", value);
    formatScheduleHour(value, sizeof(value), lightScheduleEndHour);
    drawLightScheduleValueRow(s, LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP * 2, "End", value);
    formatScheduleDimTime(value, sizeof(value));
    drawLightScheduleValueRow(s, LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP * 3, "Dim Time", value);
    drawLightScheduleValueRow(s, LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP * 4, "Dimming",
                              lightScheduleDimmingName());
  }

  drawButton(s, LIGHT_SCHEDULE_CLOSE_X, LIGHT_SCHEDULE_CLOSE_Y, LIGHT_SCHEDULE_CLOSE_W, LIGHT_SCHEDULE_CLOSE_H, "X",
             TFT_WHITE, TFT_RED);
}

void drawAmbientColorPanel(TFT_eSprite& s) {
  if (!ambientColorPanelOpen) return;

  s.fillRoundRect(AMBIENT_COLOR_PANEL_X, AMBIENT_COLOR_PANEL_Y, AMBIENT_COLOR_PANEL_W, AMBIENT_COLOR_PANEL_H, 8,
                  TFT_NAVY);
  s.drawRoundRect(AMBIENT_COLOR_PANEL_X, AMBIENT_COLOR_PANEL_Y, AMBIENT_COLOR_PANEL_W, AMBIENT_COLOR_PANEL_H, 8,
                  TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Ambient Colour"), AMBIENT_COLOR_PANEL_X + 12, AMBIENT_COLOR_PANEL_Y + 12);

  const int totalSwatches = BACKGROUND_COLOR_COUNT + 1;
  for (int i = 0; i < totalSwatches; ++i) {
    int col = i % AMBIENT_COLOR_SWATCH_COLS;
    int row = i / AMBIENT_COLOR_SWATCH_COLS;
    int x = AMBIENT_COLOR_GRID_X + col * (AMBIENT_COLOR_SWATCH_W + AMBIENT_COLOR_SWATCH_GAP_X);
    int y = AMBIENT_COLOR_GRID_Y + row * (AMBIENT_COLOR_SWATCH_H + AMBIENT_COLOR_SWATCH_GAP_Y);
    bool isRainbow = (i == 0);
    uint16_t swatchColor = isRainbow ? TFT_BLACK : kBackgroundColorPalette[i - 1];
    bool isSelected = isRainbow ? ambientLightRainbowEnabled
                                : (!ambientLightRainbowEnabled && swatchColor == ambientLightColor);

    if (isSelected) {
      s.drawRoundRect(x - 3, y - 3, AMBIENT_COLOR_SWATCH_W + 6, AMBIENT_COLOR_SWATCH_H + 6, 5, TFT_WHITE);
    }
    if (isRainbow) {
      drawRainbowSwatch(s, x, y, AMBIENT_COLOR_SWATCH_W, AMBIENT_COLOR_SWATCH_H, 4);
    } else {
      s.fillRoundRect(x, y, AMBIENT_COLOR_SWATCH_W, AMBIENT_COLOR_SWATCH_H, 4, swatchColor);
    }
    s.drawRoundRect(x, y, AMBIENT_COLOR_SWATCH_W, AMBIENT_COLOR_SWATCH_H, 4, isSelected ? TFT_YELLOW : TFT_CYAN);
    if (!isRainbow && swatchColor == TFT_WHITE) {
      s.drawRoundRect(x + 1, y + 1, AMBIENT_COLOR_SWATCH_W - 2, AMBIENT_COLOR_SWATCH_H - 2, 3, TFT_DARKGREY);
    }
  }

  drawButton(s, AMBIENT_COLOR_CLOSE_X, AMBIENT_COLOR_CLOSE_Y, AMBIENT_COLOR_CLOSE_W, AMBIENT_COLOR_CLOSE_H, "X",
             TFT_WHITE, TFT_RED);
}

void drawClockStylePanel(TFT_eSprite& s) {
  if (!clockStylePanelOpen) return;

  s.fillRoundRect(CLOCK_STYLE_PANEL_X, CLOCK_STYLE_PANEL_Y, CLOCK_STYLE_PANEL_W, CLOCK_STYLE_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(CLOCK_STYLE_PANEL_X, CLOCK_STYLE_PANEL_Y, CLOCK_STYLE_PANEL_W, CLOCK_STYLE_PANEL_H, 8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Clock Style"), CLOCK_STYLE_PANEL_X + 12, CLOCK_STYLE_PANEL_Y + 12);

  drawClockStyleChoiceRow(s, CLOCK_STYLE_ROW_1_Y, "Style", "Small", "ASCII",
                          clockDisplayStyle == CLOCK_STYLE_SMALL_TEXT, clockDisplayStyle == CLOCK_STYLE_ASCII);

  if (clockDisplayStyle == CLOCK_STYLE_SMALL_TEXT) {
    drawClockStyleChoiceRow(s, CLOCK_STYLE_ROW_2_Y, "Position", "Top", "Bottom",
                            clockSmallPosition == CLOCK_SMALL_TOP, clockSmallPosition == CLOCK_SMALL_BOTTOM);
  } else {
    drawClockStyleFontRow(s);
  }

  drawClockStyleChoiceRow(s, CLOCK_STYLE_ROW_3_Y, "Flip Clock", "Off", "On",
                          !clockFlipHorizontal, clockFlipHorizontal);
  drawClockStyleColorRow(s);
  drawButton(s, CLOCK_STYLE_CLOSE_X, CLOCK_STYLE_CLOSE_Y, CLOCK_STYLE_CLOSE_W, CLOCK_STYLE_CLOSE_H, "X", TFT_WHITE, TFT_RED);
}

void drawSettingsPanel(TFT_eSprite& s) {
  if (!settingsOpen) return;
  int px = SETTINGS_PANEL_X, py = SETTINGS_PANEL_Y, pw = SETTINGS_PANEL_W, ph = SETTINGS_PANEL_H;
  s.fillRoundRect(px, py, pw, ph, 8, TFT_NAVY);
  s.drawRoundRect(px, py, pw, ph, 8, TFT_CYAN);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Settings"), px + 10, py + 10);

  char buf[24];
  if (activeSettingsTab == SETTINGS_TAB_TANK) {
    snprintf(buf, sizeof(buf), "%d", fishTargetCount);
    drawSettingRow(s, SETTINGS_ROW_START_Y, "Fish Population", buf);

    snprintf(buf, sizeof(buf), "%d", bubbleTargetCount);
    drawSettingRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, "Bubble Amount", buf);

    drawActionRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2, "Timed Events", "Events");
    drawSettingToggleRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 3, "Flip Display", "Off", "On",
                         !displayFlip180, displayFlip180);

    drawSettingRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 4, "Neon Glow",
                   kNeonGlowNames[clampVal(neonGlowMode, 0, 2)]);
  } else if (activeSettingsTab == SETTINGS_TAB_SEAWEED) {
    snprintf(buf, sizeof(buf), "%.2f", seaweedSwaySpeed);
    drawSettingRow(s, SETTINGS_ROW_START_Y, "Sway", buf);

    snprintf(buf, sizeof(buf), "%.2f", seaweedLength);
    drawSettingRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, "Length", buf);

    snprintf(buf, sizeof(buf), "%.2f", seaweedLengthRandomness);
    drawSettingRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2, "Length Rand", buf);
  } else if (activeSettingsTab == SETTINGS_TAB_CLOCK) {
    drawClockSettings(s);
  } else {
    drawSettingRow(s, SETTINGS_ROW_START_Y, "Style", backgroundStyleName());
    if (backgroundUsesGradientColor() && !autoSkyEnabled) {
      drawBackgroundColorRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP);
    } else if (backgroundStyle == BACKGROUND_STYLE_FLOWERS && !autoSkyEnabled) {
      drawActionRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, "Flowers", "Randomize");
    }
    drawBackgroundAutoSkyRow(s, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2);
  }

  drawButton(s, SETTINGS_LANG_X, SETTINGS_CLOSE_Y, SETTINGS_LANG_W, SETTINGS_CLOSE_H,
             uiLang ? "EN" : "\xE4\xB8\xAD\xE6\x96\x87", TFT_WHITE, TFT_DARKCYAN);
  drawButton(s, SETTINGS_CLOSE_X, SETTINGS_CLOSE_Y, SETTINGS_CLOSE_W, SETTINGS_CLOSE_H, "X", TFT_WHITE, TFT_RED);
  drawSettingsTabs(s);
}

void drawEventsPanel(TFT_eSprite& s) {
  if (!eventsPanelOpen) return;

  s.fillRoundRect(EVENTS_PANEL_X, EVENTS_PANEL_Y, EVENTS_PANEL_W, EVENTS_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(EVENTS_PANEL_X, EVENTS_PANEL_Y, EVENTS_PANEL_W, EVENTS_PANEL_H, 8, TFT_CYAN);
  s.setTextSize(1);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Timed Events"), EVENTS_PANEL_X + 12, EVENTS_PANEL_Y + 12);

  drawEventFrequencyRow(s, EVENTS_ROW_START_Y, "Auto Feed", autoFeedFrequency);
  drawEventActionRow(s, EVENTS_ROW_START_Y + EVENTS_ROW_GAP, "Creatures", "Open");

  drawButton(s, EVENTS_CLOSE_X, EVENTS_CLOSE_Y, EVENTS_CLOSE_W, EVENTS_CLOSE_H, "X", TFT_WHITE, TFT_RED);
}

void drawCreaturesPanel(TFT_eSprite& s) {
  if (!creaturesPanelOpen) return;

  s.fillRoundRect(CREATURES_PANEL_X, CREATURES_PANEL_Y, CREATURES_PANEL_W, CREATURES_PANEL_H, 8, TFT_NAVY);
  s.drawRoundRect(CREATURES_PANEL_X, CREATURES_PANEL_Y, CREATURES_PANEL_W, CREATURES_PANEL_H, 8, TFT_CYAN);
  s.setTextSize(1);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_WHITE, TFT_NAVY);
  drawUiText(s, uiT("Creature Events"), CREATURES_PANEL_X + 12, CREATURES_PANEL_Y + 12);

  drawCreatureFrequencyRow(s, CREATURES_ROW_START_Y, "Sunfish", sunfishFrequency);
  drawCreatureFrequencyRow(s, CREATURES_ROW_START_Y + CREATURES_ROW_GAP, "Seadragon", seahorseFrequency);
  drawCreatureFrequencyRow(s, CREATURES_ROW_START_Y + CREATURES_ROW_GAP * 2, "Crab", snailFrequency);
  drawCreatureFrequencyRow(s, CREATURES_ROW_START_Y + CREATURES_ROW_GAP * 3, "Jellyfish", jellyfishFrequency);

  drawButton(s, CREATURES_CLOSE_X, CREATURES_CLOSE_Y, CREATURES_CLOSE_W, CREATURES_CLOSE_H, "X", TFT_WHITE, TFT_RED);
}

void serviceCaptureAfterDraw(TFT_eSprite& s) {
  if (!captureSequenceEnabled) return;
  saveNextCaptureFrame(s, true, false);
}

void drawSceneLayers(TFT_eSprite& s, bool captureEnabledForSurface, bool drawBackgroundLayer = true,
                     bool drawCaptureUi = true) {
  float tSec = aquariumTimeSec();
  if (drawBackgroundLayer) {
    drawBackground(s, tSec);
  } else {
    clearRenderSurface(s);
  }
  drawAsciiClockBackground(s);
  drawFarTerrain(s);
  drawBackKelp(s, tSec);
  drawSnail(s);
  drawSeaweed(s, tSec);
  drawBubbles(s);
  drawFlakes(s);
  drawFish(s);
  drawJellyfish(s);
  if (SQUID_ENABLED) drawSquid(s);
  drawSunfish(s);
  drawSeahorse(s);
  drawForeTerrain(s);
  drawForeReef(s, tSec);
  drawClock(s);
  drawHud(s);
  drawSettingsPanel(s);
  drawEventsPanel(s);
  drawCreaturesPanel(s);
  drawClockStylePanel(s);
  drawClockColorPanel(s);
  drawAutoSkyPanel(s);
  drawBackgroundColorPanel(s);
  drawBacklightPanel(s);
  drawLightColorModePanel(s);
  drawLightSchedulePanel(s);
  drawAmbientColorPanel(s);
  drawWifiPanel(s);
  if (captureEnabledForSurface) serviceCaptureAfterDraw(s);
  if (drawCaptureUi) {
    drawCapturePanel(s);
    drawCaptureToast(s);
  }
}

void endCaptureSdSession() {
  SD.end();
  captureSdReady = false;
  restoreTftBus();
}

void restoreMainCanvasAfterSlowCapture() {
  canvas.deleteSprite();
  stripRenderActive = false;
  stripRenderY = 0;
  mainCanvasActualColorDepth = 0;
  mainCanvasRenderHeight = SCREEN_H;
  spriteReady = allocateMainCanvas();
  if (spriteReady && gradientBandCache == nullptr) {
    allocateGradientBandCache();
  } else if (!spriteReady) {
    setCaptureStatus("Sprite restore failed", true);
  }
}

bool saveCaptureFrameSlowBmp(bool sequence, bool showToast) {
  setCaptureStatus(sequence ? "Saving seq..." : "Saving BMP...", showToast);

  freeRenderBuffersForCaptureSd(!sequence);

  if (!ensureCaptureSdReady()) {
    endCaptureSdSession();
    restoreMainCanvasAfterSlowCapture();
    return false;
  }

  char path[48];
  unsigned long& index = sequence ? captureNextSequenceIndex : captureNextImageIndex;
  if (!sequence) index = findNextCaptureIndex(false, index);
  capturePath(path, sizeof(path), sequence, index);

  File file = SD.open(path, FILE_WRITE);
  if (!file) {
    setCaptureStatus("File open failed", showToast);
    if (sequence) captureSequenceEnabled = false;
    capturePanelOpen = true;
    endCaptureSdSession();
    restoreMainCanvasAfterSlowCapture();
    return false;
  }

  int captureStripH = clampVal(CAPTURE_RENDER_STRIP_H, 1, SCREEN_H);
  canvas.setColorDepth(16);
  if (canvas.createSprite(SCREEN_W, captureStripH) == nullptr) {
    file.close();
    setCaptureStatus("Capture sprite failed", showToast);
    endCaptureSdSession();
    restoreMainCanvasAfterSlowCapture();
    return false;
  }

  writeBmpHeader(file);

  bool ok = true;
  for (int stripBottom = SCREEN_H; stripBottom > 0 && ok; stripBottom -= captureStripH) {
    int stripY = max(0, stripBottom - captureStripH);
    int stripH = stripBottom - stripY;
    stripRenderActive = true;
    stripRenderY = stripY;
    applyRenderViewport(canvas);
    drawSceneLayers(canvas, false, true, false);
    stripRenderActive = false;
    canvas.resetViewport();

    for (int localY = stripH - 1; localY >= 0; --localY) {
      if (!writeBmpSpriteRow(file, canvas, localY)) {
        ok = false;
        break;
      }
    }
    yield();
  }

  file.close();
  endCaptureSdSession();

  if (ok) {
    index++;
    copySafe(captureLastFile, sizeof(captureLastFile), path);
    char status[48];
    snprintf(status, sizeof(status), "Saved %s", strrchr(path, '/') ? strrchr(path, '/') + 1 : path);
    setCaptureStatus(status, showToast);
  } else {
    setCaptureStatus("Write failed", showToast);
    if (sequence) captureSequenceEnabled = false;
    capturePanelOpen = true;
  }

  restoreMainCanvasAfterSlowCapture();
  return ok;
}

bool saveSingleCaptureSlowBmp(bool showToast) {
  return saveCaptureFrameSlowBmp(false, showToast);
}

void serviceSerialShot() {
  while (Serial.available()) {
    if (Serial.read() != 'K') continue;
    if (!spriteReady || mainCanvasActualColorDepth != 16) {
      Serial.printf("AQSHOT ERR %d %d %d\n", (int)spriteReady, mainCanvasActualColorDepth,
                    mainCanvasRenderHeight);
      continue;
    }
    Serial.printf("AQSHOT %d %d 16\n", SCREEN_W, SCREEN_H);
    const size_t rowBytes = (size_t)SCREEN_W * 2;
    if (mainCanvasRenderHeight >= SCREEN_H) {
      const uint8_t* px = (const uint8_t*)canvas.getPointer();
      for (int y = 0; y < SCREEN_H; y++) {
        Serial.write(px + (size_t)y * rowBytes, rowBytes);
        if ((y & 15) == 15) yield();
      }
    } else {
      // strip surface: re-render each strip (same clock) and stream it, like the BMP export
      const int stripH = mainCanvasRenderHeight;
      for (int stripY = 0; stripY < SCREEN_H; stripY += stripH) {
        const int h = min(stripH, SCREEN_H - stripY);
        stripRenderActive = true;
        stripRenderY = stripY;
        applyRenderViewport(canvas);
        drawSceneLayers(canvas, false, true, false);
        stripRenderActive = false;
        canvas.resetViewport();
        const uint8_t* px = (const uint8_t*)canvas.getPointer();
        for (int y = 0; y < h; y++) {
          Serial.write(px + (size_t)y * rowBytes, rowBytes);
          if ((y & 15) == 15) yield();
        }
        yield();
      }
    }
    Serial.flush();
    Serial.println("AQSHOT END");
  }
}

void renderFrame() {
  if (!spriteReady) return;

  if (mainCanvasActualColorDepth == MAIN_SPRITE_COLOR_DEPTH && mainCanvasRenderHeight > 0 &&
      mainCanvasRenderHeight < SCREEN_H) {
    for (int y = 0; y < SCREEN_H; y += mainCanvasRenderHeight) {
      int stripH = min(mainCanvasRenderHeight, SCREEN_H - y);
      stripRenderActive = true;
      stripRenderY = y;
      applyRenderViewport(canvas);
      drawSceneLayers(canvas, false);
      stripRenderActive = false;
      canvas.resetViewport();
      canvas.pushSprite(DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y + y, 0, 0, SCREEN_W, stripH);
    }
    if (captureSequenceEnabled) {
      saveCaptureFrameSlowBmp(true, false);
    }
    if (captureSinglePending) {
      captureSinglePending = false;
      saveSingleCaptureSlowBmp(true);
    }
    return;
  }

  applyRenderViewport(canvas);
  drawSceneLayers(canvas, false);
  canvas.pushSprite(DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y);
  if (captureSequenceEnabled) {
    saveCaptureFrameSlowBmp(true, false);
  }
  if (captureSinglePending) {
    captureSinglePending = false;
    saveSingleCaptureSlowBmp(true);
  }
}

// ------------------------------ Input Handling -------------------------------
bool inside(int x, int y, int rx, int ry, int rw, int rh) {
  return (x >= rx && x < rx + rw && y >= ry && y < ry + rh);
}

void handleWifiPasswordTouch(int x, int y) {
  for (int row = 0; row < 4; ++row) {
    const char* keys = keyboardRowText(row);
    int keyCount = strlen(keys);
    for (int i = 0; i < keyCount; ++i) {
      int keyX, keyY, keyW, keyH;
      keyboardKeyBounds(row, i, keyX, keyY, keyW, keyH);
      if (inside(x, y, keyX, keyY, keyW, keyH)) {
        appendCharSafe(wifiPasswordBuffer, sizeof(wifiPasswordBuffer), keys[i]);
        return;
      }
    }
  }

  if (inside(x, y, WIFI_PANEL_X + 18, WIFI_KEYBOARD_SPECIAL_Y, 56, 22)) {
    keyboardMode = (keyboardMode == KEYBOARD_UPPER) ? KEYBOARD_LOWER : KEYBOARD_UPPER;
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 82, WIFI_KEYBOARD_SPECIAL_Y, 48, 22)) {
    keyboardMode = (keyboardMode == KEYBOARD_SYMBOLS) ? KEYBOARD_LOWER : KEYBOARD_SYMBOLS;
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 138, WIFI_KEYBOARD_SPECIAL_Y, 86, 22)) {
    appendCharSafe(wifiPasswordBuffer, sizeof(wifiPasswordBuffer), ' ');
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 232, WIFI_KEYBOARD_SPECIAL_Y, 56, 22)) {
    removeLastChar(wifiPasswordBuffer);
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 18, WIFI_KEYBOARD_ACTION_Y, 76, 22)) {
    wifiPanelMode = WIFI_PANEL_NETWORKS;
    wifiPasswordBuffer[0] = '\0';
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 226, WIFI_KEYBOARD_ACTION_Y, 76, 22)) {
    startWifiConnect(pendingWifiSsid, wifiPasswordBuffer, true);
    wifiPanelMode = WIFI_PANEL_MAIN;
    return;
  }
}

void handleWifiNetworksTouch(int x, int y) {
  int bottomY = WIFI_PANEL_Y + WIFI_PANEL_H - 30;
  if (inside(x, y, WIFI_PANEL_X + 18, bottomY, 58, 22)) {
    wifiPanelMode = WIFI_PANEL_MAIN;
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 84, bottomY, 58, 22)) {
    if (!wifiEnabled) {
      setWifiEnabled(true);
    } else {
      startWifiScan();
    }
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 184, bottomY, 54, 22)) {
    if (wifiNetworkPage > 0) wifiNetworkPage--;
    return;
  }
  if (inside(x, y, WIFI_PANEL_X + 246, bottomY, 54, 22)) {
    int maxPage = (wifiNetworkCount <= 0) ? 0 : (wifiNetworkCount - 1) / WIFI_LIST_ROW_COUNT;
    if (wifiNetworkPage < maxPage) wifiNetworkPage++;
    return;
  }

  if (wifiScanInProgress) return;
  if (x < WIFI_PANEL_X + 12 || x >= WIFI_PANEL_X + WIFI_PANEL_W - 12) return;
  if (y < WIFI_LIST_ROW_Y || y >= WIFI_LIST_ROW_Y + WIFI_LIST_ROW_COUNT * WIFI_LIST_ROW_H) return;

  int row = (y - WIFI_LIST_ROW_Y) / WIFI_LIST_ROW_H;
  int index = wifiNetworkPage * WIFI_LIST_ROW_COUNT + row;
  if (index < 0 || index >= wifiNetworkCount) return;

  copySafe(pendingWifiSsid, sizeof(pendingWifiSsid), wifiNetworkNames[index]);
  wifiPasswordBuffer[0] = '\0';
  keyboardMode = KEYBOARD_LOWER;
  if (wifiNetworkOpen[index]) {
    startWifiConnect(pendingWifiSsid, "", true);
    wifiPanelMode = WIFI_PANEL_MAIN;
  } else {
    wifiPanelMode = WIFI_PANEL_PASSWORD;
  }
}

void handleWifiMainTouch(int x, int y) {
  if (inside(x, y, WIFI_OFF_X, WIFI_ROW_START_Y, WIFI_TOGGLE_W, WIFI_ROW_H)) {
    setWifiEnabled(false);
    return;
  }
  if (inside(x, y, WIFI_ON_X, WIFI_ROW_START_Y, WIFI_TOGGLE_W, WIFI_ROW_H)) {
    setWifiEnabled(true);
    return;
  }

  int networkY = WIFI_ROW_START_Y + WIFI_ROW_GAP;
  if (inside(x, y, WIFI_ACTION_X, networkY, WIFI_ACTION_W, WIFI_ROW_H) ||
      inside(x, y, WIFI_LABEL_X, networkY, WIFI_PANEL_W - 28, WIFI_ROW_H)) {
    if (!wifiEnabled) setWifiEnabled(true);
    if (!wifiScanInProgress && wifiNetworkCount == 0) startWifiScan();
    wifiPanelMode = WIFI_PANEL_NETWORKS;
    return;
  }

  int timezoneY = WIFI_ROW_START_Y + WIFI_ROW_GAP * 4;
  if (inside(x, y, WIFI_OFF_X, timezoneY, WIFI_TOGGLE_W, WIFI_ROW_H)) {
    cycleTimezone(-1);
    return;
  }
  if (inside(x, y, WIFI_ON_X, timezoneY, WIFI_TOGGLE_W, WIFI_ROW_H)) {
    cycleTimezone(1);
    return;
  }
}

void handleWifiPanelTouch(int x, int y) {
  if (inside(x, y, WIFI_CLOSE_X, WIFI_CLOSE_Y, WIFI_CLOSE_W, WIFI_CLOSE_H)) {
    wifiPanelOpen = false;
    wifiPanelMode = WIFI_PANEL_MAIN;
    return;
  }

  if (wifiPanelMode == WIFI_PANEL_PASSWORD) {
    handleWifiPasswordTouch(x, y);
  } else if (wifiPanelMode == WIFI_PANEL_NETWORKS) {
    handleWifiNetworksTouch(x, y);
  } else {
    handleWifiMainTouch(x, y);
  }
}

void handleCapturePanelTouch(int x, int y) {
  if (inside(x, y, CAPTURE_CLOSE_X, CAPTURE_CLOSE_Y, CAPTURE_CLOSE_W, CAPTURE_CLOSE_H)) {
    capturePanelOpen = false;
    return;
  }

  if (inside(x, y, CAPTURE_ACTION_X, CAPTURE_ROW_START_Y, CAPTURE_ACTION_W, CAPTURE_ROW_H)) {
    checkCaptureSdReadyLowMemory();
    return;
  }

  int saveY = CAPTURE_ROW_START_Y + CAPTURE_ROW_GAP;
  if (inside(x, y, CAPTURE_ACTION_X, saveY, CAPTURE_ACTION_W, CAPTURE_ROW_H)) {
    setCaptureSequenceEnabled(true);
    return;
  }
}

void handleClockColorPanelTouch(int x, int y) {
  if (inside(x, y, CLOCK_COLOR_CLOSE_X, CLOCK_COLOR_CLOSE_Y, CLOCK_COLOR_CLOSE_W, CLOCK_COLOR_CLOSE_H)) {
    clockColorPanelOpen = false;
    return;
  }

  const int totalSwatches = BACKGROUND_COLOR_COUNT + 1;
  for (int i = 0; i < totalSwatches; ++i) {
    int col = i % CLOCK_COLOR_SWATCH_COLS;
    int row = i / CLOCK_COLOR_SWATCH_COLS;
    int swatchX = CLOCK_COLOR_GRID_X + col * (CLOCK_COLOR_SWATCH_W + CLOCK_COLOR_SWATCH_GAP_X);
    int swatchY = CLOCK_COLOR_GRID_Y + row * (CLOCK_COLOR_SWATCH_H + CLOCK_COLOR_SWATCH_GAP_Y);
    if (inside(x, y, swatchX - 3, swatchY - 3, CLOCK_COLOR_SWATCH_W + 6, CLOCK_COLOR_SWATCH_H + 6)) {
      if (i == 0) {
        setActiveClockTextRainbowEnabled(true);
      } else {
        setActiveClockTextColor(kBackgroundColorPalette[i - 1]);
      }
      clockColorPanelOpen = false;
      return;
    }
  }
}

void handleBackgroundColorPanelTouch(int x, int y) {
  if (inside(x, y, BACKGROUND_COLOR_CLOSE_X, BACKGROUND_COLOR_CLOSE_Y, BACKGROUND_COLOR_CLOSE_W,
             BACKGROUND_COLOR_CLOSE_H)) {
    backgroundColorPanelOpen = false;
    activeAutoSkyColorSlot = AUTO_SKY_SLOT_NONE;
    return;
  }

  bool editingAutoSky = backgroundColorPickerEditingAutoSky();
  bool includeRainbow = !editingAutoSky;
  const int totalSwatches = BACKGROUND_COLOR_COUNT + (includeRainbow ? 1 : 0);
  for (int i = 0; i < totalSwatches; ++i) {
    int col = i % BACKGROUND_COLOR_SWATCH_COLS;
    int row = i / BACKGROUND_COLOR_SWATCH_COLS;
    int swatchX = BACKGROUND_COLOR_GRID_X + col * (BACKGROUND_COLOR_SWATCH_GRID_W + BACKGROUND_COLOR_SWATCH_GAP_X);
    int swatchY = BACKGROUND_COLOR_GRID_Y + row * (BACKGROUND_COLOR_SWATCH_GRID_H + BACKGROUND_COLOR_SWATCH_GAP_Y);
    if (inside(x, y, swatchX - 3, swatchY - 3, BACKGROUND_COLOR_SWATCH_GRID_W + 6,
               BACKGROUND_COLOR_SWATCH_GRID_H + 6)) {
      if (editingAutoSky) {
        setAutoSkySlotColor(activeAutoSkyColorSlot, kBackgroundColorPalette[i]);
      } else if (i == 0) {
        setBackgroundRainbowEnabled(true);
      } else {
        setBackgroundGradientColor(kBackgroundColorPalette[i - 1]);
      }
      backgroundColorPanelOpen = false;
      activeAutoSkyColorSlot = AUTO_SKY_SLOT_NONE;
      return;
    }
  }
}

void openAutoSkyColourPicker(AutoSkySlot slot) {
  activeAutoSkyColorSlot = slot;
  backgroundColorPanelOpen = true;
}

void handleAutoSkyPanelTouch(int x, int y) {
  if (inside(x, y, AUTO_SKY_CLOSE_X, AUTO_SKY_CLOSE_Y, AUTO_SKY_CLOSE_W, AUTO_SKY_CLOSE_H)) {
    autoSkyPanelOpen = false;
    return;
  }

  if (inside(x, y, AUTO_SKY_BUTTON_LEFT_X, AUTO_SKY_BUTTON_TOP_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H)) {
    openAutoSkyColourPicker(AUTO_SKY_SUNRISE);
    return;
  }
  if (inside(x, y, AUTO_SKY_BUTTON_RIGHT_X, AUTO_SKY_BUTTON_TOP_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H)) {
    openAutoSkyColourPicker(AUTO_SKY_DAY);
    return;
  }
  if (inside(x, y, AUTO_SKY_BUTTON_LEFT_X, AUTO_SKY_BUTTON_BOTTOM_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H)) {
    openAutoSkyColourPicker(AUTO_SKY_SUNSET);
    return;
  }
  if (inside(x, y, AUTO_SKY_BUTTON_RIGHT_X, AUTO_SKY_BUTTON_BOTTOM_Y, AUTO_SKY_BUTTON_W, AUTO_SKY_BUTTON_H)) {
    openAutoSkyColourPicker(AUTO_SKY_NIGHT);
    return;
  }
}

void handleAmbientColorPanelTouch(int x, int y) {
  if (inside(x, y, AMBIENT_COLOR_CLOSE_X, AMBIENT_COLOR_CLOSE_Y, AMBIENT_COLOR_CLOSE_W, AMBIENT_COLOR_CLOSE_H)) {
    ambientColorPanelOpen = false;
    return;
  }

  const int totalSwatches = BACKGROUND_COLOR_COUNT + 1;
  for (int i = 0; i < totalSwatches; ++i) {
    int col = i % AMBIENT_COLOR_SWATCH_COLS;
    int row = i / AMBIENT_COLOR_SWATCH_COLS;
    int swatchX = AMBIENT_COLOR_GRID_X + col * (AMBIENT_COLOR_SWATCH_W + AMBIENT_COLOR_SWATCH_GAP_X);
    int swatchY = AMBIENT_COLOR_GRID_Y + row * (AMBIENT_COLOR_SWATCH_H + AMBIENT_COLOR_SWATCH_GAP_Y);
    if (inside(x, y, swatchX - 3, swatchY - 3, AMBIENT_COLOR_SWATCH_W + 6, AMBIENT_COLOR_SWATCH_H + 6)) {
      if (i == 0) {
        setAmbientLightRainbowEnabled(true);
      } else {
        setAmbientLightColor(kBackgroundColorPalette[i - 1]);
      }
      ambientColorPanelOpen = false;
      return;
    }
  }
}

void handleBacklightPanelTouch(int x, int y) {
  if (inside(x, y, BACKLIGHT_CLOSE_X, BACKLIGHT_CLOSE_Y, BACKLIGHT_CLOSE_W, BACKLIGHT_CLOSE_H)) {
    backlightPanelOpen = false;
    ambientColorPanelOpen = false;
    lightColorModePanelOpen = false;
    lightSchedulePanelOpen = false;
    return;
  }

  if (inside(x, y, BACKLIGHT_MINUS_X, BACKLIGHT_ROW_START_Y, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    adjustLcdBacklightBrightness(-LCD_BACKLIGHT_BRIGHTNESS_STEP);
    return;
  }
  if (inside(x, y, BACKLIGHT_PLUS_X, BACKLIGHT_ROW_START_Y, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    adjustLcdBacklightBrightness(LCD_BACKLIGHT_BRIGHTNESS_STEP);
    return;
  }

  int ambientRowY = BACKLIGHT_ROW_START_Y + BACKLIGHT_ROW_GAP;
  if (inside(x, y, BACKLIGHT_MINUS_X, ambientRowY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    setAmbientLightEnabled(false);
    return;
  }
  if (inside(x, y, BACKLIGHT_PLUS_X, ambientRowY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    setAmbientLightEnabled(true);
    return;
  }

  int ambientBrightY = BACKLIGHT_ROW_START_Y + BACKLIGHT_ROW_GAP * 2;
  if (inside(x, y, BACKLIGHT_MINUS_X, ambientBrightY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    adjustAmbientLightBrightness(-AMBIENT_BRIGHTNESS_STEP);
    return;
  }
  if (inside(x, y, BACKLIGHT_PLUS_X, ambientBrightY, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    adjustAmbientLightBrightness(AMBIENT_BRIGHTNESS_STEP);
    return;
  }

  if (inside(x, y, BACKLIGHT_COLOUR_MODE_X, BACKLIGHT_BOTTOM_BUTTON_Y, BACKLIGHT_BOTTOM_BUTTON_W,
             BACKLIGHT_BUTTON_H)) {
    lightColorModePanelOpen = true;
    lightSchedulePanelOpen = false;
    ambientColorPanelOpen = false;
    return;
  }

  if (inside(x, y, BACKLIGHT_SCHEDULE_X, BACKLIGHT_BOTTOM_BUTTON_Y, BACKLIGHT_BOTTOM_BUTTON_W,
             BACKLIGHT_BUTTON_H)) {
    lightSchedulePanelOpen = true;
    lightColorModePanelOpen = false;
    ambientColorPanelOpen = false;
    return;
  }
}

void handleLightColorModePanelTouch(int x, int y) {
  if (inside(x, y, LIGHT_COLOR_CLOSE_X, LIGHT_COLOR_CLOSE_Y, LIGHT_COLOR_CLOSE_W, LIGHT_COLOR_CLOSE_H)) {
    lightColorModePanelOpen = false;
    ambientColorPanelOpen = false;
    return;
  }

  if (inside(x, y, BACKLIGHT_MINUS_X, LIGHT_COLOR_ROW_START_Y, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    setAmbientLightLinkedToBackground(true);
    ambientColorPanelOpen = false;
    return;
  }
  if (inside(x, y, BACKLIGHT_PLUS_X, LIGHT_COLOR_ROW_START_Y, BACKLIGHT_BUTTON_W, BACKLIGHT_BUTTON_H)) {
    setAmbientLightLinkedToBackground(false);
    return;
  }

  int colorRowY = LIGHT_COLOR_ROW_START_Y + LIGHT_COLOR_ROW_GAP;
  if (!ambientLightLinkedToBackground &&
      (inside(x, y, BACKLIGHT_COLOR_SWATCH_X, colorRowY, BACKLIGHT_COLOR_SWATCH_W, BACKLIGHT_BUTTON_H) ||
       inside(x, y, BACKLIGHT_ACTION_X, colorRowY, BACKLIGHT_ACTION_W, BACKLIGHT_BUTTON_H))) {
    ambientColorPanelOpen = true;
    return;
  }
}

void handleLightSchedulePanelTouch(int x, int y) {
  if (inside(x, y, LIGHT_SCHEDULE_CLOSE_X, LIGHT_SCHEDULE_CLOSE_Y, LIGHT_SCHEDULE_CLOSE_W,
             LIGHT_SCHEDULE_CLOSE_H)) {
    lightSchedulePanelOpen = false;
    keepLightScheduleLcdAwakeIfNeeded(millis());
    applyLightingOutputs();
    return;
  }

  if (inside(x, y, LIGHT_SCHEDULE_MINUS_X, LIGHT_SCHEDULE_ROW_START_Y, LIGHT_SCHEDULE_BUTTON_W,
             LIGHT_SCHEDULE_BUTTON_H)) {
    setLightScheduleEnabled(false);
    return;
  }
  if (inside(x, y, LIGHT_SCHEDULE_PLUS_X, LIGHT_SCHEDULE_ROW_START_Y, LIGHT_SCHEDULE_BUTTON_W,
             LIGHT_SCHEDULE_BUTTON_H)) {
    setLightScheduleEnabled(true);
    return;
  }

  if (!lightScheduleEnabled) return;

  int startY = LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP;
  if (inside(x, y, LIGHT_SCHEDULE_MINUS_X, startY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    adjustLightScheduleHour(lightScheduleStartHour, -1);
    return;
  }
  if (inside(x, y, LIGHT_SCHEDULE_PLUS_X, startY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    adjustLightScheduleHour(lightScheduleStartHour, 1);
    return;
  }

  int endY = LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP * 2;
  if (inside(x, y, LIGHT_SCHEDULE_MINUS_X, endY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    adjustLightScheduleHour(lightScheduleEndHour, -1);
    return;
  }
  if (inside(x, y, LIGHT_SCHEDULE_PLUS_X, endY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    adjustLightScheduleHour(lightScheduleEndHour, 1);
    return;
  }

  int dimY = LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP * 3;
  if (inside(x, y, LIGHT_SCHEDULE_MINUS_X, dimY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    cycleLightScheduleDimMinutes(-1);
    return;
  }
  if (inside(x, y, LIGHT_SCHEDULE_PLUS_X, dimY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    cycleLightScheduleDimMinutes(1);
    return;
  }

  int modeY = LIGHT_SCHEDULE_ROW_START_Y + LIGHT_SCHEDULE_ROW_GAP * 4;
  if (inside(x, y, LIGHT_SCHEDULE_MINUS_X, modeY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    cycleLightScheduleDimmingMode(-1);
    return;
  }
  if (inside(x, y, LIGHT_SCHEDULE_PLUS_X, modeY, LIGHT_SCHEDULE_BUTTON_W, LIGHT_SCHEDULE_BUTTON_H)) {
    cycleLightScheduleDimmingMode(1);
    return;
  }
}

void handleClockStylePanelTouch(int x, int y) {
  if (inside(x, y, CLOCK_STYLE_CLOSE_X, CLOCK_STYLE_CLOSE_Y, CLOCK_STYLE_CLOSE_W, CLOCK_STYLE_CLOSE_H)) {
    clockStylePanelOpen = false;
    clockColorPanelOpen = false;
    return;
  }

  if (inside(x, y, CLOCK_STYLE_LEFT_X, CLOCK_STYLE_ROW_1_Y, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H)) {
    clockDisplayStyle = CLOCK_STYLE_SMALL_TEXT;
    clockColorPanelOpen = false;
    markSettingsDirty();
    return;
  }
  if (inside(x, y, CLOCK_STYLE_RIGHT_X, CLOCK_STYLE_ROW_1_Y, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H)) {
    clockDisplayStyle = CLOCK_STYLE_ASCII;
    clockColorPanelOpen = false;
    markSettingsDirty();
    return;
  }

  if (inside(x, y, CLOCK_STYLE_SWATCH_X, CLOCK_STYLE_ROW_4_Y, CLOCK_STYLE_SWATCH_W, SETTINGS_BUTTON_H) ||
      inside(x, y, CLOCK_STYLE_COLOR_BUTTON_X, CLOCK_STYLE_ROW_4_Y, CLOCK_STYLE_COLOR_BUTTON_W, SETTINGS_BUTTON_H)) {
    clockColorPanelOpen = true;
    return;
  }

  if (inside(x, y, CLOCK_STYLE_LEFT_X, CLOCK_STYLE_ROW_3_Y, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H)) {
    clockFlipHorizontal = false;
    markSettingsDirty();
    return;
  }
  if (inside(x, y, CLOCK_STYLE_RIGHT_X, CLOCK_STYLE_ROW_3_Y, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H)) {
    clockFlipHorizontal = true;
    markSettingsDirty();
    return;
  }

  if (clockDisplayStyle == CLOCK_STYLE_SMALL_TEXT) {
    if (inside(x, y, CLOCK_STYLE_LEFT_X, CLOCK_STYLE_ROW_2_Y, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H)) {
      clockSmallPosition = CLOCK_SMALL_TOP;
      markSettingsDirty();
      return;
    }
    if (inside(x, y, CLOCK_STYLE_RIGHT_X, CLOCK_STYLE_ROW_2_Y, CLOCK_STYLE_CHOICE_W, SETTINGS_BUTTON_H)) {
      clockSmallPosition = CLOCK_SMALL_BOTTOM;
      markSettingsDirty();
      return;
    }
  } else {
    if (inside(x, y, CLOCK_STYLE_FONT_MINUS_X, CLOCK_STYLE_ROW_2_Y, CLOCK_STYLE_FONT_BUTTON_W, SETTINGS_BUTTON_H)) {
      adjustAsciiClockFont(-1);
      return;
    }
    if (inside(x, y, CLOCK_STYLE_FONT_PLUS_X, CLOCK_STYLE_ROW_2_Y, CLOCK_STYLE_FONT_BUTTON_W, SETTINGS_BUTTON_H)) {
      adjustAsciiClockFont(1);
      return;
    }
  }
}

void serviceBootButton(unsigned long now) {
  bool reading = (digitalRead(BOOT_BUTTON_PIN) == LOW);
  if (reading != bootButtonLastReading) {
    bootButtonLastReading = reading;
    bootButtonLastChangeMs = now;
  }

  if (now - bootButtonLastChangeMs < BOOT_BUTTON_DEBOUNCE_MS) return;
  if (reading == bootButtonStablePressed) return;

  bootButtonStablePressed = reading;
  if (bootButtonStablePressed) {
    requestSingleCapture();
  }
}

void handleEventsPanelTouch(int x, int y) {
  if (inside(x, y, EVENTS_CLOSE_X, EVENTS_CLOSE_Y, EVENTS_CLOSE_W, EVENTS_CLOSE_H)) {
    eventsPanelOpen = false;
    creaturesPanelOpen = false;
    return;
  }

  if (inside(x, y, EVENTS_MINUS_X, EVENTS_ROW_START_Y, EVENTS_BUTTON_W, EVENTS_BUTTON_H)) {
    cycleAutoFeedFrequency(-1);
    return;
  }
  if (inside(x, y, EVENTS_PLUS_X, EVENTS_ROW_START_Y, EVENTS_BUTTON_W, EVENTS_BUTTON_H)) {
    cycleAutoFeedFrequency(1);
    return;
  }

  if (inside(x, y, EVENTS_ACTION_X, EVENTS_ROW_START_Y + EVENTS_ROW_GAP, EVENTS_ACTION_W, EVENTS_BUTTON_H)) {
    creaturesPanelOpen = true;
    return;
  }
}

void handleCreaturesPanelTouch(int x, int y) {
  if (inside(x, y, CREATURES_CLOSE_X, CREATURES_CLOSE_Y, CREATURES_CLOSE_W, CREATURES_CLOSE_H)) {
    creaturesPanelOpen = false;
    return;
  }

  if (inside(x, y, CREATURES_MINUS_X, CREATURES_ROW_START_Y, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleSunfishFrequency(-1);
    return;
  }
  if (inside(x, y, CREATURES_PLUS_X, CREATURES_ROW_START_Y, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleSunfishFrequency(1);
    return;
  }

  if (inside(x, y, CREATURES_MINUS_X, CREATURES_ROW_START_Y + CREATURES_ROW_GAP, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleSeahorseFrequency(-1);
    return;
  }
  if (inside(x, y, CREATURES_PLUS_X, CREATURES_ROW_START_Y + CREATURES_ROW_GAP, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleSeahorseFrequency(1);
    return;
  }

  if (inside(x, y, CREATURES_MINUS_X, CREATURES_ROW_START_Y + CREATURES_ROW_GAP * 2, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleSnailFrequency(-1);
    return;
  }
  if (inside(x, y, CREATURES_PLUS_X, CREATURES_ROW_START_Y + CREATURES_ROW_GAP * 2, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleSnailFrequency(1);
    return;
  }

  if (inside(x, y, CREATURES_MINUS_X, CREATURES_ROW_START_Y + CREATURES_ROW_GAP * 3, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleJellyfishFrequency(-1);
    return;
  }
  if (inside(x, y, CREATURES_PLUS_X, CREATURES_ROW_START_Y + CREATURES_ROW_GAP * 3, CREATURES_BUTTON_W, CREATURES_BUTTON_H)) {
    cycleJellyfishFrequency(1);
    return;
  }
}

void processTouch() {
  int x, y;
  if (!readTouchPoint(x, y)) {
    touchWasDown = false;
    return;
  }

  if (touchWasDown) return;
  touchWasDown = true;
  if (millis() - lastTouchMs < TOUCH_DEBOUNCE_MS) return;
  lastTouchMs = millis();
  if (wakeLightScheduleFromTouch(lastTouchMs)) return;

  // Top-left: HUD toggle. Once the HUD is visible, keep this limited to the D
  // button so adjacent debug buttons have their own touch zones.
  bool debugToggleHit = hudVisible
                            ? inside(x, y, DEBUG_BUTTON_X, CORNER_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H)
                            : inside(x, y, 0, 0, 42, 26);
  if (debugToggleHit) {
    stopCaptureRecording(true);
    hudVisible = !hudVisible;
    if (!hudVisible) {
      wifiPanelOpen = false;
      capturePanelOpen = false;
      settingsOpen = false;
      backlightPanelOpen = false;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      ambientColorPanelOpen = false;
      lightColorModePanelOpen = false;
      lightSchedulePanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
    }
    return;
  }

  if (hudVisible && inside(x, y, BACKLIGHT_BUTTON_X, CORNER_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    backlightPanelOpen = !backlightPanelOpen;
    if (backlightPanelOpen) {
      settingsOpen = false;
      wifiPanelOpen = false;
      capturePanelOpen = false;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      ambientColorPanelOpen = false;
      lightColorModePanelOpen = false;
      lightSchedulePanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
    } else {
      ambientColorPanelOpen = false;
      lightColorModePanelOpen = false;
      lightSchedulePanelOpen = false;
    }
    return;
  }

  // Hidden capture menu appears with the HUD controls.
  if (hudVisible && inside(x, y, CAPTURE_BUTTON_X, 0, CORNER_BUTTON_W, 26)) {
    capturePanelOpen = !capturePanelOpen;
    if (capturePanelOpen) {
      settingsOpen = false;
      wifiPanelOpen = false;
      backlightPanelOpen = false;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      ambientColorPanelOpen = false;
      lightColorModePanelOpen = false;
      lightSchedulePanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
    }
    return;
  }

  // Hidden WiFi menu appears with the HUD controls.
  if (hudVisible && inside(x, y, WIFI_BUTTON_X, 0, CORNER_BUTTON_W, 26)) {
    wifiPanelOpen = !wifiPanelOpen;
    wifiPanelMode = WIFI_PANEL_MAIN;
    if (wifiPanelOpen) {
      settingsOpen = false;
      capturePanelOpen = false;
      backlightPanelOpen = false;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      ambientColorPanelOpen = false;
      lightColorModePanelOpen = false;
      lightSchedulePanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
      autoSkyPanelOpen = false;
    }
    return;
  }

  // Top-right: settings toggle
  if (hudVisible && inside(x, y, SCREEN_W - 42, 0, 42, 26)) {
    settingsOpen = !settingsOpen;
    if (settingsOpen) {
      wifiPanelOpen = false;
      capturePanelOpen = false;
      backlightPanelOpen = false;
      ambientColorPanelOpen = false;
      lightColorModePanelOpen = false;
      lightSchedulePanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
    } else {
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      lightColorModePanelOpen = false;
      lightSchedulePanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
    }
    return;
  }

  // Hidden respawn button under Settings: randomize fish positions/types + reroll reef.
  if (hudVisible && inside(x, y, SETTINGS_CORNER_BUTTON_X, RESPAWN_BUTTON_Y, CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    respawnButtonFlashUntilMs = millis() + HUD_BUTTON_FLASH_MS;
    respawnFishPopulation();
    initReef();
    return;
  }

  // Hidden creature test spawns for final tuning.
  if (hudVisible && inside(x, y, SEAHORSE_TEST_BUTTON_X, SEAHORSE_TEST_BUTTON_Y,
                           CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    seahorseButtonFlashUntilMs = millis() + HUD_BUTTON_FLASH_MS;
    spawnSeahorseAtCenter(aquariumNowMs);
    return;
  }
  if (hudVisible && inside(x, y, SUNFISH_TEST_BUTTON_X, SUNFISH_TEST_BUTTON_Y,
                           CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    sunfishButtonFlashUntilMs = millis() + HUD_BUTTON_FLASH_MS;
    spawnSunfishAtCenter(aquariumNowMs);
    return;
  }
  if (hudVisible && inside(x, y, SNAIL_TEST_BUTTON_X, SNAIL_TEST_BUTTON_Y,
                           CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    snailButtonFlashUntilMs = millis() + HUD_BUTTON_FLASH_MS;
    spawnSnailAtCenter(aquariumNowMs);
    return;
  }
  if (hudVisible && inside(x, y, CTHULHU_TEST_BUTTON_X, CTHULHU_TEST_BUTTON_Y,
                           CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    cthulhuButtonFlashUntilMs = millis() + HUD_BUTTON_FLASH_MS;
    spawnCthulhuAtCenter(aquariumNowMs);
    return;
  }
  if (hudVisible && inside(x, y, JELLYFISH_TEST_BUTTON_X, JELLYFISH_TEST_BUTTON_Y,
                           CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    jellyfishButtonFlashUntilMs = millis() + HUD_BUTTON_FLASH_MS;
    spawnDebugJellyfish(aquariumNowMs);
    return;
  }
  if (SQUID_ENABLED && hudVisible && inside(x, y, SQUID_TEST_BUTTON_X, SQUID_TEST_BUTTON_Y,
                           CORNER_BUTTON_W, CORNER_BUTTON_H)) {
    squidButtonFlashUntilMs = millis() + HUD_BUTTON_FLASH_MS;
    spawnSquidAtCenter(aquariumNowMs);
    return;
  }

  if (capturePanelOpen) {
    handleCapturePanelTouch(x, y);
    return;
  }

  if (wifiPanelOpen) {
    handleWifiPanelTouch(x, y);
    return;
  }

  if (clockColorPanelOpen) {
    handleClockColorPanelTouch(x, y);
    return;
  }

  if (backgroundColorPanelOpen) {
    handleBackgroundColorPanelTouch(x, y);
    return;
  }

  if (autoSkyPanelOpen) {
    handleAutoSkyPanelTouch(x, y);
    return;
  }

  if (ambientColorPanelOpen) {
    handleAmbientColorPanelTouch(x, y);
    return;
  }

  if (lightColorModePanelOpen) {
    handleLightColorModePanelTouch(x, y);
    return;
  }

  if (lightSchedulePanelOpen) {
    handleLightSchedulePanelTouch(x, y);
    return;
  }

  if (clockStylePanelOpen) {
    handleClockStylePanelTouch(x, y);
    return;
  }

  if (backlightPanelOpen) {
    handleBacklightPanelTouch(x, y);
    return;
  }

  if (creaturesPanelOpen) {
    handleCreaturesPanelTouch(x, y);
    return;
  }

  if (eventsPanelOpen) {
    handleEventsPanelTouch(x, y);
    return;
  }

  if (settingsOpen) {
    if (inside(x, y, SETTINGS_LANG_X, SETTINGS_CLOSE_Y, SETTINGS_LANG_W, SETTINGS_CLOSE_H)) {
      uiLang = uiLang ? 0 : 1;
      prefs.putUChar("lang", uiLang);
      return;
    }
    if (inside(x, y, SETTINGS_CLOSE_X, SETTINGS_CLOSE_Y, SETTINGS_CLOSE_W, SETTINGS_CLOSE_H)) {
      settingsOpen = false;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
      return;
    }

    if (inside(x, y, SETTINGS_TANK_TAB_X, SETTINGS_TAB_Y, SETTINGS_TANK_TAB_W, SETTINGS_TAB_H)) {
      activeSettingsTab = SETTINGS_TAB_TANK;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
      return;
    }
    if (inside(x, y, SETTINGS_SEAWEED_TAB_X, SETTINGS_TAB_Y, SETTINGS_SEAWEED_TAB_W, SETTINGS_TAB_H)) {
      activeSettingsTab = SETTINGS_TAB_SEAWEED;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
      return;
    }
    if (inside(x, y, SETTINGS_CLOCK_TAB_X, SETTINGS_TAB_Y, SETTINGS_CLOCK_TAB_W, SETTINGS_TAB_H)) {
      activeSettingsTab = SETTINGS_TAB_CLOCK;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
      return;
    }
    if (inside(x, y, SETTINGS_BACKGROUND_TAB_X, SETTINGS_TAB_Y, SETTINGS_BACKGROUND_TAB_W, SETTINGS_TAB_H)) {
      activeSettingsTab = SETTINGS_TAB_BACKGROUND;
      clockStylePanelOpen = false;
      clockColorPanelOpen = false;
      backgroundColorPanelOpen = false;
      autoSkyPanelOpen = false;
      eventsPanelOpen = false;
      creaturesPanelOpen = false;
      return;
    }

    if (activeSettingsTab == SETTINGS_TAB_TANK) {
      // Fish pop -/+
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        fishTargetCount -= 1;
        applyFishPopulation();
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        fishTargetCount += 1;
        applyFishPopulation();
        markSettingsDirty();
        return;
      }

      // Bubble amount -/+
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        bubbleTargetCount -= 1;
        applyBubblePopulation();
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        bubbleTargetCount += 1;
        applyBubblePopulation();
        markSettingsDirty();
        return;
      }

      if (inside(x, y, SETTINGS_ACTION_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2, SETTINGS_ACTION_W,
                 SETTINGS_BUTTON_H)) {
        eventsPanelOpen = true;
        return;
      }
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 3, SETTINGS_BUTTON_W,
                 SETTINGS_BUTTON_H)) {
        setDisplayFlip180(false);
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 3, SETTINGS_BUTTON_W,
                 SETTINGS_BUTTON_H)) {
        setDisplayFlip180(true);
        return;
      }

      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 4, SETTINGS_BUTTON_W,
                 SETTINGS_BUTTON_H)) {
        setNeonGlowMode(neonGlowMode - 1);
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 4, SETTINGS_BUTTON_W,
                 SETTINGS_BUTTON_H)) {
        setNeonGlowMode(neonGlowMode + 1);
        return;
      }
    } else if (activeSettingsTab == SETTINGS_TAB_SEAWEED) {
      // Seaweed sway -/+
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        seaweedSwaySpeed = clampVal(seaweedSwaySpeed - 0.05f, MIN_SWAY, MAX_SWAY);
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        seaweedSwaySpeed = clampVal(seaweedSwaySpeed + 0.05f, MIN_SWAY, MAX_SWAY);
        markSettingsDirty();
        return;
      }

      // Seaweed length -/+
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        seaweedLength = clampVal(seaweedLength - 0.05f, MIN_SEAWEED_LENGTH, MAX_SEAWEED_LENGTH);
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        seaweedLength = clampVal(seaweedLength + 0.05f, MIN_SEAWEED_LENGTH, MAX_SEAWEED_LENGTH);
        markSettingsDirty();
        return;
      }

      // Seaweed length randomness -/+
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        seaweedLengthRandomness = clampVal(seaweedLengthRandomness - 0.05f, MIN_SEAWEED_LENGTH_RANDOMNESS, MAX_SEAWEED_LENGTH_RANDOMNESS);
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        seaweedLengthRandomness = clampVal(seaweedLengthRandomness + 0.05f, MIN_SEAWEED_LENGTH_RANDOMNESS, MAX_SEAWEED_LENGTH_RANDOMNESS);
        markSettingsDirty();
        return;
      }
    } else if (activeSettingsTab == SETTINGS_TAB_CLOCK) {
      if (inside(x, y, CLOCK_STYLE_BUTTON_X, CLOCK_ROW_1_Y, CLOCK_STYLE_BUTTON_W, SETTINGS_BUTTON_H)) {
        clockStylePanelOpen = true;
        clockColorPanelOpen = false;
        backgroundColorPanelOpen = false;
        autoSkyPanelOpen = false;
        return;
      }

      if (!clockUseInternetTime && inside(x, y, CLOCK_FIELD_PREV_X, CLOCK_FIELD_NAV_Y, CLOCK_FIELD_NAV_W, CLOCK_FIELD_NAV_H)) {
        selectClockField(-1);
        return;
      }
      if (!clockUseInternetTime && inside(x, y, CLOCK_FIELD_NEXT_X, CLOCK_FIELD_NAV_Y, CLOCK_FIELD_NAV_W, CLOCK_FIELD_NAV_H)) {
        selectClockField(1);
        return;
      }

      // Clock visibility buttons
      if (inside(x, y, SETTINGS_MINUS_X, CLOCK_ROW_1_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        clockVisible = false;
        resetClockTick();
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, CLOCK_ROW_1_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        clockVisible = true;
        resetClockTick();
        markSettingsDirty();
        return;
      }

      // Time source buttons
      if (inside(x, y, SETTINGS_MINUS_X, CLOCK_ROW_2_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        clockUseInternetTime = false;
        resetClockTick();
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, CLOCK_ROW_2_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        clockUseInternetTime = true;
        if (!wifiEnabled) {
          setWifiEnabled(true);
        } else if (wifiConnected) {
          beginInternetTimeSync();
        } else if (!wifiConnecting && wifiSsid[0] != '\0') {
          startWifiConnect(wifiSsid, wifiPass, false);
        } else if (!wifiScanInProgress) {
          startWifiScan();
        }
        markSettingsDirty();
        return;
      }

      // Format buttons
      if (inside(x, y, SETTINGS_MINUS_X, CLOCK_ROW_3_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        clockUse24Hour = false;
        markSettingsDirty();
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, CLOCK_ROW_3_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        clockUse24Hour = true;
        markSettingsDirty();
        return;
      }

      // Timezone -/+
      if (inside(x, y, SETTINGS_MINUS_X, CLOCK_ROW_5_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        cycleTimezone(-1);
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, CLOCK_ROW_5_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        cycleTimezone(1);
        return;
      }

      // Selected clock field -/+
      if (!clockUseInternetTime && inside(x, y, SETTINGS_MINUS_X, CLOCK_ROW_4_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        adjustClockField(-1);
        return;
      }
      if (!clockUseInternetTime && inside(x, y, SETTINGS_PLUS_X, CLOCK_ROW_4_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        adjustClockField(1);
        return;
      }
    } else {
      // Background style -/+
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        cycleBackgroundStyle(-1);
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y, SETTINGS_BUTTON_W, SETTINGS_BUTTON_H)) {
        cycleBackgroundStyle(1);
        return;
      }
      if (backgroundUsesGradientColor() && !autoSkyEnabled &&
          (inside(x, y, BACKGROUND_COLOR_SWATCH_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, BACKGROUND_COLOR_SWATCH_W,
                  SETTINGS_BUTTON_H) ||
           inside(x, y, BACKGROUND_COLOR_BUTTON_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, BACKGROUND_COLOR_BUTTON_W,
                  SETTINGS_BUTTON_H))) {
        activeAutoSkyColorSlot = AUTO_SKY_SLOT_NONE;
        backgroundColorPanelOpen = true;
        return;
      }
      if (backgroundStyle == BACKGROUND_STYLE_FLOWERS && !autoSkyEnabled &&
          inside(x, y, SETTINGS_ACTION_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP, SETTINGS_ACTION_W, SETTINGS_BUTTON_H)) {
        randomizeFlowers();
        return;
      }
      if (autoSkyEnabled && inside(x, y, AUTO_SKY_PICK_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2,
                                   AUTO_SKY_PICK_W, SETTINGS_BUTTON_H)) {
        autoSkyPanelOpen = true;
        return;
      }
      if (inside(x, y, SETTINGS_MINUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2, SETTINGS_BUTTON_W,
                 SETTINGS_BUTTON_H)) {
        setAutoSkyEnabled(false);
        autoSkyPanelOpen = false;
        activeAutoSkyColorSlot = AUTO_SKY_SLOT_NONE;
        return;
      }
      if (inside(x, y, SETTINGS_PLUS_X, SETTINGS_ROW_START_Y + SETTINGS_ROW_GAP * 2, SETTINGS_BUTTON_W,
                 SETTINGS_BUTTON_H)) {
        setAutoSkyEnabled(true);
        return;
      }
    }
    return;
  }

  // Feed interaction: tap anywhere else to spawn falling flake
  spawnFlake((float)x, (float)y);
}

// ------------------------------ Setup / Loop ---------------------------------
void setup() {
  Serial.begin(115200);
  randomSeed((uint32_t)esp_random());

  // Allocate the biggest RAM block before NVS/WiFi/TFT setup can fragment heap.
  spriteReady = allocateMainCanvas();

  loadPersistentState();
  if (wifiEnabled) {
    setWifiStatus(wifiSsid[0] ? "Starting..." : "Ready to scan");
  }

  pinMode(TFT_BACKLIGHT_PIN, OUTPUT);
  digitalWrite(TFT_BACKLIGHT_PIN, HIGH);
  tft.init();
  detectAndFixPanel();
  applyDisplayOrientation(false);
  tft.fillScreen(BG_COLOR);
  tft.setTextWrap(false);
  tft.setTextFont(2);
  tft.setTextColor(TFT_GREEN, BG_COLOR);
  tft.setCursor(10, 10);
  tft.println("Cyberfish booting...");
  initLightingHardware();

  pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);
  bootButtonLastReading = (digitalRead(BOOT_BUTTON_PIN) == LOW);
  bootButtonStablePressed = bootButtonLastReading;
  bootButtonLastChangeMs = millis();
  pinMode(SD_CS_PIN, OUTPUT);
  digitalWrite(SD_CS_PIN, HIGH);

  if (spriteReady) {
    canvas.setTextFont(2);
    allocateGradientBandCache();
    clockFlipSprite.setColorDepth(16);
    clockFlipSpriteReady = (clockFlipSprite.createSprite(CLOCK_FLIP_SPRITE_W, CLOCK_FLIP_SPRITE_H) != nullptr);
    if (clockFlipSpriteReady) clockFlipSprite.setTextFont(2);
    tft.setCursor(10, 28);
    tft.setTextColor(TFT_CYAN, BG_COLOR);
    tft.println("Sprite buffer: OK");
    tft.setCursor(10, 46);
    tft.printf("Render: %dx%d\n", SCREEN_W, SCREEN_H);
    tft.setCursor(10, 64);
    tft.printf("Canvas: %db %dx%d\n", mainCanvasActualColorDepth, SCREEN_W, mainCanvasRenderHeight);
    tft.setCursor(10, 82);
    tft.printf("Heap: %lu/%luK\n", (unsigned long)(ESP.getFreeHeap() / 1024UL),
               (unsigned long)(ESP.getHeapSize() / 1024UL));
    tft.setCursor(10, 100);
    if (ESP.getPsramSize() > 0) {
      tft.printf("PSRAM: %lu/%luK\n", (unsigned long)(ESP.getFreePsram() / 1024UL),
                 (unsigned long)(ESP.getPsramSize() / 1024UL));
    } else {
      tft.println("PSRAM: none");
    }
  } else {
    tft.setCursor(10, 28);
    tft.setTextColor(TFT_RED, BG_COLOR);
    tft.println("Sprite alloc failed");
    tft.setCursor(10, 46);
    tft.println("Not enough sprite RAM");
  }

  // CYD uses a dedicated touch bus; ST7796U shares the TFT bus and must not remux pins here.
  touchReady = initTouchHardware();
  if (touchReady) {
    applyTouchOrientation();
    tft.setCursor(10, 118);
    tft.setTextColor(TFT_GREENYELLOW, BG_COLOR);
    tft.println("Touch: OK");
  } else {
    tft.setCursor(10, 118);
    tft.setTextColor(TFT_ORANGE, BG_COLOR);
    tft.println("Touch not detected");
  }

  for (int i = 0; i < MAX_FLAKES; i++) flakes[i].active = false;
  for (int i = 0; i < MAX_BUBBLES; i++) bubbles[i].active = false;
  for (int i = 0; i < MAX_FISH_POOL; i++) fishPool[i].active = false;
  sunfish.active = false;
  sunfish.cthulhu = false;
  sunfish.nextSpawnMs = 0;
  for (int si = 0; si < 2; si++) {
    seahorses[si].active = false;
    seahorses[si].nextSpawnMs = 0;
  }
  snail.active = false;
  snail.nextSpawnMs = 0;
  jellyfish.active = false;
  jellyfish.nextSpawnMs = 0;
  squid.active = false;
  initFishMirrors();
  initFishGlyphMetrics();
  applyFishPopulation();
  spreadInitialFishLayout();
  initReef();
  applyBubblePopulation(true);
  initResidents(millis());

  delay(350);
  tft.fillScreen(BG_COLOR);
  lastMs = millis();
  aquariumNowMs = lastMs;
  clockLastMinuteMs = lastMs;
  lastSettingsSaveMs = lastMs;
  fpsTimer = lastMs;
  frameCount = 0;
  Serial.println("AQ boot ok");
}

void loop() {
  unsigned long now = millis();
  unsigned long elapsedMs = now - lastMs;
  lastMs = now;

  // Keep services on real millis(), but decouple visible motion from SD write stalls.
  unsigned long aquariumStepMs = captureSequenceEnabled ? CAPTURE_RECORD_FRAME_MS : clampVal(elapsedMs, 1UL, 50UL);
  aquariumNowMs += aquariumStepMs;
  float dt = aquariumStepMs * 0.001f;

  updateClock(now);
  serviceBootButton(now);
  processTouch();
  serviceLightSchedule(now);
  serviceAutoSky();
  serviceBackgroundRainbow(aquariumNowMs);
  serviceWifi(now);
  serviceSettingsPersistence(now);
  serviceAutoFeed(aquariumNowMs);
  updateFlakes(dt);
  updateBubbles(dt);
  updateFish(dt);
  updateSunfish(aquariumNowMs, dt);
  serviceTankReroll(aquariumNowMs);
  updateSeahorse(aquariumNowMs, dt);
  updateSnail(aquariumNowMs, dt);
  updateJellyfish(aquariumNowMs, dt);
  if (SQUID_ENABLED) updateSquid(aquariumNowMs, dt);
  if (fishAvoidanceEnabled()) keepVisitorsSeparated();
  renderFrame();
  serviceSerialShot();

  frameCount++;
  if (now - fpsTimer >= 500) {
    fps = (frameCount * 1000.0f) / (now - fpsTimer + 1);
    frameCount = 0;
    fpsTimer = now;

    static int slowWindowStreak = 0;
    if (fps > 0.0f && fps < 12.0f) {
      if (++slowWindowStreak >= 3 && neonGlowMode > (int)neon::kGlowOff) {
        neonGlowMode--;
        slowWindowStreak = 0;
        Serial.printf("AQ glow auto -> %s\n", kNeonGlowNames[neonGlowMode]);
      }
    } else {
      slowWindowStreak = 0;
    }
  }

  static unsigned long lastBeatMs = 0;
  if (now - lastBeatMs >= 5000) {
    lastBeatMs = now;
    Serial.printf("AQ beat fps=%.1f fish=%d\n", (double)fps, activeFishLimit());
  }
}
