/*
 * Copyright (c) 2024 The ZMK Contributors
 * SPDX-License-Identifier: MIT
 *
 * Prospector Display Layouts - Scanner Mode Manager
 *
 * Manages switching between Operator and Radii layouts.
 * Use prospector_layouts_next()/prev() to switch layouts.
 */

#include "prospector_layouts.h"
#include "display_settings.h"
#include "operator_layout.h"
#include "radii_layout.h"
#include "field_layout.h"
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(prospector_layouts, CONFIG_ZMK_LOG_LEVEL);

/* Available layouts: Field, Operator, and Radii */
static prospector_layout_t current_layout = PROSPECTOR_LAYOUT_OPERATOR;
static uint8_t current_palette = 0;
static lv_obj_t *parent_obj = NULL;
static bool initialized = false;

static inline uint8_t clamp_palette(uint8_t palette) {
    return (palette > 3) ? 3 : palette;
}

void prospector_get_modifier_order(prospector_mod_t out[4]) {
    static const prospector_mod_t default_order[4] = {
        PROSPECTOR_MOD_GUI,
        PROSPECTOR_MOD_ALT,
        PROSPECTOR_MOD_CTRL,
        PROSPECTOR_MOD_SHIFT,
    };

#ifdef CONFIG_PROSPECTOR_MODIFIER_ORDER
    const char *cfg = CONFIG_PROSPECTOR_MODIFIER_ORDER;
    prospector_mod_t parsed[4];
    uint8_t seen = 0;
    bool valid = true;

    for (int i = 0; i < 4; i++) {
        char c = cfg[i];
        if (c == '\0') {
            valid = false;
            break;
        }
        prospector_mod_t mod;
        switch (c) {
        case 'G':
        case 'g':
            mod = PROSPECTOR_MOD_GUI;
            break;
        case 'A':
        case 'a':
            mod = PROSPECTOR_MOD_ALT;
            break;
        case 'C':
        case 'c':
            mod = PROSPECTOR_MOD_CTRL;
            break;
        case 'S':
        case 's':
            mod = PROSPECTOR_MOD_SHIFT;
            break;
        default:
            valid = false;
            break;
        }
        if (!valid || (seen & (1U << mod))) {
            valid = false;
            break;
        }
        seen |= (1U << mod);
        parsed[i] = mod;
    }

    if (valid && seen == 0x0F) {
        for (int i = 0; i < 4; i++) {
            out[i] = parsed[i];
        }
        return;
    }
#endif

    for (int i = 0; i < 4; i++) {
        out[i] = default_order[i];
    }
}

/* Cached data for layout switching */
static struct prospector_keyboard_data cached_data = {0};

/* Forward declarations */
static void destroy_current_layout(void);
static void create_current_layout(void);
static void update_current_layout(void);

void prospector_layouts_init(lv_obj_t *parent) {
    if (initialized) {
        LOG_WRN("Prospector layouts already initialized");
        return;
    }

    parent_obj = parent;

    /* Load persisted or Kconfig-default palette and apply to all layouts before creation */
    current_palette = clamp_palette(display_settings_get_palette());
    field_layout_set_palette(current_palette);
    operator_layout_set_palette(current_palette);
    radii_layout_set_palette(current_palette);

    /* Create initial layout (Operator) */
    create_current_layout();

    initialized = true;
    LOG_INF("Prospector layouts initialized (%s, palette=%u)",
            prospector_layouts_get_name(current_layout), current_palette);
}

void prospector_layouts_destroy(void) {
    if (!initialized) {
        return;
    }

    destroy_current_layout();

    parent_obj = NULL;
    initialized = false;
    LOG_INF("Prospector layouts destroyed");
}

void prospector_layouts_set_style(prospector_layout_t layout) {
    if (!initialized) return;

    /* Support Field, Operator, and Radii */
    if (layout != PROSPECTOR_LAYOUT_FIELD &&
        layout != PROSPECTOR_LAYOUT_OPERATOR &&
        layout != PROSPECTOR_LAYOUT_RADII) {
        layout = PROSPECTOR_LAYOUT_OPERATOR;
    }

    if (layout == current_layout) {
        return;
    }

    /* Switch layout (preserve active palette across layout switches) */
    destroy_current_layout();
    current_layout = layout;
    field_layout_set_palette(current_palette);
    operator_layout_set_palette(current_palette);
    radii_layout_set_palette(current_palette);
    create_current_layout();
    update_current_layout();

    LOG_INF("Layout switched to %s", prospector_layouts_get_name(current_layout));
}

prospector_layout_t prospector_layouts_get_style(void) {
    return current_layout;
}

void prospector_layouts_next(void) {
    if (!initialized) return;

    /* Cycle: Field -> Operator -> Radii -> Field */
    prospector_layout_t next;
    switch (current_layout) {
    case PROSPECTOR_LAYOUT_FIELD:
        next = PROSPECTOR_LAYOUT_OPERATOR;
        break;
    case PROSPECTOR_LAYOUT_OPERATOR:
        next = PROSPECTOR_LAYOUT_RADII;
        break;
    case PROSPECTOR_LAYOUT_RADII:
    default:
        next = PROSPECTOR_LAYOUT_FIELD;
        break;
    }
    prospector_layouts_set_style(next);
}

