/*
 * Copyright (c) 2024 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 */

#include "touch_handler.h"
#include "display_settings.h"
#include "events/swipe_gesture_event.h"
// Message queue removed - using ZMK event system for thread-safe architecture

/* Weak function - overridden by display_settings_widget.c when included */
__attribute__((weak)) bool display_settings_is_interacting(void) {
    return false;  /* Default: never blocking */
}

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if IS_ENABLED(CONFIG_PROSPECTOR_TOUCH_ENABLED)

#include <zephyr/input/input.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>  // INPUT_KEY_DOWN, etc.
#include <lvgl.h>
#include <zmk/event_manager.h>

#define TOUCH_NODE DT_NODELABEL(touch_sensor)

#if !DT_NODE_EXISTS(TOUCH_NODE)
#error "Touch sensor device tree node not found"
#endif

/* Physical CST816S touch coordinate bounds (240x280 native portrait panel) */
#define TOUCH_PANEL_MAX_X 239
#define TOUCH_PANEL_MAX_Y 279

// Swipe gesture detection settings
#define SWIPE_THRESHOLD 30  // Minimum pixels for valid swipe

// Touch event state
static struct touch_event_data last_event = {0};
static touch_event_callback_t registered_callback = NULL;
static volatile bool touch_active = false;
static bool prev_touch_active = false;  // Track previous state to detect touch start

// LVGL input device
static lv_indev_t *lvgl_indev = NULL;

// Current touch coordinates (accumulated from INPUT_ABS_X/Y events, read by LVGL thread)
static volatile uint16_t current_x = 0;
static volatile uint16_t current_y = 0;
static bool x_updated = false;
static bool y_updated = false;

// Swipe gesture state
static struct {
    int16_t start_x;
    int16_t start_y;
    int64_t start_time;
    bool in_progress;
} swipe_state = {0};

// Cooldown to prevent rapid-fire swipe events (prevents freeze)
#define SWIPE_COOLDOWN_MS 400
static int64_t last_swipe_time = 0;

// Flag to prevent duplicate events (hardware gesture + software detection)
static bool swipe_already_raised = false;

// Double-tap detection
#define DOUBLE_TAP_THRESHOLD 10   /* Max movement for tap (pixels) */
#define DOUBLE_TAP_INTERVAL_MS 350 /* Max interval between two taps */
static int64_t last_tap_time = 0;

/* ========== Rotation-Aware Coordinate & Gesture Transforms ========== */

/* Map native CST816S touch point (0..239 x 0..279) to logical display coords */
static void touch_transform_point(uint16_t raw_x, uint16_t raw_y,
                                  int32_t *out_x, int32_t *out_y) {
    int32_t logical_x;
    int32_t logical_y;
    int32_t max_x;
    int32_t max_y;

#if PROSPECTOR_EFFECTIVE_ROTATION == 0
    logical_x = (int32_t)raw_x;
    logical_y = (int32_t)raw_y;
    max_x = TOUCH_PANEL_MAX_X;
    max_y = TOUCH_PANEL_MAX_Y;
#elif PROSPECTOR_EFFECTIVE_ROTATION == 90
    logical_x = (int32_t)raw_y;
    logical_y = TOUCH_PANEL_MAX_X - (int32_t)raw_x;
    max_x = TOUCH_PANEL_MAX_Y;
    max_y = TOUCH_PANEL_MAX_X;
#elif PROSPECTOR_EFFECTIVE_ROTATION == 180
    logical_x = TOUCH_PANEL_MAX_X - (int32_t)raw_x;
    logical_y = TOUCH_PANEL_MAX_Y - (int32_t)raw_y;
    max_x = TOUCH_PANEL_MAX_X;
    max_y = TOUCH_PANEL_MAX_Y;
#elif PROSPECTOR_EFFECTIVE_ROTATION == 270
    logical_x = TOUCH_PANEL_MAX_Y - (int32_t)raw_y;
    logical_y = (int32_t)raw_x;
    max_x = TOUCH_PANEL_MAX_Y;
    max_y = TOUCH_PANEL_MAX_X;
#else
#error "Unsupported PROSPECTOR_EFFECTIVE_ROTATION (expected 0, 90, 180, or 270)"
#endif

    if (logical_x < 0) {
        logical_x = 0;
    } else if (logical_x > max_x) {
        logical_x = max_x;
    }

    if (logical_y < 0) {
        logical_y = 0;
    } else if (logical_y > max_y) {
        logical_y = max_y;
    }

    *out_x = logical_x;
    *out_y = logical_y;
}

