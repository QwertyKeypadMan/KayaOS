/* ==============================================================================
 * kchild -- M5 spawn/wait testi icin pencere acmayan cocuk surec.
 * ------------------------------------------------------------------------------
 * Argumanlari seri loga yazar ve 42 koduyla cikar. Ebeveyn (kruntime)
 * kaya_spawn() + kaya_wait_blocking() ile bu kodu dogrular.
 * ============================================================================== */
#include "kaya/libkaya.h"

int main(void) {
    kaya_logf("[M5-CHILD] pid=%d argc=%d", kaya_getpid(), kaya_argc());
    for (int i = 0; i < kaya_argc(); i++) {
        kaya_logf("[M5-CHILD] argv[%d]=%s", i, kaya_argv(i));
    }
    kaya_logf("[M5-CHILD] heap total=%u", (unsigned int)kaya_heap_total());
    return 42;
}
