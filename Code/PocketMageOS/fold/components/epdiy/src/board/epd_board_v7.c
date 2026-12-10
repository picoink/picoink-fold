#include <stdint.h>
#include <math.h>
#include "esp_timer.h"
#include "epd_board.h"
#include "epdiy.h"

#include "../output_common/render_method.h"
#include "../output_lcd/lcd_driver.h"
#include "esp_log.h"
#include "epd_board_i2c.h"
#include "pca9555.h"
#include "tps65185.h"

#include <driver/gpio.h>
#include <sdkconfig.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <stdio.h>

// Make this compile von the ESP32 without ifdefing the whole file
#ifndef CONFIG_IDF_TARGET_ESP32S3
#define GPIO_NUM_40 -1
#define GPIO_NUM_41 -1
#define GPIO_NUM_42 -1
#define GPIO_NUM_43 -1
#define GPIO_NUM_44 -1
#define GPIO_NUM_45 -1
#define GPIO_NUM_46 -1
#define GPIO_NUM_47 -1
#define GPIO_NUM_48 -1
#endif

#define CFG_SCL GPIO_NUM_40
#define CFG_SDA GPIO_NUM_39
#define CFG_INTR GPIO_NUM_38

#define CFG_PIN_OE (PCA_PIN_PC10 >> 8)
#define CFG_PIN_MODE (PCA_PIN_PC11 >> 8)
#define __CFG_PIN_STV (PCA_PIN_PC12 >> 8)
#define CFG_PIN_PWRUP (PCA_PIN_PC13 >> 8)
#define CFG_PIN_VCOM_CTRL (PCA_PIN_PC14 >> 8)
#define CFG_PIN_WAKEUP (PCA_PIN_PC15 >> 8)
#define CFG_PIN_PWRGOOD (PCA_PIN_PC16 >> 8)
#define CFG_PIN_INT (PCA_PIN_PC17 >> 8)

#define D15 GPIO_NUM_47
#define D14 GPIO_NUM_21
#define D13 GPIO_NUM_14
#define D12 GPIO_NUM_13
#define D11 GPIO_NUM_12
#define D10 GPIO_NUM_11
#define D9 GPIO_NUM_10
#define D8 GPIO_NUM_9

#define D7 GPIO_NUM_8
#define D6 GPIO_NUM_18
#define D5 GPIO_NUM_17
#define D4 GPIO_NUM_16
#define D3 GPIO_NUM_15
#define D2 GPIO_NUM_7
#define D1 GPIO_NUM_6
#define D0 GPIO_NUM_5

/* Control Lines */
#define CKV GPIO_NUM_48
#define STH GPIO_NUM_41
#define LEH GPIO_NUM_42
#define STV GPIO_NUM_45

/* Edges */
#define CKH GPIO_NUM_4

typedef struct {
    epd_board_i2c_context_t i2c;
    bool pwrup;
    bool vcom_ctrl;
    bool wakeup;
    bool others[8];
} epd_config_register_t;

static const epd_board_i2c_bus_config_t board_i2c_config = {
    .port = I2C_NUM_0,
    .sda_io_num = CFG_SDA,
    .scl_io_num = CFG_SCL,
    .bus_speed_hz = 100000,
};

/** The VCOM voltage to use. */
static int vcom = 1600;

static epd_config_register_t config_reg;

static bool interrupt_done = false;

static void IRAM_ATTR interrupt_handler(void* arg) {
    interrupt_done = true;
}

static lcd_bus_config_t lcd_config = {
    .clock = CKH,
    .ckv = CKV,
    .leh = LEH,
    .start_pulse = STH,
    .stv = STV,
    .data[0] = D0,
    .data[1] = D1,
    .data[2] = D2,
    .data[3] = D3,
    .data[4] = D4,
    .data[5] = D5,
    .data[6] = D6,
    .data[7] = D7,
    .data[8] = D8,
    .data[9] = D9,
    .data[10] = D10,
    .data[11] = D11,
    .data[12] = D12,
    .data[13] = D13,
    .data[14] = D14,
    .data[15] = D15,
};

static void init_v7_lcd(void) {
    const EpdDisplay_t* display = epd_get_display();

    LcdEpdConfig_t config = {
        .pixel_clock = display->bus_speed * 1000 * 1000,
        .ckv_high_time = 60,
        .line_front_porch = 4,
        .le_high_time = 4,
        .bus_width = display->bus_width,
        .bus = lcd_config,
    };
    epd_lcd_init(&config, display->width, display->height);
}