/* Map native CST816S delta (raw_dx, raw_dy) to logical display delta */
static void touch_transform_delta(int16_t raw_dx, int16_t raw_dy,
                                  int16_t *out_dx, int16_t *out_dy) {
#if PROSPECTOR_EFFECTIVE_ROTATION == 0
    *out_dx = raw_dx;
    *out_dy = raw_dy;
#elif PROSPECTOR_EFFECTIVE_ROTATION == 90
    *out_dx = raw_dy;
    *out_dy = (int16_t)(-raw_dx);
#elif PROSPECTOR_EFFECTIVE_ROTATION == 180
    *out_dx = (int16_t)(-raw_dx);
    *out_dy = (int16_t)(-raw_dy);
#elif PROSPECTOR_EFFECTIVE_ROTATION == 270
    *out_dx = (int16_t)(-raw_dy);
    *out_dy = raw_dx;
#else
#error "Unsupported PROSPECTOR_EFFECTIVE_ROTATION (expected 0, 90, 180, or 270)"
#endif
}

/* Map CST816S hardware gesture direction (panel native 0 deg) to rotated direction */
static enum swipe_direction touch_transform_hw_gesture(enum swipe_direction raw_dir) {
#if PROSPECTOR_EFFECTIVE_ROTATION == 0
    return raw_dir;
#elif PROSPECTOR_EFFECTIVE_ROTATION == 90
    switch (raw_dir) {
        case SWIPE_DIRECTION_UP:    return SWIPE_DIRECTION_LEFT;
        case SWIPE_DIRECTION_DOWN:  return SWIPE_DIRECTION_RIGHT;
        case SWIPE_DIRECTION_LEFT:  return SWIPE_DIRECTION_DOWN;
        case SWIPE_DIRECTION_RIGHT: return SWIPE_DIRECTION_UP;
        default:                    return raw_dir;
    }
#elif PROSPECTOR_EFFECTIVE_ROTATION == 180
    switch (raw_dir) {
        case SWIPE_DIRECTION_UP:    return SWIPE_DIRECTION_DOWN;
        case SWIPE_DIRECTION_DOWN:  return SWIPE_DIRECTION_UP;
        case SWIPE_DIRECTION_LEFT:  return SWIPE_DIRECTION_RIGHT;
        case SWIPE_DIRECTION_RIGHT: return SWIPE_DIRECTION_LEFT;
        default:                    return raw_dir;
    }
#elif PROSPECTOR_EFFECTIVE_ROTATION == 270
    switch (raw_dir) {
        case SWIPE_DIRECTION_UP:    return SWIPE_DIRECTION_RIGHT;
        case SWIPE_DIRECTION_DOWN:  return SWIPE_DIRECTION_LEFT;
        case SWIPE_DIRECTION_LEFT:  return SWIPE_DIRECTION_UP;
        case SWIPE_DIRECTION_RIGHT: return SWIPE_DIRECTION_DOWN;
        default:                    return raw_dir;
    }
#else
#error "Unsupported PROSPECTOR_EFFECTIVE_ROTATION (expected 0, 90, 180, or 270)"
#endif
}

