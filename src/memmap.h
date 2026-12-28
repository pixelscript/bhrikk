/* SPDX-License-Identifier: MPL-2.0 */
/* bhrikk: the sound core's buffers (on the FM-1 they come from a pool; here they are just static) */
#pragma once
#include "../dsp/fikh_core.h"
static inline const fk_mem *mem_map(void)
{
    static int16_t dl[2][FK_DL_N], rv[FK_RV_N], sh[FK_SH_N];
    static float ch[2][FK_CH_N], ap[FK_AP_N], cb[4][FK_CB_N], wt[FK_WT_SETS * FK_WT_WAVES * FK_WT_LEN], sn[FK_SIN_N + 1], rva[FK_RVA_N];
    static fk_mem m;
    m = (fk_mem){{dl[0], dl[1]}, {ch[0], ch[1]}, ap, {cb[0], cb[1], cb[2], cb[3]}, wt, sn, rv, rva, sh};
    return &m;
}
