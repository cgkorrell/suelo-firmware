#pragma once
#include <LovyanGFX.hpp>
// LCDWIKI E32R40T, provisional until visual and touch qualification.
namespace hmi {
constexpr int LCD_CS=15, LCD_DC=2, LCD_SCK=14, LCD_MOSI=13, LCD_MISO=12;
constexpr int BL=27, TP_CS=33, TP_IRQ=36, LED_R=22, LED_G=16, LED_B=17;
constexpr int SD_CS=5, SD_SCK=18, SD_MISO=19, SD_MOSI=23, EXT_CS=21;
constexpr int AUDIO_EN=4, I2C_SDA=32, I2C_SCL=25;
constexpr int WIDTH=320, HEIGHT=480, ROTATION=3;
// Calibration is specific to the mounted landscape orientation.
constexpr char TOUCH_CAL_KEY[]="cal_r3";
class Display : public lgfx::LGFX_Device {
  lgfx::Bus_SPI bus;
  lgfx::Panel_ST7796 panelInstance;
  lgfx::Touch_XPT2046 touch;
  lgfx::Light_PWM light;
public:
  Display(){
    {auto c=bus.config();c.spi_host=SPI2_HOST;c.spi_mode=0;c.freq_write=27000000;c.freq_read=10000000;
      c.spi_3wire=false;c.use_lock=true;c.dma_channel=SPI_DMA_CH_AUTO;
      c.pin_sclk=LCD_SCK;c.pin_mosi=LCD_MOSI;c.pin_miso=LCD_MISO;c.pin_dc=LCD_DC;bus.config(c);panelInstance.setBus(&bus);}
    {auto c=panelInstance.config();c.pin_cs=LCD_CS;c.pin_rst=-1;c.pin_busy=-1;
      c.memory_width=WIDTH;c.memory_height=HEIGHT;c.panel_width=WIDTH;c.panel_height=HEIGHT;
      c.offset_x=0;c.offset_y=0;c.offset_rotation=0;c.readable=false;c.invert=false;c.rgb_order=false;c.bus_shared=true;
      panelInstance.config(c);}
    {auto c=light.config();c.pin_bl=BL;c.invert=false;c.freq=5000;c.pwm_channel=7;light.config(c);panelInstance.setLight(&light);}
    {auto c=touch.config();c.spi_host=SPI2_HOST;c.freq=1000000;c.pin_sclk=LCD_SCK;c.pin_mosi=LCD_MOSI;c.pin_miso=LCD_MISO;
      c.pin_cs=TP_CS;c.pin_int=TP_IRQ;c.bus_shared=true;c.offset_rotation=0;
      c.x_min=0;c.x_max=4095;c.y_min=0;c.y_max=4095;touch.config(c);panelInstance.setTouch(&touch);}
    setPanel(&panelInstance);
  }
};
}