// Helper function to raise swipe gesture event (thread-safe)
// Uses ZMK event system - listener runs in main thread, safe for LVGL
static void raise_swipe_event(enum swipe_direction direction) {
    static const char *const dir_name[] = {"UP", "DOWN", "LEFT", "RIGHT", "DOUBLE_TAP"};
    const char *name = (direction >= 0 && (size_t)direction < ARRAY_SIZE(dir_name))
                           ? dir_name[direction]
                           : "UNKNOWN";

    // Cooldown check - prevent rapid consecutive swipes that cause freeze
    int64_t now = k_uptime_get();
    if ((now - last_swipe_time) < SWIPE_COOLDOWN_MS) {
        LOG_DBG("Swipe blocked - cooldown active (%lld ms remaining)",
                SWIPE_COOLDOWN_MS - (now - last_swipe_time));
        return;
    }

    // Block swipe during UI interaction (slider drag, etc.)
    if (display_settings_is_interacting()) {
        LOG_DBG("Swipe blocked - UI interaction in progress");
        return;
    }

    last_swipe_time = now;
    ARG_UNUSED(name);
    LOG_INF("Raising ZMK swipe event: %s", name);

    // Use ZMK event system - thread-safe, listener runs in main thread
    // No message queue needed - ZMK event manager handles synchronization
    raise_zmk_swipe_gesture_event(
        (struct zmk_swipe_gesture_event){.direction = direction}
    );
}

/**
 * Input event callback for CST816S touch sensor
 *
 * This receives INPUT_BTN_TOUCH, INPUT_ABS_X, INPUT_ABS_Y events from Zephyr
 */
// External callback registration function that can be called from scanner_display.c
extern void touch_handler_late_register_callback(touch_event_callback_t callback);