void prospector_layouts_prev(void) {
    if (!initialized) return;

    /* Cycle reverse: Field <- Operator <- Radii <- Field */
    prospector_layout_t prev;
    switch (current_layout) {
    case PROSPECTOR_LAYOUT_FIELD:
        prev = PROSPECTOR_LAYOUT_RADII;
        break;
    case PROSPECTOR_LAYOUT_OPERATOR:
        prev = PROSPECTOR_LAYOUT_FIELD;
        break;
    case PROSPECTOR_LAYOUT_RADII:
    default:
        prev = PROSPECTOR_LAYOUT_OPERATOR;
        break;
    }
    prospector_layouts_set_style(prev);
}

void prospector_layouts_update(const struct prospector_keyboard_data *data) {
    if (!initialized || data == NULL) {
        return;
    }

    /* Cache data for layout switching */
    cached_data = *data;

    update_current_layout();
}

void prospector_layouts_cycle_palette(void) {
    if (!initialized) return;

    prospector_layouts_set_palette((uint8_t)((current_palette + 1U) % 4U));
}

void prospector_layouts_set_palette(uint8_t palette) {
    current_palette = clamp_palette(palette);
    field_layout_set_palette(current_palette);
    operator_layout_set_palette(current_palette);
    radii_layout_set_palette(current_palette);
}

uint8_t prospector_layouts_get_palette(void) {
    return current_palette;
}

const char *prospector_layouts_get_name(prospector_layout_t layout) {
    switch (layout) {
    case PROSPECTOR_LAYOUT_CLASSIC:
        return "Classic";
    case PROSPECTOR_LAYOUT_FIELD:
        return "Field";
    case PROSPECTOR_LAYOUT_OPERATOR:
        return "Operator";
    case PROSPECTOR_LAYOUT_RADII:
        return "Radii";
    default:
        return "Unknown";
    }
}

/* ========== Internal Functions ========== */

static void destroy_current_layout(void) {
    switch (current_layout) {
    case PROSPECTOR_LAYOUT_FIELD:
        field_layout_destroy();
        break;
    case PROSPECTOR_LAYOUT_OPERATOR:
        operator_layout_destroy();
        break;
    case PROSPECTOR_LAYOUT_RADII:
        radii_layout_destroy();
        break;
    default:
        break;
    }
}

static void create_current_layout(void) {
    if (!parent_obj) return;

    switch (current_layout) {
    case PROSPECTOR_LAYOUT_FIELD:
        field_layout_create(parent_obj);
        break;
    case PROSPECTOR_LAYOUT_OPERATOR:
        operator_layout_create(parent_obj);
        break;
    case PROSPECTOR_LAYOUT_RADII:
        radii_layout_create(parent_obj);
        break;
    default:
        /* Fallback to Operator */
        current_layout = PROSPECTOR_LAYOUT_OPERATOR;
        operator_layout_create(parent_obj);
        break;
    }
}

static void update_current_layout(void) {
    /* Convert cached data to layout-specific update calls */
    uint8_t active_layer = cached_data.active_layer;
    const char *layer_name = cached_data.current_layer_name[0]
                             ? cached_data.current_layer_name : "BASE";

    uint8_t battery_level = cached_data.battery_level;
    bool battery_connected = cached_data.has_dynamic_data && battery_level > 0;

    /* Peripheral batteries: build arrays for all 3 possible peripherals */
    uint8_t peripheral_battery[OPERATOR_MAX_PERIPHERALS];
    bool peripheral_connected[OPERATOR_MAX_PERIPHERALS];
    for (int i = 0; i < OPERATOR_MAX_PERIPHERALS; i++) {
        peripheral_battery[i] = cached_data.peripheral_battery[i];
        peripheral_connected[i] = cached_data.has_dynamic_data && peripheral_battery[i] > 0;
    }

    uint8_t wpm = cached_data.wpm_value;
    uint8_t modifier_flags = cached_data.modifier_flags;
    bool caps_word = cached_data.caps_word;

    bool usb_connected = cached_data.usb_connected;
    uint8_t ble_profile = cached_data.profile_slot;
    bool ble_connected = cached_data.ble_connected;
    bool ble_bonded = cached_data.ble_bonded;

    switch (current_layout) {
    case PROSPECTOR_LAYOUT_FIELD:
        field_layout_update(
            active_layer, layer_name,
            battery_level, battery_connected,
            peripheral_battery[0], peripheral_connected[0],
            wpm, modifier_flags, caps_word,
            usb_connected, ble_profile,
            ble_connected, ble_bonded
        );
        break;
    case PROSPECTOR_LAYOUT_OPERATOR:
        operator_layout_update(
            active_layer, layer_name,
            battery_level, battery_connected,
            peripheral_battery, peripheral_connected,
            wpm, modifier_flags, caps_word,
            usb_connected, ble_profile,
            ble_connected, ble_bonded
        );
        break;
    case PROSPECTOR_LAYOUT_RADII:
        radii_layout_update(
            active_layer, layer_name,
            battery_level, battery_connected,
            peripheral_battery[0], peripheral_connected[0],
            modifier_flags, caps_word, usb_connected, ble_profile
        );
        break;
    default:
        break;
    }
}
