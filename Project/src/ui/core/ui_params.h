/* ui_params.h — every tunable value of the UI lives here.
 *
 * This is the single source of truth for sizes, fractions, opacities, blur
 * radii, timings and colours. theme.c turns these macros into the runtime
 * token struct `CFG` (pixel values for the current screen), so no other file
 * should contain a literal size or colour.
 *
 * Conventions
 *   *_RATIO  : fraction of a screen dimension, multiplied in theme.c
 *              (m = min(w, h) unless noted)
 *   *_PCT    : integer percentage for lv_pct(), 0..100
 *   *_OPA    : 0..255 (0 = transparent, 255 = solid)
 *   *_MS     : milliseconds
 *   *_SCR    : 1/256 scale units (256 = 100%)
 */

#ifndef UI_CORE_UI_PARAMS_H
#define UI_CORE_UI_PARAMS_H

/* ---------------------------------------------------------------- screen --- */

#define UI_SCREEN_W_DEFAULT 800 /* used when HOMECTL_W is not set */
#define UI_SCREEN_H_DEFAULT 480 /* used when HOMECTL_H is not set */
#define UI_SCREEN_MIN_DIM 64    /* sanity limits for the configured size */
#define UI_SCREEN_MAX_DIM 4096

/* --------------------------------------------------------------- layout --- */

/* Base rhythm, all relative to m = min(w, h). */
#define UI_PAD_RATIO 0.035f   /* default inner padding of a surface */
#define UI_GAP_RATIO 0.020f   /* default gap between siblings */
#define UI_RADIUS_RATIO 0.045f /* default corner radius */

/* Derived spacing: keep every component on the same few steps. */
#define UI_PAD_SM_FACTOR 0.66f /* pad * factor  -> small padding */
#define UI_PAD_XS_FACTOR 0.33f /* pad * factor  -> tiny padding */
#define UI_GAP_SM_FACTOR 0.50f /* gap * factor  -> small gap */
#define UI_GAP_XS_FACTOR 0.25f /* gap * factor  -> tiny gap */
#define UI_RADIUS_SM_FACTOR 0.66f /* radius * factor -> inner cards */
#define UI_RADIUS_XS_FACTOR 0.50f /* radius * factor -> buttons */

/* ----------------------------------------------------------- status bar --- */

#define UI_BAR_HEIGHT_RATIO 0.055f /* status bar height / screen height */
#define UI_BAR_HEIGHT_MIN 18       /* px, so tiny panels stay readable */
#define UI_BAR_DOT_RATIO 0.021f    /* status dot diameter (battery level etc.) */
#define UI_BAR_BORDER_W 1          /* hair line under the bar, 0 = none */

/* ----------------------------------------------------------------- deck --- */

#define UI_DECK_SCALE_LANDSCAPE 0.84f /* page size in card view (landscape) */
#define UI_DECK_SCALE_PORTRAIT 0.80f  /* wider cards in portrait */
#define UI_DECK_STEP_FACTOR 1.04f     /* leave a gutter between glass plates */
#define UI_DECK_SIDE_SCALE_SCR 240    /* neighbour size, 1/256 */
#define UI_DECK_SIDE_OPA 190          /* neighbour opacity in card view */
#define UI_DECK_ZOOM_IN_MS 140        /* fullscreen -> card view */
#define UI_DECK_SNAP_MS 240           /* snap to page + grow back (same time) */

/* Deterministic self-test: sweep the deck first->last->first at this speed.
 * The on-screen FPS HUD is driven by the same on/off trigger. */
#define UI_BENCH_PAGES_PER_SEC 1.0f
#define UI_SELFTEST_POLL_MS 200       /* adb command-file poll interval */
#define UI_HUD_UPDATE_MS 1000         /* FPS averaging window */
#define UI_HUD_TICK_MS 250            /* HUD FPS timer granularity */
#define UI_HUD_W_RATIO 0.12f          /* HUD box width / screen width */
#define UI_HUD_H_RATIO 0.06f          /* HUD box height / screen height */
#define UI_HUD_W_MIN 100
#define UI_HUD_H_MIN 36
#define UI_HUD_BG_OPA 220
#define UI_HUD_BORDER_OPA 220