static void epd_board_init(uint32_t epd_row_width, const EpdInitConfig* init_config) {
    gpio_hold_dis(CKH);  // free CKH after wakeup

    ESP_ERROR_CHECK(epd_board_i2c_init(&config_reg.i2c, &board_i2c_config, init_config, true, true)
    );
    config_reg.pwrup = false;
    config_reg.vcom_ctrl = false;
    config_reg.wakeup = false;
    for (int i = 0; i < 8; i++) {
        config_reg.others[i] = false;
    }

    gpio_set_direction(CFG_INTR, GPIO_MODE_INPUT);
    gpio_set_intr_type(CFG_INTR, GPIO_INTR_NEGEDGE);

    ESP_ERROR_CHECK(gpio_install_isr_service(ESP_INTR_FLAG_EDGE));

    ESP_ERROR_CHECK(gpio_isr_handler_add(CFG_INTR, interrupt_handler, (void*)CFG_INTR));

    // Preload the inactive levels before enabling the expander outputs.
    ESP_ERROR_CHECK(pca9555_set_value(config_reg.i2c.pca, 0, 1));
    // set all epdiy lines to output except TPS interrupt + PWR good
    ESP_ERROR_CHECK(pca9555_set_config(config_reg.i2c.pca, CFG_PIN_PWRGOOD | CFG_PIN_INT, 1));

    init_v7_lcd();
}

static void epd_board_deinit() {
    epd_lcd_deinit();

    ESP_ERROR_CHECK(pca9555_set_config(
        config_reg.i2c.pca, CFG_PIN_PWRGOOD | CFG_PIN_INT | CFG_PIN_VCOM_CTRL | CFG_PIN_PWRUP, 1
    ));

    int tries = 0;
    while (!((pca9555_read_input(config_reg.i2c.pca, 1) & 0xC0) == 0x80)) {
        if (tries >= 50) {
            ESP_LOGE("epdiy", "failed to shut down TPS65185!");
            break;
        }
        tries++;
        vTaskDelay(1);
    }

    // Not sure why we need this delay, but the TPS65185 seems to generate an interrupt after some
    // time that needs to be cleared.
    vTaskDelay(50);
    pca9555_read_input(config_reg.i2c.pca, 0);
    pca9555_read_input(config_reg.i2c.pca, 1);
    epd_board_i2c_deinit(&config_reg.i2c);

    gpio_uninstall_isr_service();
}

static void epd_board_set_ctrl(epd_ctrl_state_t* state, const epd_ctrl_state_t* const mask) {
    uint8_t value = 0x00;
    if (mask->ep_output_enable || mask->ep_mode || mask->ep_stv) {
        if (state->ep_output_enable)
            value |= CFG_PIN_OE;
        if (state->ep_mode)
            value |= CFG_PIN_MODE;
        // if (state->ep_stv) value |= CFG_PIN_STV;
        if (config_reg.pwrup)
            value |= CFG_PIN_PWRUP;
        if (config_reg.vcom_ctrl)
            value |= CFG_PIN_VCOM_CTRL;
        if (config_reg.wakeup)
            value |= CFG_PIN_WAKEUP;

        ESP_ERROR_CHECK(pca9555_set_value(config_reg.i2c.pca, value, 1));
    }
}

static void epd_board_poweroff(epd_ctrl_state_t* state);

esp_err_t epd_v7_read_power_status(EpdV7PowerStatus* status) {
    if (status == NULL)
        return ESP_ERR_INVALID_ARG;
    if (epd_current_board() != &epd_board_v7 || !config_reg.wakeup)
        return ESP_ERR_INVALID_STATE;
    // Fault bits clear on read. Sample them once, before poweroff resets the PMIC.
    const uint8_t regs[] = { TPS_REG_ENABLE, TPS_REG_PG, TPS_REG_INT1, TPS_REG_INT2 };
    int* values[]
        = { &status->enable, &status->power_good, &status->interrupt1, &status->interrupt2 };
    esp_err_t result = ESP_OK;
    for (size_t i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
        uint8_t value;
        esp_err_t err = i2c_master_transmit_receive(config_reg.i2c.tps, &regs[i], 1, &value, 1, 20);
        *values[i] = err == ESP_OK ? value : -1;
        if (result == ESP_OK)
            result = err;
    }
    return result;
}

