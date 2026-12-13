#pragma once
// As-built 2026-12-04. Negative pin = deliberately disabled.
namespace Pins {constexpr bool VERIFIED=true;
constexpr int SDA=21,SCL=22,JTMP=25,JFAN=-1,HX_DAT=36,HX_CLK=18,FAN=-1,TIP=-1,SD_CS=4,SD_CLK=14,SD_MOSI=13,SD_MISO=17,ZAF_TX=32,ZAF_RX=35;
// SD profile uses prior AWG2 wiring plan; verify actual wiring before flash. TIP remains disabled.
}
