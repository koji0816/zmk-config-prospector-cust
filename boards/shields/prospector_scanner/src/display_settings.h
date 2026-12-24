/*
 * Copyright (c) 2024 The ZMK Contributors
 * SPDX-License-Identifier: MIT
 *
 * Display Settings - NVS Persistence for Scanner Display
 *
 * Persists user-configurable display settings across reboots using
 * Zephyr Settings Subsystem (NVS backend). Settings are loaded at boot.
 * Call display_settings_save_if_dirty() when leaving a settings screen.
 *
 * Settings stored:
 *   - Brightness (auto/manual mode, manual level)
 *   - Layer display (max layers, slide mode)
 *   - Scanner channel filter
 *   - Display layout style
 *   - Scanner battery visibility
 *   - Color palette index
 */

#ifndef DISPLAY_SETTINGS_H
#define DISPLAY_SETTINGS_H

#include <stdint.h>
#include <stdbool.h>
#include <zephyr/sys/util.h>

/* ========== Display & Touch Rotation ========== */

#ifdef CONFIG_PROSPECTOR_DISPLAY_ROTATION
#define PROSPECTOR_BASE_ROTATION CONFIG_PROSPECTOR_DISPLAY_ROTATION
#else
#define PROSPECTOR_BASE_ROTATION 90
#endif

#if IS_ENABLED(CONFIG_PROSPECTOR_ROTATE_DISPLAY_180)
#define PROSPECTOR_EFFECTIVE_ROTATION ((PROSPECTOR_BASE_ROTATION + 180) % 360)
#else
#define PROSPECTOR_EFFECTIVE_ROTATION (PROSPECTOR_BASE_ROTATION % 360)
#endif

/**
 * Apply configured ST7789V display orientation and LVGL resolution/flush
 * callback for PROSPECTOR_EFFECTIVE_ROTATION (0, 90, 180, or 270 degrees).
 * Call early in zmk_display_status_screen() before creating widgets.
 */
void prospector_display_apply_rotation(void);

/**
 * Initialize the display settings subsystem.
 * Loads saved settings from NVS flash. Call once during display init.
 */
void display_settings_init(void);

/**
 * Save settings to NVS if any value has changed since last save.
 * Call when leaving a settings screen (swipe away, screen transition).
 * No-op if nothing changed.
 */
void display_settings_save_if_dirty(void);

/* ========== Brightness ========== */

bool display_settings_get_auto_brightness(void);
void display_settings_set_auto_brightness(bool enabled);

uint8_t display_settings_get_manual_brightness(void);
void display_settings_set_manual_brightness(uint8_t level);

/* ========== Layer Display ========== */

uint8_t display_settings_get_max_layers(void);
void display_settings_set_max_layers(uint8_t max);

bool display_settings_get_layer_slide_mode(void);
void display_settings_set_layer_slide_mode(bool enabled);

/* ========== Scanner Channel ========== */

uint8_t display_settings_get_channel(void);
void display_settings_set_channel(uint8_t channel);

/* ========== Layout Style ========== */

uint8_t display_settings_get_layout(void);
void display_settings_set_layout(uint8_t layout);

/* ========== Scanner Battery Visibility ========== */

bool display_settings_get_battery_visible(void);
void display_settings_set_battery_visible(bool visible);

/* ========== Color Palette ========== */

uint8_t display_settings_get_palette(void);
void display_settings_set_palette(uint8_t palette);

#endif /* DISPLAY_SETTINGS_H */