/* Bottom scrub strip + gesture thresholds. */
#define UI_STRIP_W_RATIO 0.55f /* strip width / screen width */
#define UI_STRIP_H_RATIO 0.012f /* strip thickness / screen height */
#define UI_STRIP_MIN_H 4
#define UI_STRIP_BOTTOM_RATIO 0.03f /* gap between strip and screen bottom */
#define UI_STRIP_TOUCH_RATIO 0.15f  /* bottom band that scrubs all pages */
#define UI_SWIPE_RATIO 0.055f       /* horizontal travel that flips a page */
#define UI_DRAG_PAGE_FACTOR 0.90f   /* drag travel equal to one page */
#define UI_STRIP_THUMB_DIV 2        /* thumb width = strip / (pages * div) */
#define UI_STRIP_THUMB_MIN 24       /* px */

/* ----------------------------------------------------------------- glass ---
 * Three layers, each rendered on its own so overlapping surfaces compound:
 *   1 background : wallpaper image (bottom layer, no glass)
 *   2 display    : status bar + page cards
 *   3 control    : widgets inside cards
 */
#define UI_WALLPAPER_DIM_OPA 74 /* dark veil over the wallpaper (0..255) */
#define UI_WALLPAPER_BLUR 0     /* blur of the wallpaper itself, 0 = sharp */

/* Layer 2: status bar + page cards. */
#define UI_DISPLAY_OPA 144      /* tint opacity of glass surfaces (0..255) */
#define UI_DISPLAY_BLUR 8       /* backdrop blur radius in px */
#define UI_DISPLAY_BORDER_OPA 42 /* 1px light rim around glass surfaces */

/* Layer 3: widgets inside cards. */
#define UI_WIDGET_OPA 150       /* tint opacity for inner glass surfaces */
#define UI_WIDGET_BLUR 6        /* backdrop blur radius in px */
#define UI_WIDGET_BORDER_OPA 36 /* rim opacity for inner glass surfaces */

#define UI_GLASS_BORDER_W 1 /* rim width in px */
/* lvgl blur quality: 0 = auto, 1 = speed, 2 = precision */
#define UI_GLASS_BLUR_QUALITY LV_BLUR_QUALITY_SPEED

/* Elevation (drop shadow) of layer-2 page cards. 0 disables it. */
#define UI_CARD_SHADOW_RATIO 0.045f /* shadow blur radius / m */
#define UI_CARD_SHADOW_Y_RATIO 0.012f /* shadow offset-y / m */
#define UI_CARD_SHADOW_OPA 110

/* Accent glow for checked switches and pressed slider knobs. */
#define UI_GLOW_RATIO 0.022f /* glow blur radius / m */
#define UI_GLOW_OPA 76       /* glow opacity, raised while pressed */

/* Sheet (modal panel) sits on the display layer. */
#define UI_SHEET_W_PCT 82
#define UI_SHEET_H_PCT 84
#define UI_SHEET_CLOSE_RATIO 0.08f /* close button size / screen height */
#define UI_SHEET_SCRIM_OPA 196     /* dim behind the sheet (0..255) */
#define UI_SHEET_OPA 238           /* sheet fill: keep underlying text out */

/* Opacity of widget fills (layer 3). */
#define UI_BTN_OPA_FILLED 222
#define UI_BTN_OPA_SUBTLE 96
#define UI_BTN_OPA_OUTLINE 64  /* quiet glass fill */
#define UI_BTN_OPA_DANGER 225
#define UI_BTN_OPA_PRESSED 150 /* pressed feedback for every button style */
#define UI_BTN_BORDER_OPA 28
#define UI_CARD_ACTIVE_OPA 198      /* checked card: matte accent/glass fill */
#define UI_CARD_ACTIVE_BORDER_OPA 105
#define UI_BAR_BG_OPA 150
#define UI_SWITCH_OPA 220

/* ------------------------------------------------------------- typography --- */

#define UI_FONT_BODY_RATIO 0.034f  /* body text / m */
#define UI_FONT_TITLE_RATIO 0.050f /* page + card titles */
#define UI_FONT_SMALL_RATIO 0.029f /* captions, hints */
#define UI_FONT_NUM_RATIO 0.0625f  /* numbers in tiles */
#define UI_FONT_BIG_RATIO 0.140f   /* big clock (Monaspace) */
#define UI_FONT_MIN_PX 10          /* never go below this */
#define UI_FONT_BODY_MIN_PX 12
#define UI_FONT_BODY_BOLD_PX 2     /* title is at least body + this */
#define UI_FONT_NUM_MIN_EXTRA 4    /* num is at least body + this */