static esp_err_t poweron_timeout(epd_ctrl_state_t* state, EpdV7PowerStatus* status) {
    EpdV7PowerStatus snapshot = { -1, -1, -1, -1 };
    epd_v7_read_power_status(&snapshot);
    epd_board_poweroff(state);
    if (status != NULL) {
        *status = snapshot;
    }
    ESP_LOGE(
        "epdiy",
        "Power timeout: PG=%#x INT1=%#x INT2=%#x",
        (unsigned)snapshot.power_good,
        (unsigned)snapshot.interrupt1,
        (unsigned)snapshot.interrupt2
    );
    return ESP_ERR_TIMEOUT;
}

static esp_err_t poweron_checked(epd_ctrl_state_t* state, EpdV7PowerStatus* status) {
    epd_ctrl_state_t mask = {
        .ep_output_enable = true,
        .ep_mode = true,
        .ep_stv = true,
    };
    state->ep_stv = true;
    state->ep_mode = false;
    state->ep_output_enable = true;
    config_reg.wakeup = true;
    epd_board_set_ctrl(state, &mask);

    // Check if DISPLAY_UPSEQ_MC2 is set
    const EpdDisplay_t* display = epd_get_display();
    if (display->display_type & DISPLAY_UPSEQ_MC2) {
        vTaskDelay(3);
        tps_set_upseq_carta1300();
        printf("Setting UPSEQ for DISPLAY_UPSEQ_MC2\n");
    }
    config_reg.pwrup = true;
    epd_board_set_ctrl(state, &mask);
    config_reg.vcom_ctrl = true;
    epd_board_set_ctrl(state, &mask);

    // give the IC time to powerup and set lines
    vTaskDelay(1);

    TickType_t start = xTaskGetTickCount();
    while (!(pca9555_read_input(config_reg.i2c.pca, 1) & CFG_PIN_PWRGOOD)) {
        if (xTaskGetTickCount() - start >= pdMS_TO_TICKS(1000)) {
            return poweron_timeout(state, status);
        }
        vTaskDelay(1);
    }

    ESP_ERROR_CHECK(tps_write_register(config_reg.i2c.tps, TPS_REG_ENABLE, 0x3F));

    tps_set_vcom(config_reg.i2c.tps, vcom);

    state->ep_sth = true;
    mask = (const epd_ctrl_state_t){
        .ep_sth = true,
    };
    epd_board_set_ctrl(state, &mask);

    int tries = 0;
    while (!((tps_read_register(config_reg.i2c.tps, TPS_REG_PG) & 0xFA) == 0xFA)) {
        if (tries >= 500) {
            return poweron_timeout(state, status);
        }
        tries++;
        vTaskDelay(1);
    }
    if (status != NULL) {
        esp_err_t err = epd_v7_read_power_status(status);
        if (err != ESP_OK) {
            epd_board_poweroff(state);
            return err;
        }
    }
    return ESP_OK;
}

static void epd_board_poweron(epd_ctrl_state_t* state) {
    poweron_checked(state, NULL);
}

esp_err_t epd_poweron_v7_checked(void) {
    return epd_poweron_v7_with_status(NULL);
}

esp_err_t epd_poweron_v7_with_status(EpdV7PowerStatus* status) {
    if (epd_current_board() != &epd_board_v7) {
        return ESP_ERR_INVALID_STATE;
    }
    return poweron_checked(epd_ctrl_state(), status);
}

static void epd_board_measure_vcom(epd_ctrl_state_t* state) {
    epd_ctrl_state_t mask = {
        .ep_output_enable = true,
        .ep_mode = true,
        .ep_stv = true,
    };
    state->ep_stv = true;
    state->ep_mode = false;
    state->ep_output_enable = true;
    config_reg.wakeup = true;
    epd_board_set_ctrl(state, &mask);
    config_reg.pwrup = true;
    epd_board_set_ctrl(state, &mask);

    // give the IC time to powerup and set lines
    vTaskDelay(1);
    state->ep_sth = true;
    mask = (const epd_ctrl_state_t){
        .ep_sth = true,
    };
    epd_board_set_ctrl(state, &mask);

    while (!(pca9555_read_input(config_reg.i2c.pca, 1) & CFG_PIN_PWRGOOD)) {
    }
    ESP_LOGI("epdiy", "Power rails enabled");

    state->ep_sth = true;
    mask = (const epd_ctrl_state_t){
        .ep_sth = true,
    };
    epd_board_set_ctrl(state, &mask);

    int tries = 0;
    while (!((tps_read_register(config_reg.i2c.tps, TPS_REG_PG) & 0xFA) == 0xFA)) {
        if (tries >= 500) {
            ESP_LOGE(
                "epdiy",
                "Power enable failed! PG status: %X",
                tps_read_register(config_reg.i2c.tps, TPS_REG_PG)
            );
            return;
        }
        tries++;
        vTaskDelay(1);
    }
}

