#include "rwip_config.h"
#include "gattc_task.h"
#include "gapc_task.h"
#include "user_periph_setup.h"
#include "wkupct_quadec.h"
#include "app_easy_msg_utils.h"
#include "app_easy_timer.h"
#include "gpio.h"
#include "app_security.h"
#include "user_proxr.h"
#include "arch.h"
#include "arch_api.h"
#include "lld_evt.h"
#include "app_task.h"
#include "app_proxr.h"

#include "timer0.h"
#include "timer0_2.h"
#if (BLE_SUOTA_RECEIVER)
#include "app_suotar.h"
#endif

#if defined (CFG_SPI_FLASH_ENABLE)
#include "spi_flash.h"
#endif

#include "arch_console.h"

#if defined(__IS_SDK6_COMPILER_GCC__) && !defined(__clang__)
#pragma message("Please note that SDK6 GCC support will be deprecated in the next SDK6 release")
#endif


typedef struct led_gpios
{
        GPIO_PORT port;
        GPIO_PIN pin;
}led_gpios;

static led_gpios theLedGpiosLow[] = {
        {GPIO_PORT_2, GPIO_PIN_1},
        {GPIO_PORT_1, GPIO_PIN_3},
        {GPIO_PORT_2, GPIO_PIN_0},
        {GPIO_PORT_1, GPIO_PIN_2},
        {GPIO_PORT_1, GPIO_PIN_0},
        {GPIO_PORT_1, GPIO_PIN_1},
        {GPIO_PORT_0, GPIO_PIN_2},
};

static led_gpios theLedGpiosHigh[] = {
        {GPIO_PORT_2, GPIO_PIN_8},
        {GPIO_PORT_2, GPIO_PIN_7},
        {GPIO_PORT_2, GPIO_PIN_6},
        {GPIO_PORT_2, GPIO_PIN_5},
        {GPIO_PORT_2, GPIO_PIN_2},
        {GPIO_PORT_2, GPIO_PIN_9},
};


const uint8_t numbers[] = {0x77,0x24,0x5D,0x6D,0x2E,0x6B,0x7B,0x25,0x7F,0x6F,0x3F,0x3A,0x53,0x7C,0x5B,0x1B};

uint8_t LED_Buffer[6] = {0x00,0x00,0x00,0x00,0x00,0x00};

uint32_t counter_time = 0;
uint8_t counter_ms = 0;
uint8_t current_line = 0;
uint32_t realUnix = 0;
uint32_t lastTime = 0;

uint8_t LED_Display_state = 0;
uint32_t turnOnTime = 0;

// Neue Variable für die Menüsteuerung
uint8_t current_menu = 0;
#define MAX_MENUS 3 // Anzahl der verfügbaren Menü-Seiten

void calcTime()
{
           uint32_t currentTime = lld_evt_time_get();
           if(currentTime == 0)
                   return;
           currentTime/=1000;
           if (currentTime < lastTime) {
               realUnix += (UINT32_MAX / 1000) + 1;
           }
           realUnix += (currentTime - lastTime);
           lastTime = currentTime;
}

void LED_GPIO_mode(uint8_t mode)
{
        arch_printf("LED_GPIO_mode: %i\r\n", mode);
        if(mode == 1)
        {
                if(LED_Display_state != 1)
                {
                        LED_Display_state = 1;
                        calcTime();
                        turnOnTime = realUnix;
                        for (int i = 0; i < (sizeof(theLedGpiosLow)/sizeof(led_gpios)); ++i )
                                GPIO_ConfigurePin(theLedGpiosLow[i].port, theLedGpiosLow[i].pin, OUTPUT, PID_GPIO, 0);
                        for (int i = 0; i < (sizeof(theLedGpiosHigh)/sizeof(led_gpios)); ++i )
                                GPIO_ConfigurePin(theLedGpiosHigh[i].port, theLedGpiosHigh[i].pin, OUTPUT, PID_GPIO, 1);
                        // Here we enable the Timer
                        arch_force_active_mode();
                        timer0_enable_irq();
                        timer0_start();
                }
        }else{
                if(LED_Display_state != 0)
                {
                        LED_Display_state = 0;
                        for (int i = 0; i < (sizeof(theLedGpiosLow)/sizeof(led_gpios)); ++i )
                                GPIO_ConfigurePin(theLedGpiosLow[i].port, theLedGpiosLow[i].pin, INPUT_PULLDOWN, PID_GPIO, 0);
                        for (int i = 0; i < (sizeof(theLedGpiosHigh)/sizeof(led_gpios)); ++i )
                                GPIO_ConfigurePin(theLedGpiosHigh[i].port, theLedGpiosHigh[i].pin, INPUT_PULLDOWN, PID_GPIO, 1);
                        // Here we disable the Timer
                        timer0_disable_irq();
                        timer0_stop();
                        arch_restore_sleep_mode();
                }
        }
}

