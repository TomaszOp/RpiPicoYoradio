// freertos_compat.cpp – wspólny sprzętowy spinlock dla sekcji krytycznych portMUX (patrz freertos_compat.h).
#include "freertos_compat.h"

#include "hardware/sync.h"

namespace pico_compat {
spin_lock_t* muxSpinLock = spin_lock_init(spin_lock_claim_unused(true));
volatile int8_t muxOwnerCore = -1;
volatile uint16_t muxDepth = 0;
} // namespace pico_compat
