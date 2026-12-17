// 引脚来自原厂固件 trae_card 1.2.2 的板级配置表（FoloToy AI passport，ESP32-C3）
#pragma once
#define LCD_HRES 240
#define LCD_VRES 320
#define PIN_LCD_MOSI 9
#define PIN_LCD_SCLK 8
#define PIN_LCD_CS 1
#define PIN_LCD_DC 20
#define PIN_LCD_BL 21
#define LCD_PCLK_HZ (40 * 1000 * 1000)
#define PIN_I2C_SDA 10
#define PIN_I2C_SCL 7
#define PIN_I2S_MCLK 6
#define PIN_I2S_BCK 5
#define PIN_I2S_WS 3
#define PIN_I2S_DOUT 2
#define PIN_I2S_DIN 4
#define BTN_ADC_CHANNEL ADC_CHANNEL_0 /* GPIO0 */