void LED_Buff_setInt(uint32_t inputNum, unsigned char *LED_Buf, int lenInt) {
    uint8_t v19[5] = {0};
    int i;
    uint32_t v4 = 1;
    if (lenInt > 5) lenInt = 5;
    for (i = lenInt - 1; i >= 0; i--) {
        v19[i] = (inputNum / v4) % 10;
        v4 *= 10;
    }
    for (i = 0; i < lenInt; i++) {
        LED_Buf[i] = numbers[v19[i]];
    }
}

/* ---- Phase 0a: I2C bus scout (disposable diagnostic; spec 2026-07-16) ---- */
#define SCOUT_TIMER_DELAY   300  /* app_easy_timer 10 ms units -> 3 s after boot */
#define SCOUT_ADDR_FIRST    0x08
#define SCOUT_ADDR_LAST     0x77
#define SCOUT_MAX_FOUND     8

static uint8_t scout_found[SCOUT_MAX_FOUND];
static uint8_t scout_found_count = 0;
static uint8_t scout_p30_level = 0;
/* 0 timer-never-fired, 1 entered, 2 bus ok, 3 sweeping, 4 done, 9 bus stuck low */
static uint8_t scout_state = 0;
static uint8_t scout_scl_level = 0;
static uint8_t scout_sda_level = 0;
static uint8_t scout_reg00[SCOUT_MAX_FOUND];
static uint8_t scout_reg00_ok[SCOUT_MAX_FOUND];
static uint8_t scout_reg0f[SCOUT_MAX_FOUND];
static uint8_t scout_reg0f_ok[SCOUT_MAX_FOUND];
static uint8_t scout_temp_mode = 0;   /* accel found, temp path configured */
static uint8_t scout_temp_ok = 0;     /* last read pair succeeded */
static uint8_t scout_temp_l = 0;
static uint8_t scout_temp_h = 0;

static void scout_bus_recovery(void)
{
        /* Nine SCL clocks with SDA released, then a STOP: frees a slave wedged
           mid-transaction (I2C spec 3.1.16; the libros i2c_bus_recovery pattern).
           Clock stretching is the one failure the controller cannot bound. */
        GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, INPUT_PULLUP, PID_GPIO, true);
        GPIO_ConfigurePin(I2C_SCL_PORT, I2C_SCL_PIN, OUTPUT, PID_GPIO, true);
        for (int i = 0; i < 9; i++)
        {
                GPIO_SetInactive(I2C_SCL_PORT, I2C_SCL_PIN);
                arch_asm_delay_us(10);
                GPIO_SetActive(I2C_SCL_PORT, I2C_SCL_PIN);
                arch_asm_delay_us(10);
        }
        GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, OUTPUT, PID_GPIO, false);
        arch_asm_delay_us(10);
        GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, OUTPUT, PID_GPIO, true);
        arch_asm_delay_us(10);
}

static uint8_t scout_write_reg(uint8_t reg, uint8_t val)
{
        uint8_t buf[2] = { reg, val };
        i2c_abort_t abrt = I2C_ABORT_NONE;
        i2c_master_transmit_buffer_sync(buf, 2, &abrt, I2C_F_NONE);
        return abrt == I2C_ABORT_NONE;
}