/* ---------------------------------------------------------------- widgets --- */

#define UI_BTN_H_RATIO 0.10f  /* default button height / h */
#define UI_SLIDER_H_RATIO 0.02f
#define UI_PROGRESS_MIN_H 4   /* progress bar minimum thickness */
#define UI_DOT_RATIO 0.027f   /* small status dot diameter / m */
#define UI_DOT_MIN 6
#define UI_ICON_BTN_RADIUS_FACTOR 0.66f /* radius * factor */
#define UI_ICON_BTN_PAD_FACTOR 0.25f    /* pad * factor */
#define UI_ICON_BTN_PAD_ROW_FACTOR 0.25f /* gap * factor */

/* ---------------------------------------------------------- page: printer --- */

#define UI_PRINTER_DEVICE_W_PCT 45 /* device card width (large camera pane) */
#define UI_PRINTER_PAD_SCALE 0.66f /* card padding = pad * scale */
#define UI_PRINTER_THUMB_RATIO 0.25f /* job preview size / m */
#define UI_PRINTER_TEMP_ROW_RATIO 0.17f /* temperature row height / h */
#define UI_PRINTER_SHORTCUT_ROW_RATIO 0.12f /* shortcut row height / h */
#define UI_PRINTER_BTN_SM_RATIO 0.08f   /* small buttons (height / h) */
#define UI_PRINTER_BTN_XS_RATIO 0.07f   /* extra small (height / h) */
#define UI_PRINTER_CONTROL_BTN_RATIO 0.11f /* sheet buttons (height / h) */
#define UI_PRINTER_DEVICE_DOT_RATIO 0.027f /* online dot / m */
#define UI_PRINTER_DPAD_SIZE_RATIO 0.285f  /* D-pad wheel diameter / m */
#define UI_PRINTER_DPAD_BTN_RATIO 0.083f   /* one D-pad key diameter / m */

/* --------------------------------------------------------------- page: ai --- */

#define UI_AI_PET_COL_PCT 36    /* right (pet) column width */
#define UI_AI_VOICE_BAR_RATIO 0.10f /* wake bar height / h */
#define UI_AI_STATE_DOT_RATIO 0.020f
#define UI_AI_PET_HEAD_RATIO 0.30f /* pet head diameter / m */
#define UI_AI_PET_EYE_W_DIV 5      /* eye width = head / div */
#define UI_AI_PET_EYE_H_DIV 7      /* eye height = head / div */
#define UI_AI_PET_EYE_OFFSET_DIV 5 /* eye offset x = head / div */
#define UI_AI_PET_EYE_Y_DIV 7      /* eye offset y = head / div */
#define UI_AI_PET_MOUTH_W_DIV 4    /* mouth width = head / div */
#define UI_AI_PET_MOUTH_Y_EXTRA 6  /* gap below the eyes in px */
#define UI_AI_PET_ANT_W 2          /* antenna stem width in px */
#define UI_AI_PET_ANT_LEN_DIV 4    /* antenna length = head / div */
#define UI_AI_PET_ANT_DOT_DIV 8    /* antenna tip diameter = head / div */
#define UI_AI_PET_BOX_SCALE 1.5f   /* clickable box = head * scale */
#define UI_AI_PET_HEAD_Y_DIV 8     /* head offset-y = head / div */
#define UI_AI_PET_FACE_H_MIN 4     /* minimum face feature height (px) */
#define UI_AI_PET_EYE_GROW_PX 3    /* listening: eyes taller by this */
#define UI_AI_PET_EYE_SHRINK_PX 3  /* thinking: eyes shorter by this */
#define UI_AI_PET_EYE_BLINK_PX 2   /* blink: eye height */
#define UI_AI_PET_MOUTH_STEPS 4    /* speaking: number of mouth steps */
#define UI_AI_PET_MOUTH_STEP_PX 4  /* speaking: mouth height per step */
#define UI_AI_PET_BLINK_TICKS 30   /* blink period in animation ticks */
#define UI_AI_PET_TICK_MS 120      /* pet animation tick */
#define UI_AI_PET_IMG_LIFT_PX 6    /* pet image: lift while listening (px) */
#define UI_AI_PET_IMG_DROOP_PX 3   /* pet image: droop while thinking (px) */
#define UI_AI_PET_IMG_BOUNCE_PX 5  /* pet image: speaking bounce amplitude (px) */
#define UI_AI_PET_IMG_IDLE_BOB_PX 2    /* pet image: idle breathing amplitude (px) */
#define UI_AI_PET_IMG_IDLE_PERIOD_TICKS 10 /* pet image: idle breathing half-period */
#define UI_AI_PET_IMG_SWAY_PX 1        /* pet image: tiny listening/thinking bob (px) */
#define UI_AI_PET_IMG_LISTEN_PERIOD_TICKS 8 /* listening bob half-period */
#define UI_AI_PET_IMG_THINK_PERIOD_TICKS 10 /* thinking bob half-period */
#define UI_AI_PET_IMG_SPEAK_PERIOD_TICKS 4  /* speaking bounce half-period */
#define UI_AI_PET_IMG_GREET_BOUNCE_PX 8    /* pet image: tap-reaction bounce (px) */
#define UI_AI_PET_IMG_GREET_PERIOD_TICKS 3 /* tap-reaction bounce half-period */
#define UI_AI_PET_GREET_TICKS 6            /* tap-reaction duration in animation ticks */
/* Demo driver timings (simulated VAD etc.) */
#define UI_AI_LISTEN_TICKS 12   /* 100ms ticks while "listening" */
#define UI_AI_WAIT_TICKS 60     /* timeout waiting for the bridge */
#define UI_AI_SPEAK_BASE_TICKS 20 /* minimum speaking time */
#define UI_AI_SPEAK_PER_CHAR 2  /* extra ticks per reply character */
#define UI_AI_SPEAK_MAX_TICKS 80
#define UI_AI_WEATHER_REFRESH_SEC 30  /* weather refresh period (bridge caches) */
#define UI_AI_WEATHER_RETRY_SEC 15    /* weather retry after a failed request */