static void touch_input_callback(struct input_event *evt, void *user_data) {
    ARG_UNUSED(user_data);
    LOG_DBG("INPUT EVENT: type=%d code=%d value=%d", evt->type, evt->code, evt->value);

    switch (evt->code) {
        case INPUT_KEY_DOWN:
            // CST816S hardware gesture: native DOWN -> rotated logical direction
            if (evt->value == 1) {
                LOG_INF("HW GESTURE: raw DOWN (rot=%d)", PROSPECTOR_EFFECTIVE_ROTATION);
                swipe_already_raised = true;
                raise_swipe_event(touch_transform_hw_gesture(SWIPE_DIRECTION_DOWN));
            }
            break;

        case INPUT_KEY_UP:
            if (evt->value == 1) {
                LOG_INF("HW GESTURE: raw UP (rot=%d)", PROSPECTOR_EFFECTIVE_ROTATION);
                swipe_already_raised = true;
                raise_swipe_event(touch_transform_hw_gesture(SWIPE_DIRECTION_UP));
            }
            break;

        case INPUT_KEY_LEFT:
            if (evt->value == 1) {
                LOG_INF("HW GESTURE: raw LEFT (rot=%d)", PROSPECTOR_EFFECTIVE_ROTATION);
                swipe_already_raised = true;
                raise_swipe_event(touch_transform_hw_gesture(SWIPE_DIRECTION_LEFT));
            }
            break;

        case INPUT_KEY_RIGHT:
            if (evt->value == 1) {
                LOG_INF("HW GESTURE: raw RIGHT (rot=%d)", PROSPECTOR_EFFECTIVE_ROTATION);
                swipe_already_raised = true;
                raise_swipe_event(touch_transform_hw_gesture(SWIPE_DIRECTION_RIGHT));
            }
            break;

        case INPUT_ABS_X:
            // Store X coordinate
            current_x = (uint16_t)evt->value;
            x_updated = true;
            LOG_DBG("X: %d", (int)current_x);
            break;

        case INPUT_ABS_Y:
            // Store Y coordinate
            current_y = (uint16_t)evt->value;
            y_updated = true;
            LOG_DBG("Y: %d", (int)current_y);
            break;

        case INPUT_BTN_TOUCH: {
            // Touch state changed
            bool is_active = (evt->value != 0);
            uint16_t x_snap = current_x;
            uint16_t y_snap = current_y;
            touch_active = is_active;
            LOG_DBG("BTN_TOUCH event: value=%d, prev_active=%d, new_active=%d",
                    evt->value, prev_touch_active, is_active);

            // Wait for coordinates to be updated
            if (!x_updated || !y_updated) {
                LOG_DBG("Touch event before coordinates updated, using previous values");
            }

            // Update last event with complete coordinates
            last_event.x = x_snap;
            last_event.y = y_snap;
            last_event.touched = is_active;
            last_event.timestamp = k_uptime_get_32();

            // Detect touch start (false -> true transition)
            bool touch_started = is_active && !prev_touch_active;

            LOG_DBG("Touch state: touch_active=%d, prev_touch_active=%d, touch_started=%d",
                    is_active, prev_touch_active, touch_started);

            if (touch_started) {
                // Touch DOWN - record start position and clear duplicate flag
                swipe_state.start_x = (int16_t)x_snap;
                swipe_state.start_y = (int16_t)y_snap;
                swipe_state.start_time = k_uptime_get();
                swipe_state.in_progress = true;
                swipe_already_raised = false;  // Clear for new touch sequence

                LOG_DBG("Touch DOWN at (%d, %d)", x_snap, y_snap);

                // Reset coordinate update flags for next touch
                x_updated = false;
                y_updated = false;
            } else if (is_active) {
                // Touch is being held (dragging) - just log current position (reduced logging)
                LOG_DBG("Dragging at (%d, %d)", x_snap, y_snap);
            } else {
                // Touch UP - Software swipe or tap detection
                if (!swipe_already_raised && swipe_state.in_progress) {
                    int16_t raw_dx = (int16_t)x_snap - swipe_state.start_x;
                    int16_t raw_dy = (int16_t)y_snap - swipe_state.start_y;
                    int16_t dx = 0;
                    int16_t dy = 0;

                    touch_transform_delta(raw_dx, raw_dy, &dx, &dy);

                    int16_t abs_dx = (dx < 0) ? -dx : dx;
                    int16_t abs_dy = (dy < 0) ? -dy : dy;

                    if (abs_dy > abs_dx && abs_dy > SWIPE_THRESHOLD) {
                        LOG_INF("SW SWIPE: %s (dy=%d)", dy > 0 ? "DOWN" : "UP", dy);
                        raise_swipe_event(dy > 0 ? SWIPE_DIRECTION_DOWN : SWIPE_DIRECTION_UP);
                    } else if (abs_dx > abs_dy && abs_dx > SWIPE_THRESHOLD) {
                        LOG_INF("SW SWIPE: %s (dx=%d)", dx > 0 ? "RIGHT" : "LEFT", dx);
                        raise_swipe_event(dx > 0 ? SWIPE_DIRECTION_RIGHT : SWIPE_DIRECTION_LEFT);
                    } else if (abs_dx <= DOUBLE_TAP_THRESHOLD && abs_dy <= DOUBLE_TAP_THRESHOLD) {
                        // Short tap detected - check for double-tap
                        int64_t tap_now = k_uptime_get();
                        if ((tap_now - last_tap_time) < DOUBLE_TAP_INTERVAL_MS && last_tap_time > 0) {
                            LOG_INF("DOUBLE TAP detected");
                            last_tap_time = 0;  // Reset to prevent triple-tap
                            raise_swipe_event(SWIPE_DIRECTION_DOUBLE_TAP);
                        } else {
                            last_tap_time = tap_now;
                        }
                    }
                }

                swipe_state.in_progress = false;
                swipe_already_raised = false;

                // Reset coordinate update flags
                x_updated = false;
                y_updated = false;
            }

            // Call registered callback if available (for future gesture implementation)
            if (registered_callback) {
                registered_callback(&last_event);
            }

            // Update previous state for next event
            prev_touch_active = is_active;
            break;
        }

        default:
            LOG_DBG("Unknown input event: type=%d, code=%d, value=%d", evt->type, evt->code, evt->value);
            break;
    }
}