static uint8_t scout_read_reg(uint8_t reg, uint8_t *val)
{
        /* write register pointer, then read one byte; both legs are
           bounded by the hardware abort mechanism, same as the sweep */
        i2c_abort_t abrt = I2C_ABORT_NONE;
        i2c_master_transmit_buffer_sync(&reg, 1, &abrt, I2C_F_NONE);
        if (abrt != I2C_ABORT_NONE)
                return 0;
        i2c_master_receive_buffer_sync(val, 1, &abrt, I2C_F_NONE);
        return abrt == I2C_ABORT_NONE;
}

static void scout_set_target(uint8_t addr)
{
        /* TAR may only change while the controller is disabled (i2c.h) */
        i2c_set_controller_status(I2C_CONTROLLER_DISABLE);
        while (i2c_get_controller_status() != I2C_CONTROLLER_DISABLE);
        i2c_set_target_address(addr);
        i2c_set_controller_status(I2C_CONTROLLER_ENABLE);
}

static void scout_temp_cb(void)
{
        /* LIS2DH12 temp protocol: OUT_TEMP_L 0x0C then OUT_TEMP_H 0x0D,
           single-byte reads (no auto-increment subtleties). ~1 Hz. */
        uint8_t l, h;
        scout_set_target(0x18);
        scout_temp_ok = scout_read_reg(0x0C, &l) && scout_read_reg(0x0D, &h);
        if (scout_temp_ok)
        {
                scout_temp_l = l;
                scout_temp_h = h;
        }
        app_easy_timer(100, scout_temp_cb);
}

static void scout_scan_cb(void)
{
        scout_state = 1;

        /* P3_0 is the one unlabeled pin (suspected sensor enable/interrupt).
           v1 observes it and never drives it. */
        GPIO_ConfigurePin(GPIO_PORT_3, GPIO_PIN_0, INPUT, PID_GPIO, false);
        scout_p30_level = GPIO_GetPinStatus(GPIO_PORT_3, GPIO_PIN_0) ? 1 : 0;

        scout_bus_recovery();

        /* Precheck: with pull-ups, both lines must idle high. An unpowered
           slave clamps them low through its ESD diodes -- in that case skip
           the sweep entirely (the sync receive would spin forever). */
        GPIO_ConfigurePin(I2C_SCL_PORT, I2C_SCL_PIN, INPUT_PULLUP, PID_GPIO, false);
        GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, INPUT_PULLUP, PID_GPIO, false);
        arch_asm_delay_us(50);
        scout_scl_level = GPIO_GetPinStatus(I2C_SCL_PORT, I2C_SCL_PIN) ? 1 : 0;
        scout_sda_level = GPIO_GetPinStatus(I2C_SDA_PORT, I2C_SDA_PIN) ? 1 : 0;
        if (!scout_scl_level || !scout_sda_level)
        {
                scout_state = 9;
                return;
        }
        scout_state = 2;

        GPIO_ConfigurePin(I2C_SCL_PORT, I2C_SCL_PIN, INPUT_PULLUP, PID_I2C_SCL, false);
        GPIO_ConfigurePin(I2C_SDA_PORT, I2C_SDA_PIN, INPUT_PULLUP, PID_I2C_SDA, false);

        /* Standard mode (100 kHz): gentler on unknown pull-ups than fast mode.
           Counts: 16 MHz APB, DW offsets -8/-1 on a 5 us half-period. */
        static const i2c_cfg_t scout_i2c_cfg = {
                .clock_cfg = { .ss_hcnt = 0x48, .ss_lcnt = 0x4F,
                               .fs_hcnt = 0x08, .fs_lcnt = 0x17 },
                .restart_en = I2C_RESTART_ENABLE,
                .speed = I2C_SPEED_STANDARD,
                .mode = I2C_MODE_MASTER,
                .addr_mode = I2C_ADDRESSING_7B,
                .address = SCOUT_ADDR_FIRST,
                .tx_fifo_level = 1,
                .rx_fifo_level = 1,
        };
        i2c_init(&scout_i2c_cfg);
        scout_state = 3;

        for (uint16_t addr = SCOUT_ADDR_FIRST; addr <= SCOUT_ADDR_LAST; addr++)
        {
                /* TAR may only change while the controller is disabled (i2c.h) */
                i2c_set_controller_status(I2C_CONTROLLER_DISABLE);
                while (i2c_get_controller_status() != I2C_CONTROLLER_DISABLE);
                i2c_set_target_address(addr);
                i2c_set_controller_status(I2C_CONTROLLER_ENABLE);

                uint8_t byte;
                i2c_abort_t abrt = I2C_ABORT_NONE;
                i2c_master_receive_buffer_sync(&byte, 1, &abrt, I2C_F_NONE);
                if (abrt == I2C_ABORT_NONE && scout_found_count < SCOUT_MAX_FOUND)
                        scout_found[scout_found_count++] = (uint8_t)addr;
        }

        /* v2: identifying registers -- 0x00 (Bosch-style chip id) and
           0x0F (ST-style WHO_AM_I) -- from each found device. */
        for (uint8_t d = 0; d < scout_found_count; d++)
        {
                i2c_set_controller_status(I2C_CONTROLLER_DISABLE);
                while (i2c_get_controller_status() != I2C_CONTROLLER_DISABLE);
                i2c_set_target_address(scout_found[d]);
                i2c_set_controller_status(I2C_CONTROLLER_ENABLE);

                scout_reg00_ok[d] = scout_read_reg(0x00, &scout_reg00[d]);
                scout_reg0f_ok[d] = scout_read_reg(0x0F, &scout_reg0f[d]);
        }

        /* v3: if the accel is present, light up the (undocumented) LIS2DH12
           temperature path and start the 1 Hz probe -- scout spec 5a. */
        for (uint8_t d = 0; d < scout_found_count; d++)
        {
                if (scout_found[d] != 0x18)
                        continue;
                scout_set_target(0x18);
                if (scout_write_reg(0x20, 0x27) &&   /* CTRL_REG1: ODR 10 Hz, XYZ on */
                    scout_write_reg(0x23, 0x80) &&   /* CTRL_REG4: BDU */
                    scout_write_reg(0x1F, 0xC0))     /* TEMP_CFG: TEMP_EN pattern */
                        scout_temp_mode = 1;
        }

        /* re-sample P3_0 after all the bus activity */
        scout_p30_level = GPIO_GetPinStatus(GPIO_PORT_3, GPIO_PIN_0) ? 1 : 0;

        arch_printf("I2C scout: %d found, P3_0=%d\r\n", scout_found_count, scout_p30_level);
        scout_state = 4;

        if (scout_temp_mode)
                app_easy_timer(100, scout_temp_cb);
}
/* ---- end Phase 0a scout ---- */

