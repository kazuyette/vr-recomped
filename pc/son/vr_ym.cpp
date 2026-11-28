// Virtua Racing, recompile pour PC : YM3438 de la carte son, par ymfm
// (Aaron Giles, licence BSD-3, voir ymfm/LICENSE). Enveloppe C minimale,
// avec les minuteries A et B (le pilote du 68000 peut les interroger).
#include "ymfm/ymfm_opn.h"
#include <stdint.h>

namespace {
struct interface_ym : public ymfm::ymfm_interface {
    int32_t reste[2] = { -1, -1 };          // horloges avant expiration, -1 = arretee
    void ymfm_set_timer(uint32_t t, int32_t duree) override { if (t < 2) reste[t] = duree; }
    void avancer(int32_t horloges){
        for (int t = 0; t < 2; t++){
            if (reste[t] < 0) continue;
            reste[t] -= horloges;
            if (reste[t] <= 0){ reste[t] = -1; m_engine->engine_timer_expired(t); }
        }
    }
};
interface_ym INTF;
ymfm::ym3438 *YM;
}

extern "C" {
void vr_ym_init(void){ if (!YM) YM = new ymfm::ym3438(INTF); YM->reset(); INTF.reste[0] = INTF.reste[1] = -1; }
void vr_ym_ecrire(unsigned offset, uint8_t v){ YM->write(offset & 3, v); }
uint8_t vr_ym_lire(unsigned offset){ return YM->read(offset & 3); }
/* un echantillon (8 MHz / 144 = 55 555 Hz), en entiers signes ~16 bits */
void vr_ym_echantillon(int32_t *g, int32_t *d){
    ymfm::ym3438::output_data o;
    YM->generate(&o, 1);
    INTF.avancer(144);
    *g = o.data[0]; *d = o.data[1];
}
}