// Input callback registration macro (Zephyr 4.x requires 3 args: dev, callback, user_data)
INPUT_CALLBACK_DEFINE(DEVICE_DT_GET(TOUCH_NODE), touch_input_callback, NULL);

// LVGL input device read callback (LVGL 9 API)
// Transforms physical CST816S (240x280) coordinates according to PROSPECTOR_EFFECTIVE_ROTATION.
static void lvgl_input_read(lv_indev_t *indev, lv_indev_data_t *data) {
    ARG_UNUSED(indev);

    /* Snapshot cross-thread volatile state once per read */
    uint16_t raw_x = current_x;
    uint16_t raw_y = current_y;
    bool pressed = touch_active;

    int32_t logical_x = 0;
    int32_t logical_y = 0;
    touch_transform_point(raw_x, raw_y, &logical_x, &logical_y);

    data->point.x = logical_x;
    data->point.y = logical_y;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;

    // Debug: Log when LVGL reads touch state (reduced frequency)
    static uint32_t last_log_time = 0;
    uint32_t now = k_uptime_get_32();
    if (now - last_log_time > 500 || pressed) {
        LOG_DBG("LVGL read (rot=%d): raw(%d,%d) -> logical(%d,%d) state=%s",
                PROSPECTOR_EFFECTIVE_ROTATION,
                raw_x, raw_y,
                (int)data->point.x, (int)data->point.y,
                pressed ? "PRESSED" : "RELEASED");
        last_log_time = now;
    }
}

int touch_handler_init(void) {
    const struct device *touch_dev = DEVICE_DT_GET(TOUCH_NODE);

    if (!device_is_ready(touch_dev)) {
        LOG_ERR("Touch sensor device not ready");
        return -ENODEV;
    }

    LOG_INF("Touch handler initialized: CST816S on I2C (rotation=%d deg)",
            PROSPECTOR_EFFECTIVE_ROTATION);
    LOG_INF("Touch panel size: 240x280 (Waveshare 1.69\" Round LCD)");

    return 0;
}

int touch_handler_register_lvgl_indev(void) {
    if (lvgl_indev) {
        LOG_WRN("LVGL input device already registered");
        return 0;
    }

    // Register LVGL input device for touch events (LVGL 9 API)
    lvgl_indev = lv_indev_create();
    if (!lvgl_indev) {
        LOG_ERR("Failed to create LVGL input device");
        return -ENOMEM;
    }

    lv_indev_set_type(lvgl_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(lvgl_indev, lvgl_input_read);

    LOG_INF("LVGL input device registered for touch events (rotation=%d deg)",
            PROSPECTOR_EFFECTIVE_ROTATION);

    return 0;
}

int touch_handler_register_callback(touch_event_callback_t callback) {
    if (!callback) {
        LOG_ERR("Callback is NULL");
        return -EINVAL;
    }

    registered_callback = callback;
    LOG_INF("Touch callback registered successfully: callback=%p", (void *)callback);

    return 0;
}

int touch_handler_get_last_event(struct touch_event_data *event) {
    if (!event) {
        return -EINVAL;
    }

    if (last_event.timestamp == 0) {
        return -ENODATA;
    }

    *event = last_event;
    return 0;
}

#else /* !CONFIG_PROSPECTOR_TOUCH_ENABLED */

int touch_handler_init(void) {
    return 0;
}

int touch_handler_register_lvgl_indev(void) {
    return -ENOTSUP;
}

int touch_handler_register_callback(touch_event_callback_t callback) {
    ARG_UNUSED(callback);
    return -ENOTSUP;
}

int touch_handler_get_last_event(struct touch_event_data *event) {
    ARG_UNUSED(event);
    return -ENODATA;
}

#endif /* CONFIG_PROSPECTOR_TOUCH_ENABLED */