void refreshMenu()
{
        calcTime();

        // Switch-Case für verschiedene Menüs
        switch(current_menu)
        {
            case 0: // Menü 1: Systemzeit (Original)
                LED_Buff_setInt(lld_evt_time_get()/100, LED_Buffer, 5);
                break;

            case 1: // Menü 2: Eigener counter_time
                LED_Buff_setInt(counter_time, LED_Buffer, 5);
                break;
                //LED_Buff_setInt(realUnix, LED_Buffer, 5);

            case 2:// __ATC
                    // A:0x01, F:0x02, B:0x04, G:0x08, E:0x10, C:0x20, D:0x40
                    static const uint8_t anim8[] = {
                        0x01, // Segment A
                        0x04, // Segment B
                        0x08, // Segment G
                        0x10, // Segment E
                        0x40, // Segment D
                        0x20, // Segment C
                        0x08, // Segment G
                        0x02  // Segment F
                    };
                    uint8_t anim_index = counter_time % 8;

                    LED_Buffer[0] = anim8[anim_index];
                    LED_Buffer[1] = 0x00;
                    LED_Buffer[2] = 0x3F;
                    LED_Buffer[3] = 0x5A;
                    LED_Buffer[4] = 0x58;
                break;
            case 99:// __OTA
                    LED_Buffer[0] = 0x00;
                    LED_Buffer[1] = 0x00;
                    LED_Buffer[2] = 0x77;
                    LED_Buffer[3] = 0x5A;
                    LED_Buffer[4] = 0x3F;
                break;
            case 100:// _DONE
                    LED_Buffer[0] = 0x00;
                    LED_Buffer[1] = 0x7C;
                    LED_Buffer[2] = 0x78;
                    LED_Buffer[3] = 0x38;
                    LED_Buffer[4] = 0x5B;
                break;
            case 101:// BLE 0
                    LED_Buffer[0] = 0x7A;
                    LED_Buffer[1] = 0x52;
                    LED_Buffer[2] = 0x5B;
                    LED_Buffer[3] = 0x00;
                    LED_Buffer[4] = 0x77;
                break;
            case 102:// BLE 1
                    LED_Buffer[0] = 0x7A;
                    LED_Buffer[1] = 0x52;
                    LED_Buffer[2] = 0x5B;
                    LED_Buffer[3] = 0x00;
                    LED_Buffer[4] = 0x24;
                break;

            default:
                current_menu = 0;
                break;
        }
        if(current_menu < 99)
        {
                /* I2C scout results (Phase 0a). Dashes until the scan runs,
                   then ~2 s pages: [count | P3_0], then one page per address. */
                memset(LED_Buffer,0x00,sizeof(LED_Buffer));
                if(scout_state == 9)
                {
                        /* bus stuck low: E + SCL,SDA levels */
                        LED_Buffer[0] = numbers[14];
                        LED_Buffer[2] = numbers[scout_scl_level];
                        LED_Buffer[3] = numbers[scout_sda_level];
                }
                else if(scout_state != 4)
                {
                        /* progress: dashes + state digit (0 = timer never fired) */
                        for(int i = 0; i < 4; i++)
                                LED_Buffer[i] = 0x08; /* dash */
                        LED_Buffer[4] = numbers[scout_state];
                }
                else if(scout_temp_mode)
                {
                        /* v3 temp probe: alternate signed decimal and raw H/L hex */
                        if(!scout_temp_ok)
                        {
                                for(int i = 0; i < 5; i++)
                                        LED_Buffer[i] = 0x08; /* dash */
                        }
                        else if((counter_time / 4) % 2 == 0)
                        {
                                int8_t t = (int8_t)scout_temp_h;
                                uint8_t mag = (t < 0) ? (uint8_t)(-t) : (uint8_t)t;
                                if(t < 0)
                                        LED_Buffer[0] = 0x08; /* minus */
                                LED_Buff_setInt(mag, &LED_Buffer[2], 3);
                        }
                        else
                        {
                                LED_Buffer[1] = numbers[(scout_temp_h >> 4) & 0xF];
                                LED_Buffer[2] = numbers[scout_temp_h & 0xF];
                                LED_Buffer[3] = numbers[(scout_temp_l >> 4) & 0xF];
                                LED_Buffer[4] = numbers[scout_temp_l & 0xF];
                        }
                }
                else
                {
                        /* pages: summary, then per device: address, reg00, reg0F
                           (marker digit in position 1: 0 or F) */
                        uint8_t page = (counter_time / 4) % (scout_found_count * 3 + 1);
                        if(page == 0)
                        {
                                LED_Buffer[0] = numbers[scout_found_count];
                                LED_Buffer[4] = numbers[scout_p30_level];
                        }
                        else
                        {
                                uint8_t d = (page - 1) / 3;
                                uint8_t k = (page - 1) % 3;
                                LED_Buffer[0] = numbers[d + 1];
                                if(k == 0)
                                {
                                        uint8_t a = scout_found[d];
                                        LED_Buffer[2] = numbers[(a >> 4) & 0xF];
                                        LED_Buffer[3] = numbers[a & 0xF];
                                }
                                else
                                {
                                        uint8_t ok  = (k == 1) ? scout_reg00_ok[d] : scout_reg0f_ok[d];
                                        uint8_t val = (k == 1) ? scout_reg00[d]    : scout_reg0f[d];
                                        LED_Buffer[1] = numbers[(k == 1) ? 0 : 15];
                                        if(ok)
                                        {
                                                LED_Buffer[3] = numbers[(val >> 4) & 0xF];
                                                LED_Buffer[4] = numbers[val & 0xF];
                                        }
                                        else
                                        {
                                                LED_Buffer[3] = 0x08;
                                                LED_Buffer[4] = 0x08;
                                        }
                                }
                        }
                }
        }
}

