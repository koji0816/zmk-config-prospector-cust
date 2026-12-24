/*
 * Simple backlight initialization - turns on backlight at boot
 * Uses PWM LED driver for brightness control
 *
 * This runs at SYS_INIT priority 50, BEFORE display initialization,
 * ensuring the backlight is on even if display init fails.
 *
 * Also implements ST7789V display orientation setup for
 * PROSPECTOR_EFFECTIVE_ROTATION (0, 90, 180, 270 degrees).
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/led.h>
#include <zephyr/drivers/display.h>
#include <zephyr/logging/log.h>

#include "brightness_control.h"
#include "display_settings.h"

#if (PROSPECTOR_EFFECTIVE_ROTATION != 90) && DT_HAS_CHOSEN(zephyr_display) && IS_ENABLED(CONFIG_MIPI_DBI)
#include <zephyr/drivers/mipi_dbi.h>
#include <zephyr/sys/byteorder.h>
#if ((PROSPECTOR_EFFECTIVE_ROTATION == 0) || (PROSPECTOR_EFFECTIVE_ROTATION == 180)) && IS_ENABLED(CONFIG_LVGL)
#include <lvgl.h>
#endif
#endif

LOG_MODULE_REGISTER(backlight_init, LOG_LEVEL_INF);

/* Backlight PWM LED node */
#if DT_HAS_COMPAT_STATUS_OKAY(pwm_leds)
#define BACKLIGHT_NODE DT_COMPAT_GET_ANY_STATUS_OKAY(pwm_leds)
static const struct device *backlight_dev = DEVICE_DT_GET(BACKLIGHT_NODE);
#define HAS_PWM_BACKLIGHT 1
#else
#define HAS_PWM_BACKLIGHT 0
#endif

/* Default brightness (0-100) */
#ifdef CONFIG_PROSPECTOR_FIXED_BRIGHTNESS
#define DEFAULT_BRIGHTNESS CONFIG_PROSPECTOR_FIXED_BRIGHTNESS
#else
#define DEFAULT_BRIGHTNESS 65
#endif

/* The old 3s k_timer "heartbeat" was removed: it called
 * display_get_capabilities() from ISR context every 15s and logged 1200
 * records/hour. Liveness is now covered by fault_recovery.c. */

#if HAS_PWM_BACKLIGHT

static int backlight_init(void) {
    int ret;

    LOG_INF("=== BACKLIGHT INIT (PWM, priority 50) ===");

    if (!device_is_ready(backlight_dev)) {
        LOG_ERR("PWM backlight device not ready");
        return -ENODEV;
    }

    /* Set initial brightness using configured backlight PWM polarity */
    uint8_t pwm_value = prospector_brightness_to_pwm(DEFAULT_BRIGHTNESS);
    ret = led_set_brightness(backlight_dev, 0, pwm_value);
    if (ret < 0) {
        LOG_ERR("Failed to set backlight brightness: %d", ret);
        return ret;
    }

    LOG_INF("Backlight turned ON at %d%% brightness (PWM=%d%%)", DEFAULT_BRIGHTNESS, pwm_value);

    return 0;
}

SYS_INIT(backlight_init, APPLICATION, 50);

#else
#warning "PWM backlight LED node not found"
#endif

/* ========== ST7789V Display Orientation ========== */

#if (PROSPECTOR_EFFECTIVE_ROTATION != 90) && DT_HAS_CHOSEN(zephyr_display) && IS_ENABLED(CONFIG_MIPI_DBI)

#define PROSPECTOR_DISPLAY_NODE DT_CHOSEN(zephyr_display)

#define ST7789V_CMD_CASET  0x2A
#define ST7789V_CMD_RASET  0x2B
#define ST7789V_CMD_RAMWR  0x2C
#define ST7789V_CMD_MADCTL 0x36

static const struct device *const st7789v_mipi_dbi =
    DEVICE_DT_GET(DT_PARENT(PROSPECTOR_DISPLAY_NODE));

static const struct mipi_dbi_config st7789v_dbi_cfg =
    MIPI_DBI_CONFIG_DT(PROSPECTOR_DISPLAY_NODE, SPI_WORD_SET(8) | SPI_OP_MODE_MASTER, 0);

#if ((PROSPECTOR_EFFECTIVE_ROTATION == 0) || (PROSPECTOR_EFFECTIVE_ROTATION == 180)) && IS_ENABLED(CONFIG_LVGL)

#define PROSPECTOR_PORTRAIT_WIDTH    240U
#define PROSPECTOR_PORTRAIT_HEIGHT   280U
#define PROSPECTOR_PORTRAIT_X_OFFSET 0U
#define PROSPECTOR_PORTRAIT_Y_OFFSET 20U

