#ifndef displayILI9341_h
#define displayILI9341_h

#include "Arduino.h"
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include "fonts/bootlogo99x64.h"
#include "fonts/dsfont52.h"

typedef GFXcanvas16 Canvas;
#if defined(ARDUINO_ARCH_RP2040)
#include "../pico/pico_ili9341.h"
typedef PicoILI9341 yoDisplay; // PICO: Adafruit_ILI9341 z blokadą dla wielu zadań (src/pico/pico_ili9341.h)
#else
typedef Adafruit_ILI9341 yoDisplay;
#endif

#include "tools/commongfx.h"

#if __has_include("conf/displayILI9341conf_custom.h")
  #include "conf/displayILI9341conf_custom.h"
#else
  #include "conf/displayILI9341conf.h"
#endif

#endif