static void timer_cb(void)
{
        if(LED_Display_state){
                GPIO_SetActive( theLedGpiosHigh[current_line].port, theLedGpiosHigh[current_line].pin );
                current_line++;
                current_line%=6;
                if(current_line == 0)
                {
                        counter_ms++;
                        if(counter_ms >=55)// every 495ms
                        {
                                counter_ms = 0;
                                counter_time++;
                                arch_printf("Menu: %i, Time %i\r\n", current_menu, realUnix);
                        }
                        memset(LED_Buffer,0x00,sizeof(LED_Buffer));
                        refreshMenu();

                }
                for(int i =0;i<7;i++)
                {
                        if((LED_Buffer[current_line] >> i) & 1)
                               GPIO_SetActive( theLedGpiosLow[i].port, theLedGpiosLow[i].pin );
                        else
                               GPIO_SetInactive( theLedGpiosLow[i].port, theLedGpiosLow[i].pin );
                }
                GPIO_SetInactive( theLedGpiosHigh[current_line].port, theLedGpiosHigh[current_line].pin );
        }
}

void start_refresh_timer(void)
{
        static tim0_2_clk_div_config_t clk_div_config =
        {
            .clk_div  = TIM0_2_CLK_DIV_8
        };
        timer0_2_clk_enable();
        timer0_2_clk_div_set(&clk_div_config);
        timer0_set_pwm_high_counter(0);
        timer0_set_pwm_low_counter(0);
        // Set timer with 2MHz source clock divided by 10 so Fclk = 2MHz/10 = 200kHz
        timer0_init(TIM0_CLK_FAST, PWM_MODE_ONE, TIM0_CLK_DIV_BY_10);
        // reload value for 100ms (T = 1/200kHz * RELOAD_100MS = 0,000005 * 20000 = 100ms)
        timer0_set_pwm_on_counter(300);
        timer0_register_callback(timer_cb);
}