static void epd_board_poweroff(epd_ctrl_state_t* state) {
    epd_ctrl_state_t mask = {
        .ep_stv = true,
        .ep_output_enable = true,
        .ep_mode = true,
    };
    config_reg.vcom_ctrl = false;
    config_reg.pwrup = false;
    state->ep_stv = false;
    state->ep_output_enable = false;
    state->ep_mode = false;
    epd_board_set_ctrl(state, &mask);
    vTaskDelay(1);
    config_reg.wakeup = false;
    epd_board_set_ctrl(state, &mask);
}

esp_err_t epd_v7_read_temperature(int* degrees) {
    if (!degrees) return ESP_ERR_INVALID_ARG;
    if (epd_current_board() != &epd_board_v7 || !config_reg.wakeup)
        return ESP_ERR_INVALID_STATE;
    const uint8_t start[] = { TPS_REG_TMST1, 0x80 };
    esp_err_t err = i2c_master_transmit(config_reg.i2c.tps, start, sizeof(start), 20);
    const int64_t deadline = esp_timer_get_time() + 100000;
    uint8_t reg = TPS_REG_TMST1, value = 0;
    while (err == ESP_OK && esp_timer_get_time() < deadline) {
        err = i2c_master_transmit_receive(config_reg.i2c.tps, &reg, 1, &value, 1, 20);
        if (err != ESP_OK) break;
        if (value & 0x20) {
            reg = TPS_REG_TMST_VALUE;
            err = i2c_master_transmit_receive(config_reg.i2c.tps, &reg, 1, &value, 1, 20);
            if (err == ESP_OK) *degrees = (int8_t)value;
            return err;
        }
        vTaskDelay(1);
    }
    return err == ESP_OK ? ESP_ERR_TIMEOUT : err;
}

static float epd_board_ambient_temperature(void) {
    int degrees;
    return epd_v7_read_temperature(&degrees) == ESP_OK ? (float)degrees : NAN;
}

static void set_vcom(int value) {
    vcom = value;
}

const EpdBoardDefinition epd_board_v7 = {
    .init = epd_board_init,
    .deinit = epd_board_deinit,
    .set_ctrl = epd_board_set_ctrl,
    .poweron = epd_board_poweron,
    .poweroff = epd_board_poweroff,

    .measure_vcom = epd_board_measure_vcom,
    .get_temperature = epd_board_ambient_temperature,
    .set_vcom = set_vcom,

    // unimplemented for now, but shares v6 implementation
    .gpio_set_direction = NULL,
    .gpio_read = NULL,
    .gpio_write = NULL,
};

#ifdef CONFIG_IDF_TARGET_ESP32S3
// The ED060KD1 demo board gates its display supply directly with GPIO46.
#define EPD_GPIO46_ENABLE GPIO_NUM_46

static void gpio46_init(uint32_t row_width, const EpdInitConfig* config) {
    ESP_ERROR_CHECK(gpio_set_level(EPD_GPIO46_ENABLE, 0));
    const gpio_config_t enable = {
        .pin_bit_mask = 1ULL << EPD_GPIO46_ENABLE,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&enable));
    gpio_hold_dis(CKH);
    init_v7_lcd();
}

static void gpio46_set_ctrl(epd_ctrl_state_t* state, const epd_ctrl_state_t* mask) {
    // The LCD peripheral drives the scan signals. There are no expander outputs to update.
}

static void gpio46_poweron(epd_ctrl_state_t* state) {
    ESP_ERROR_CHECK(gpio_set_level(EPD_GPIO46_ENABLE, 1));
}

static void gpio46_poweroff(epd_ctrl_state_t* state) {
    ESP_ERROR_CHECK(gpio_set_level(EPD_GPIO46_ENABLE, 0));
}

static void gpio46_deinit(void) {
    ESP_ERROR_CHECK(gpio_set_level(EPD_GPIO46_ENABLE, 0));
    epd_lcd_deinit();
}

const EpdBoardDefinition epd_board_v7_gpio46 = {
    .init = gpio46_init,
    .deinit = gpio46_deinit,
    .set_ctrl = gpio46_set_ctrl,
    .poweron = gpio46_poweron,
    .poweroff = gpio46_poweroff,
    .get_temperature = epd_board_ambient_temperature,
};
#endif