static void portrait_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    uint16_t x1 = (uint16_t)area->x1 + PROSPECTOR_PORTRAIT_X_OFFSET;
    uint16_t x2 = (uint16_t)area->x2 + PROSPECTOR_PORTRAIT_X_OFFSET;
    uint16_t y1 = (uint16_t)area->y1 + PROSPECTOR_PORTRAIT_Y_OFFSET;
    uint16_t y2 = (uint16_t)area->y2 + PROSPECTOR_PORTRAIT_Y_OFFSET;
    uint16_t w = (uint16_t)(area->x2 - area->x1 + 1);
    uint16_t h = (uint16_t)(area->y2 - area->y1 + 1);

    uint16_t caset[2] = { sys_cpu_to_be16(x1), sys_cpu_to_be16(x2) };
    uint16_t raset[2] = { sys_cpu_to_be16(y1), sys_cpu_to_be16(y2) };

    struct display_buffer_descriptor desc = {
        .buf_size = (uint32_t)w * 2U * (uint32_t)h,
        .width = w,
        .height = h,
        .pitch = w,
        .frame_incomplete = !lv_display_flush_is_last(disp),
    };

    int ret = mipi_dbi_command_write(st7789v_mipi_dbi, &st7789v_dbi_cfg,
                                     ST7789V_CMD_CASET, (const uint8_t *)caset, sizeof(caset));
    if (ret == 0) {
        ret = mipi_dbi_command_write(st7789v_mipi_dbi, &st7789v_dbi_cfg,
                                     ST7789V_CMD_RASET, (const uint8_t *)raset, sizeof(raset));
    }
    if (ret == 0) {
        ret = mipi_dbi_command_write(st7789v_mipi_dbi, &st7789v_dbi_cfg,
                                     ST7789V_CMD_RAMWR, NULL, 0);
    }
    if (ret == 0) {
        ret = mipi_dbi_write_display(st7789v_mipi_dbi, &st7789v_dbi_cfg,
                                     px_map, &desc, PIXEL_FORMAT_RGB_565);
    }
    if (ret < 0) {
        LOG_ERR("Portrait flush failed: %d", ret);
    }

    lv_display_flush_ready(disp);
}

#endif /* portrait 0 / 180 */

void prospector_display_apply_rotation(void) {
    if (!device_is_ready(st7789v_mipi_dbi)) {
        LOG_ERR("MIPI DBI device not ready; cannot apply display rotation %d",
                PROSPECTOR_EFFECTIVE_ROTATION);
        return;
    }

#if PROSPECTOR_EFFECTIVE_ROTATION == 270
    const uint8_t madctl = 0xA0; /* MY | MV (270 deg landscape, 280x240, x-offset=20) */
#elif PROSPECTOR_EFFECTIVE_ROTATION == 0
    const uint8_t madctl = 0x00; /* 0 deg portrait, 240x280, y-offset=20 */
#elif PROSPECTOR_EFFECTIVE_ROTATION == 180
    const uint8_t madctl = 0xC0; /* MY | MX (180 deg portrait, 240x280, y-offset=20) */
#else
#error "Unsupported PROSPECTOR_EFFECTIVE_ROTATION (expected 0, 90, 180, or 270)"
#endif

    int ret = mipi_dbi_command_write(st7789v_mipi_dbi, &st7789v_dbi_cfg,
                                     ST7789V_CMD_MADCTL, &madctl, 1);
    if (ret < 0) {
        LOG_ERR("Failed to set ST7789V MADCTL=0x%02X: %d", madctl, ret);
        return;
    }

#if ((PROSPECTOR_EFFECTIVE_ROTATION == 0) || (PROSPECTOR_EFFECTIVE_ROTATION == 180)) && IS_ENABLED(CONFIG_LVGL)
    lv_display_t *disp = lv_display_get_default();
    if (disp != NULL) {
        lv_display_set_flush_cb(disp, portrait_flush_cb);
        lv_display_set_resolution(disp, PROSPECTOR_PORTRAIT_WIDTH, PROSPECTOR_PORTRAIT_HEIGHT);
        LOG_INF("Display rotation applied: %d deg (MADCTL=0x%02X, 240x280 portrait)",
                PROSPECTOR_EFFECTIVE_ROTATION, madctl);
    } else {
        LOG_WRN("LVGL default display not ready for portrait rotation %d deg",
                PROSPECTOR_EFFECTIVE_ROTATION);
    }
#else
    LOG_INF("Display rotation applied: %d deg (MADCTL=0x%02X, 280x240 landscape)",
            PROSPECTOR_EFFECTIVE_ROTATION, madctl);
#endif
}

#else /* PROSPECTOR_EFFECTIVE_ROTATION == 90 or no MIPI DBI display */

void prospector_display_apply_rotation(void) {
    LOG_INF("Display rotation: %d deg (devicetree default)", PROSPECTOR_EFFECTIVE_ROTATION);
}

#endif