/* ------------------------------------------------------------- page: home --- */

#define UI_HOME_TILE_W_PCT 32        /* three tiles per row */
#define UI_HOME_TILE_H_RATIO 0.15f   /* tile height / screen height */
#define UI_HOME_SWITCH_W_RATIO 0.075f /* compact on/off switch width / m */
#define UI_HOME_SWITCH_H_RATIO 0.040f /* compact on/off switch height / m */
#define UI_HOME_LIGHT_TILE_W_PCT 49   /* two light cards per row */
#define UI_HOME_LIGHT_TILE_H_RATIO 0.30f
#define UI_HOME_LIGHT_SLIDER_H_RATIO 0.034f
#define UI_HOME_LIGHT_VALUE_W_RATIO 0.085f
#define UI_HOME_LIGHT_ON_BORDER_OPA 120
#define UI_HOME_ORB_RATIO 0.100f      /* round power orb diameter / h */
#define UI_ICON_WELL_RATIO 0.056f     /* shortcut icon cup diameter / m */

/* ---------------------------------------------------------------- palette --- */

#define UI_COLOR_BG 0x0E1116        /* screen background without wallpaper */
#define UI_COLOR_CARD 0x1A2029      /* fallback card colour */
#define UI_COLOR_PANEL 0x232B36     /* inner surface fallback */
#define UI_COLOR_CARD_HI 0x232C39   /* raised surface (thumbnails, chips) */
#define UI_COLOR_TRACK 0x2C3644     /* outlines, progress track */
#define UI_COLOR_ACCENT 0x3B82F6    /* primary accent */
#define UI_COLOR_ACCENT2 0x22C55E   /* success / online */
#define UI_COLOR_TEXT 0xF4F8FF      /* primary text */
#define UI_COLOR_TEXT_DIM 0xC3D2E3  /* secondary text */
#define UI_COLOR_DANGER 0xE54B4B
#define UI_COLOR_WARNING 0xF09A17

/* Glass tints (layer 2 / layer 3) and their rim colour. */
#define UI_COLOR_GLASS_DISPLAY 0x101B29
#define UI_COLOR_GLASS_WIDGET 0x182435
#define UI_COLOR_GLASS_BORDER 0xFFFFFF
#define UI_COLOR_SHADOW 0x000000

/* -------------------------------------------------------------- misc/limits --- */

#define UI_UPLOAD_MAX_BYTES (8 * 1024 * 1024) /* wallpaper upload limit */
#define UI_STATUS_BATTERY_DEMO 78             /* placeholder until the backend */

#endif
