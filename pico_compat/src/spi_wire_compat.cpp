// spi_wire_compat.cpp – nakładki SPI/Wire/ADC (patrz spi_wire_compat.h).
#include "spi_wire_compat.h"

#undef Wire // w tym pliku "Wire" to oryginalny obiekt arduino-pico (tu go nie używamy)

namespace pico_compat {

bool spiSetPins(SPIClassRP2040& spi, int sck, int miso, int mosi, int ss) {
    bool ok = true;
    if (sck >= 0) { ok &= spi.setSCK((pin_size_t)sck); }
    if (miso >= 0) { ok &= spi.setRX((pin_size_t)miso); }
    if (mosi >= 0) { ok &= spi.setTX((pin_size_t)mosi); }
    if (ss >= 0) { ok &= spi.setCS((pin_size_t)ss); }
    return ok;
}

bool spiBegin(SPIClassRP2040& spi, int sck, int miso, int mosi, int ss) {
    bool ok = spiSetPins(spi, sck, miso, mosi, ss);
    spi.begin(); // CS sterowany programowo przez biblioteki (jak na ESP32)
    return ok;
}

} // namespace pico_compat

bool TwoWireCompat::begin(int sda, int scl, uint32_t frequency) {
    bool ok = true;
    if (sda >= 0) { ok &= setSDA((pin_size_t)sda); }
    if (scl >= 0) { ok &= setSCL((pin_size_t)scl); }
    if (!ok) { return false; }
    TwoWire::begin(); // tryb master
    if (frequency) { setClock(frequency); }
    return true;
}

#ifndef __WIRE0_DEVICE
#define __WIRE0_DEVICE i2c0 // jak w Wire.cpp arduino-pico, gdy wariant płytki tego nie definiuje
#endif

// Ta sama sprzętowa magistrala i domyślne piny co Wire z arduino-pico (wariant płytki).
TwoWireCompat WireCompat(__WIRE0_DEVICE, PIN_WIRE0_SDA, PIN_WIRE0_SCL);

// analogRead() 12-bitowy jak na ESP32 – ustawiany przy starcie, przed setup().
namespace {
struct AdcResolutionInit {
    AdcResolutionInit() { analogReadResolution(12); }
} s_adcResolutionInit;
} // namespace

