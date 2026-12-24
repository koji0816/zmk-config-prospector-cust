/*
 * Copyright (c) 2024 The ZMK Contributors
 * SPDX-License-Identifier: MIT
 *
 * Prospector Display Layouts - Inspired by carrefinho's feat/new-status-screens
 * Original layouts: https://github.com/carrefinho/prospector-zmk-module
 *
 * This implementation adapts the original designs for scanner mode,
 * using Periodic Advertising data instead of direct keyboard access.
 *
 * Layout Styles:
 * - CLASSIC: Large centered layer name with roller animation (FR_Regular_48 style)
 * - FIELD: Clean layout with layer name, battery bars, modifiers (FR_Regular_36 style)
 * - OPERATOR: Minimalist with dot indicators for layers
 * - RADII: Circular wheel-based layer indicator with rotation animation
 */

#pragma once

#include <lvgl.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Prospector display layout styles
 */
typedef enum {
    PROSPECTOR_LAYOUT_CLASSIC = 0,   /* Large roller-style layer display */
    PROSPECTOR_LAYOUT_FIELD,         /* Clean modern layout */
    PROSPECTOR_LAYOUT_OPERATOR,      /* Minimalist dot indicators */
    PROSPECTOR_LAYOUT_RADII,         /* Circular wheel indicator */
    PROSPECTOR_LAYOUT_COUNT
} prospector_layout_t;

/**
 * @brief Logical modifier identities for configurable display order
 */
typedef enum {
    PROSPECTOR_MOD_GUI = 0,
    PROSPECTOR_MOD_ALT,
    PROSPECTOR_MOD_CTRL,
    PROSPECTOR_MOD_SHIFT,
} prospector_mod_t;

/**
 * @brief Resolve CONFIG_PROSPECTOR_MODIFIER_ORDER into 4 modifier slots
 *
 * Accepts 4 unique chars from G/A/C/S (case-insensitive).
 * Falls back to GACS (GUI, Alt, Ctrl, Shift) if malformed or short.
 */
void prospector_get_modifier_order(prospector_mod_t out[4]);

/**
 * @brief Check whether a logical modifier is active in HID modifier flags
 */
static inline bool prospector_mod_is_active(uint8_t modifier_flags, prospector_mod_t mod) {
    switch (mod) {
    case PROSPECTOR_MOD_CTRL:  return (modifier_flags & 0x11) != 0;
    case PROSPECTOR_MOD_SHIFT: return (modifier_flags & 0x22) != 0;
    case PROSPECTOR_MOD_ALT:   return (modifier_flags & 0x44) != 0;
    case PROSPECTOR_MOD_GUI:   return (modifier_flags & 0x88) != 0;
    default:                   return false;
    }
}

/**
 * @brief Keyboard data for display (from Periodic ADV)
 */
struct prospector_keyboard_data {
    /* Dynamic data (from dynamic packet) */
    uint8_t active_layer;
    char current_layer_name[8];
    uint8_t modifier_flags;
    bool caps_word;
    uint8_t wpm_value;
    uint8_t battery_level;
    uint8_t peripheral_battery[3];
    uint8_t profile_slot;
    uint8_t connection_count;
    uint8_t indicator_flags;
    bool ble_connected;
    bool ble_bonded;
    bool usb_connected;

    /* Static data (from static packet) */
    char keyboard_name[24];
    uint8_t layer_count;
    char layer_names[10][8];
    int8_t peripheral_rssi[3];

    /* Validity flags */
    bool has_dynamic_data;
    bool has_static_data;
};

/**
 * @brief Initialize prospector layouts module
 * @param parent Parent LVGL object for layouts
 */
void prospector_layouts_init(lv_obj_t *parent);

/**
 * @brief Destroy prospector layouts and free resources
 */
void prospector_layouts_destroy(void);

/**
 * @brief Set the current layout style
 * @param layout Layout style to display
 */
void prospector_layouts_set_style(prospector_layout_t layout);

/**
 * @brief Get the current layout style
 * @return Current layout style
 */
prospector_layout_t prospector_layouts_get_style(void);

/**
 * @brief Cycle to the next layout style
 */
void prospector_layouts_next(void);

/**
 * @brief Cycle to the previous layout style
 */
void prospector_layouts_prev(void);

/**
 * @brief Update display with new keyboard data
 * @param data Keyboard data from Periodic ADV
 */
void prospector_layouts_update(const struct prospector_keyboard_data *data);

/**
 * @brief Cycle the color palette of the current layout
 */
void prospector_layouts_cycle_palette(void);

/**
 * @brief Set the color palette across all layouts (clamped 0..3)
 * @param palette Palette index 0..3
 */
void prospector_layouts_set_palette(uint8_t palette);

/**
 * @brief Get the current color palette index (0..3)
 * @return Palette index 0..3
 */
uint8_t prospector_layouts_get_palette(void);

/**
 * @brief Get the name of a layout style
 * @param layout Layout style
 * @return Human-readable name
 */
const char *prospector_layouts_get_name(prospector_layout_t layout);

#ifdef __cplusplus
}
#endif