static void app_wakeup_cb(void)
{
    // If state is not idle, ignore the message
    if (ke_state_get(TASK_APP) == APP_CONNECTABLE)
    {
        default_advertise_operation();
    }
}

static void app_resume_system_from_sleep(void)
{
    if (GetBits16(SYS_STAT_REG, PER_IS_DOWN))
    {
        periph_init();
    }

    if (arch_ble_ext_wakeup_get())
    {
        arch_set_sleep_mode(app_default_sleep_mode);
        arch_ble_force_wakeup();
        arch_ble_ext_wakeup_off();
        app_easy_wakeup();
    }
}


void user_app_on_init(void)
{

     default_app_on_init();
     arch_printf("Booted now\r\n");
     LED_GPIO_mode(1);
}

void user_app_on_set_dev_config_complete(void)
{
        /* Scout trigger. Registered here, NOT in user_app_on_init: the timer
           registered there never fired (bench 2026-07-16) -- on_init runs
           before TASK_APP message processing is live. This hook runs in task
           context during the boot GAPM chain. */
        static uint8_t scout_timer_armed = 0;
        if (!scout_timer_armed)
        {
                scout_timer_armed = 1;
                app_easy_timer(SCOUT_TIMER_DELAY, scout_scan_cb);
        }
        default_app_on_set_dev_config_complete();
}

static void app_button_press_cb(void)
{
    app_resume_system_from_sleep();

    app_button_enable();
    if(GPIO_GetPinStatus(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN))
            return;

    arch_printf("Button pressed\r\n");

    if(!LED_Display_state)
    {
        // Wenn aus: Einschalten und erstes Menü zeigen
        current_menu = 0;
        LED_GPIO_mode(1);
    }
    else
    {
        // Wenn an: Nächstes Menü wählen
        current_menu++;
        if(current_menu >= MAX_MENUS)
        {
            // Wenn alle Menüs durch sind: Ausschalten
            LED_GPIO_mode(0);
            current_menu = 0;
        }
    }
}

void app_button_enable(void)
{
    app_easy_wakeup_set(app_wakeup_cb);
    wkupct_register_callback(app_button_press_cb);

    if (!GPIO_GetPinStatus(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN))
    {
        wkupct_enable_irq(WKUPCT_PIN_SELECT(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN), // select pin (GPIO_BUTTON_PORT, GPIO_BUTTON_PIN)
                          WKUPCT_PIN_POLARITY(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN, WKUPCT_PIN_POLARITY_HIGH), // polarity low
                          1, // 1 event
                          0); // debouncing time = 0
    }else{
            wkupct_enable_irq(WKUPCT_PIN_SELECT(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN), // select pin (GPIO_BUTTON_PORT, GPIO_BUTTON_PIN)
                              WKUPCT_PIN_POLARITY(GPIO_BUTTON_PORT, GPIO_BUTTON_PIN, WKUPCT_PIN_POLARITY_LOW), // polarity low
                              1, // 1 event
                              0); // debouncing time = 0
    }
}

#if (BLE_SUOTA_RECEIVER)
void on_suotar_status_change(const uint8_t suotar_event)
{
    arch_printf("BLE on_suotar_status_change %u\r\n", suotar_event);
#if (!SUOTAR_SPI_DISABLE)
    uint8_t dev_id;

    // Release the SPI flash memory from power down
    spi_flash_release_from_power_down();

    // Try to auto-detect the SPI flash memory
    spi_flash_auto_detect(&dev_id);

    // Disable the SPI flash memory protection (unprotect all sectors)
    spi_flash_configure_memory_protection(SPI_FLASH_MEM_PROT_NONE);

    if(suotar_event == SUOTAR_START)
    {
        current_menu = 99;
        // Display scanning (timer0 ISR banging 13 GPIOs in active mode)
        // makes SUOTA transfers flaky; blank the screen for the upload.
        // A button press still shows _OTA; SUOTAR_END still shows _DONE.
        LED_GPIO_mode(0);
    }
    if (suotar_event == SUOTAR_END)
    {
        // Power down the SPI flash memory
        spi_flash_power_down();
        current_menu = 100;
        LED_GPIO_mode(1);
    }
#endif
}
#endif
void user_app_on_disconnect(struct gapc_disconnect_ind const *param)
{
    arch_printf("BLE Disconnected\r\n");
    default_app_on_disconnect(NULL);
    current_menu = 101;
    LED_GPIO_mode(1);

#if (BLE_BATT_SERVER)
    app_batt_poll_stop();
#endif

#if (BLE_SUOTA_RECEIVER)
    // Issue a platform reset when it is requested by the suotar procedure
    if (suota_state.reboot_requested)
    {
        // Reboot request will be served
        suota_state.reboot_requested = 0;

        // Platform reset
        platform_reset(RESET_AFTER_SUOTA_UPDATE);
    }
#endif
}

void user_app_on_connect(uint8_t conidx, struct gapc_connection_req_ind const *param)
{
    default_app_on_connection(conidx, param);
    arch_printf("BLE Connected\r\n");
    current_menu = 102;
    LED_GPIO_mode(1);
}

void app_advertise_complete(const uint8_t status)
{
    if ((status == GAP_ERR_NO_ERROR) || (status == GAP_ERR_CANCELED))
    {

    }

    if (status == GAP_ERR_CANCELED)
    {
        arch_ble_ext_wakeup_on();
        app_button_enable();
    }
}

void user_catch_rest_hndl(ke_msg_id_t const msgid,
                          void const *param,
                          ke_task_id_t const dest_id,
                          ke_task_id_t const src_id)
{
    switch(msgid)
    {
        case GATTC_EVENT_REQ_IND:
        {
            // Confirm unhandled indication to avoid GATT timeout
            struct gattc_event_ind const *ind = (struct gattc_event_ind const *) param;
            struct gattc_event_cfm *cfm = KE_MSG_ALLOC(GATTC_EVENT_CFM, src_id, dest_id, gattc_event_cfm);
            cfm->handle = ind->handle;
            KE_MSG_SEND(cfm);
        } break;

        default:
            break;
    }
}
