/* SPDX-License-Identifier: MPL-2.0
 * bhrikk: algorithms 23 to 27, the ones that are not in FIKH-S. Same contract as the generators in fikh_gen*.c: one
 * stereo block into gl/gr, and E.cfg says what the shared stages after it do. Part of fikh_core.c. */

static struct {
    float t;                                    /* KILN: gusts */
    float pk[2][5], br[2];
    fk_svf bp[2][4];
    float em, em_lp[2], em_pan, gust_a, gust_b, gust_p;
    float lx[2][3], lsm[2], ltr[2], fmp;        /* STRANGE LOOP */
    float pa, pb, dac, dacs, lo[2];             /* SHIFT REGISTER */
    uint32_t reg;
    int cmp_b;
    float dph[3], dwin[3], dosc[3], dlen[3], dinc[3], dpan[3], dnext[3], damp[3];   /* DUST TRAIN */
    float br_z[2], sw;                          /* UNDERTOW */
} G3;

static void g3_init(void)
{
    int c;
    fk_zero(&G3, sizeof G3);
    for (c = 0; c < 2; c++) {
        G3.lx[c][0] = 1.0f + 0.3f * (float)c;
        G3.lx[c][1] = 1.0f;
        G3.lx[c][2] = 20.0f;
    }
    G3.reg = 0xB5u;
    G3.gust_b = 0.5f;
}

/* ---- 23 KILN NOISE: a bed of noise. MORPH tilts its colour (brown, pink, white, blue); four resonances sit on BASIS and
 *      SEED's intervals (SPAN spreads them, right also in stereo). WARP left: gusts, the bed breathes; right: the
 *      resonances take over until it sings. SCAN: embers, sparse to a crackling fire. FUSE left diffusion, right saturation */
static void gen_kiln(float *gl, float *gr, int n)
{
    static const float CH[4] = {0.0f, 7.0f, 12.0f, 19.0f};
    float w = E.v.warp, gust = w < 0.0f ? -w : 0.0f, ton = w > 0.0f ? w : 0.0f, m = E.v.morph * 3.0f, sp = E.v.span;
    float wb = fk_clamp(1.0f - m, 0.0f, 1.0f), wp = fk_clamp(1.0f - fk_abs(m - 1.0f), 0.0f, 1.0f);
    float ww = fk_clamp(1.0f - fk_abs(m - 2.0f), 0.0f, 1.0f), wu = fk_clamp(m - 2.0f, 0.0f, 1.0f);
    float rate = E.v.scan * E.v.scan * 90.0f / FK_SR, bed = 1.0f - 0.75f * ton, g0, g1, dg;
    fk_svf_c bc[2][4];
    int c, i, k;
    for (c = 0; c < 2; c++)
        for (k = 0; k < 4; k++) {
            float st = CH[k] + 12.0f + E.r_off[k] * fk_abs(sp) * 7.0f + (c && sp > 0.0f ? E.r_off2[k] * sp * 1.5f : 0.0f);
            fk_svf_set(&bc[c][k], E.f0 * fm_exp2f((st + E.dr[c][k] * 0.01f) / 12.0f), 0.86f + 0.135f * ton);
        }
    /* the gusts: a smooth random walk between two levels */
    g0 = fk_lerp(G3.gust_a, G3.gust_b, 0.5f - 0.5f * fm_cosf(G3.gust_p * FK_PI));
    G3.gust_p += (0.10f + 0.5f * gust) * (float)n / FK_SR;
    if (G3.gust_p >= 1.0f) {
        G3.gust_p -= 1.0f;
        G3.gust_a = G3.gust_b;
        G3.gust_b = fk_rand01(&E.noise);
    }
    g1 = fk_lerp(G3.gust_a, G3.gust_b, 0.5f - 0.5f * fm_cosf(G3.gust_p * FK_PI));
    g0 = 1.0f - gust * (1.0f - g0 * g0 * 1.2f);
    g1 = 1.0f - gust * (1.0f - g1 * g1 * 1.2f);
    dg = (g1 - g0) / (float)n;
    for (i = 0; i < n; i++) {
        if (fk_rand01(&E.noise) < rate) {       /* an ember: a click with its own size and place */
            float a = fk_rand01(&E.noise);
            G3.em = (0.2f + 1.3f * a * a * a) * (fk_rng(&E.noise) & 1u ? 1.0f : -1.0f);
            G3.em_pan = fk_rand01(&E.noise);
        }
        for (c = 0; c < 2; c++) {
            float nz = fk_rand11(&E.noise), pink, x, s = 0.0f, lp, bp, hp, e, *z = G3.pk[c];
            z[0] = 0.99765f * z[0] + nz * 0.0990460f;    /* pink: Paul Kellet's economy filter */
            z[1] = 0.96300f * z[1] + nz * 0.2965164f;
            z[2] = 0.57000f * z[2] + nz * 1.0526913f;
            pink = (z[0] + z[1] + z[2] + nz * 0.1848f) * 0.22f;
            G3.br[c] = G3.br[c] * 0.996f + nz * 0.055f;
            x = G3.br[c] * wb * 1.5f + pink * wp * 1.3f + nz * ww * 0.42f + (nz - z[3]) * wu * 0.33f;
            z[3] = nz;
            for (k = 0; k < 4; k++) {
                fk_svf_run(&G3.bp[c][k], &bc[c][k], x * 0.30f, &lp, &bp, &hp);
                s += bp * (k == 0 ? 1.0f : 0.7f);
            }
            e = G3.em * (c ? G3.em_pan : 1.0f - G3.em_pan) * 2.0f;
            G3.em_lp[c] += (e - G3.em_lp[c]) * 0.35f;
            (c ? gr : gl)[i] = (x * bed + s * (0.45f + 0.5f * ton)) * g0 + (e - G3.em_lp[c]) * 0.9f + G3.em_lp[c] * 0.35f;
        }
        G3.em *= 0.90f;
        g0 += dg;
    }
    G3.em = fm_flush(G3.em);
    for (c = 0; c < 2; c++) {
        G3.em_lp[c] = fm_flush(G3.em_lp[c]);
        for (k = 0; k < 4; k++) {
            G3.bp[c][k].ic1 = fm_flush(G3.bp[c][k].ic1);
            G3.bp[c][k].ic2 = fm_flush(G3.bp[c][k].ic2);
        }
    }
    if (E.v.fuse < 0.0f)
        E.cfg.diff = -E.v.fuse;
    else
        E.cfg.sat = E.v.fuse;
}

/* ---- 24 STRANGE LOOP: two Lorenz systems turning at audio rate, one per side, their speed tied to BASIS. MORPH is rho:
 *      from a spiral through chaos to the tight periodic orbits high up. SPAN: how much faster the second one turns
 *      (±7 semitones); WARP left couples them until they lock, right a sine on BASIS shakes their speed. SCAN listens to
 *      another axis. FUSE left chorus, right saturation */
static void gen_strange(float *gl, float *gr, int n)
{
    float w = E.v.warp, cpl = w < 0.0f ? -w * 14.0f : 0.0f, fmd = w > 0.0f ? w * 0.85f : 0.0f;
    float rho = 27.0f * fm_exp2f(E.v.morph * 2.9f), sc = E.v.scan, isq = 1.0f / fm_sqrtf(rho), h[2], base;
    int c, i, q;
    /* one turn of the attractor lasts about 0.75 / sqrt(rho / 28) time units */
    base = 0.75f * fm_sqrtf(28.0f / rho) / FK_SR;
    for (c = 0; c < 2; c++) {
        float st = c ? E.v.span * 7.0f + E.r_off[1] * 0.2f : 0.0f;
        h[c] = fk_clamp(E.f0 * fm_exp2f((st + E.dr[c][0] * 0.01f) / 12.0f) * base, 1e-6f, 0.024f * 28.0f / rho + 0.004f) * 0.5f;
    }
    for (i = 0; i < n; i++) {
        float shake = 1.0f, o[2];
        if (fmd > 0.0f) {
            shake = 1.0f + fmd * fk_sin(G3.fmp);
            G3.fmp = ph_step(G3.fmp, E.f0 * (1.0f / FK_SR));
        }
        for (q = 0; q < 2; q++) {               /* two half steps, midpoint-ish: x first, then y and z with the new x */
            float d = (G3.lx[1][0] - G3.lx[0][0]) * cpl;
            for (c = 0; c < 2; c++) {
                float *v = G3.lx[c], dt = h[c] * shake, x = v[0], y = v[1], z = v[2];
                x += dt * (10.0f * (y - x) + (c ? -d : d));
                y += dt * (x * (rho - z) - y);
                z += dt * (x * y - 2.6666667f * z);
                v[0] = x;
                v[1] = y;
                v[2] = z;
            }
        }
        for (c = 0; c < 2; c++) {
            float *v = G3.lx[c], a = v[0] * 0.55f, b = v[1] * 0.42f, z = (v[2] - rho + 1.0f) * 0.42f;
            float y = sc < 0.5f ? fk_lerp(a, b, sc * 2.0f) : fk_lerp(b, z, sc * 2.0f - 1.0f);
            if (!(v[0] < 1e4f && v[0] > -1e4f && v[2] < 1e5f && v[2] > -1e5f)) {   /* it escaped: put it back */
                v[0] = 1.0f + 0.3f * (float)c;
                v[1] = 1.0f;
                v[2] = rho - 1.0f;
                y = 0.0f;
            }
            G3.ltr[c] += (y - G3.ltr[c]) * 0.0015f;      /* the wings hold for a while: take the slow lean out */
            o[c] = fk_sat((y - G3.ltr[c]) * isq * 0.95f);
        }
        gl[i] = (o[0] * 0.8f + o[1] * 0.35f) * 0.8f;
        gr[i] = (o[1] * 0.8f + o[0] * 0.35f) * 0.8f;
    }
    if (E.v.fuse < 0.0f)
        E.cfg.chorus = -E.v.fuse;
    else
        E.cfg.sat = E.v.fuse;
}

/* ---- 25 SHIFT REGISTER: two triangle oscillators and eight bits. The second clocks the first one's sign into the register,
 *      the last three bits make a stepped voltage that bends both. WARP: how far (left the first, right both). SPAN: the
 *      clock against BASIS (±3 octaves). MORPH: triangle, pulse, the comparison of the two, the bare steps.
 *      SCAN: how often the loop is closed, fully right a locked pattern. FUSE left chorus, right resonance on the steps */
static void gen_register(float *gl, float *gr, int n)
{
    float w = E.v.warp, m = E.v.morph * 3.0f, da0 = E.f0 / FK_SR, db0 = E.f0 * fm_exp2f(E.v.span * 3.0f - 3.0f) / FK_SR;
    float ka = fk_abs(w) * 2.4f, kb = w > 0.0f ? w * 2.0f : 0.0f, lock = E.v.scan, res = E.v.fuse > 0.0f ? E.v.fuse : 0.0f;
    float w0 = fk_clamp(1.0f - m, 0.0f, 1.0f), w1 = fk_clamp(1.0f - fk_abs(m - 1.0f), 0.0f, 1.0f);
    float w2 = fk_clamp(1.0f - fk_abs(m - 2.0f), 0.0f, 1.0f), w3 = fk_clamp(m - 2.0f, 0.0f, 1.0f), wd = E.v.width;
    fk_svf_c fc;
    int i;
    db0 *= fm_exp2f(E.r_off[1] * 0.5f);
    fk_svf_set(&fc, E.f0 * fm_exp2f(1.0f + G3.dac * 3.0f), 0.2f + 0.75f * res);
    for (i = 0; i < n; i++) {
        float ta, tb, a, b, p2, y, z, da, db, lp, bp, hp;
        G3.dacs += (G3.dac - G3.dacs) * 0.02f;            /* a hair of slew: steps, not clicks */
        da = fk_clamp(da0 * fk_exp2s((G3.dacs - 0.5f) * ka), 0.0f, 0.4f);
        db = fk_clamp(db0 * fk_exp2s((G3.dacs - 0.5f) * kb), 0.0f, 0.4f);
        G3.pa = ph_step(G3.pa, da);
        G3.pb = ph_step(G3.pb, db);
        ta = 4.0f * fk_abs(G3.pa - 0.5f) - 1.0f;
        tb = 4.0f * fk_abs(G3.pb - 0.5f) - 1.0f;
        if ((G3.pb < 0.5f) != G3.cmp_b) {                 /* the clock */
            G3.cmp_b = G3.pb < 0.5f;
            if (G3.cmp_b) {
                uint32_t in = fk_rand01(&E.noise) < lock ? (G3.reg >> 7) & 1u : (uint32_t)(ta > 0.0f);
                G3.reg = ((G3.reg << 1) | in) & 0xFFu;
                G3.dac = (float)((G3.reg >> 5) & 7u) / 7.0f;
            }
        }
        p2 = G3.pa + 0.5f;
        p2 -= p2 >= 1.0f ? 1.0f : 0.0f;
        a = (G3.pa < 0.5f ? 1.0f : -1.0f) + fk_blep(G3.pa, da) - fk_blep(p2, da);
        b = fk_clamp((ta - tb) * 0.06f / (da + db + 0.004f), -1.0f, 1.0f);   /* a soft comparator, slope tied to pitch */
        y = ta * w0 + a * 0.62f * w1 + b * 0.7f * w2 + (G3.dacs * 2.0f - 1.0f) * w3;
        z = (tb * w0 + b * 0.62f * w1 + a * 0.6f * w2 + ((float)((G3.reg >> 2) & 7u) / 3.5f - 1.0f) * w3 * 0.6f);
        G3.lo[1] += (z - G3.lo[1]) * 0.4f;
        if (res > 0.0f) {
            fk_svf_run(&G3.bp[0][0], &fc, y, &lp, &bp, &hp);
            y = fk_lerp(y, lp * 0.8f + bp * 0.6f, res);
        }
        gl[i] = (y * 0.75f + G3.lo[1] * 0.45f * wd * E.v.level) * 0.72f;
        gr[i] = (y * 0.75f - G3.lo[1] * 0.45f * wd * E.v.level) * 0.72f;
    }
    if (E.v.fuse < 0.0f)
        E.cfg.chorus = -E.v.fuse;
}

/* ---- 26 DUST TRAIN: three trains of short sine particles. BASIS is how fast they come, MORPH the pitch inside each one (the
 *      formant), so the note stays while the vowel moves. SCAN loosens the timing from a tone to dust. WARP left drops
 *      particles at random, right lets each one glide down as it dies. SPAN spreads the formants, right in stereo.
 *      FUSE left diffusion, right saturation */
static void gen_dust(float *gl, float *gr, int n)
{
    float w = E.v.warp, drop = w < 0.0f ? -w * 0.93f : 0.0f, gli = w > 0.0f ? w : 0.0f, sp = E.v.span, jit = E.v.scan;
    float fmt = 180.0f * fm_exp2f(E.v.morph * 5.2f), rt[3], ff[3];
    static const float RT[3] = {1.0f, 1.5f, 0.5f};
    int i, k;
    for (k = 0; k < 3; k++) {
        rt[k] = E.f0 * RT[k] * fm_exp2f((E.dr[0][k] * 0.01f + E.r_off2[k] * 0.12f) / 12.0f) / FK_SR;
        ff[k] = fk_clamp(fmt * fm_exp2f(E.r_off[k] * fk_abs(sp) * 2.0f), 40.0f, 14000.0f) / FK_SR;
    }
    for (i = 0; i < n; i++) {
        float l = 0.0f, r = 0.0f;
        for (k = 0; k < 3; k++) {
            G3.dph[k] += rt[k];
            if (G3.dph[k] >= G3.dnext[k] && G3.dwin[k] <= 0.0f) {        /* the next particle is due */
                float ex = -fm_logf(fk_rand01(&E.noise) * 0.98f + 0.02f), v = jit * jit;
                G3.dph[k] = G3.dph[k] > G3.dnext[k] + 1.0f ? 0.0f : G3.dph[k] - G3.dnext[k];
                G3.dnext[k] = fk_lerp(1.0f, 0.15f + ex * (1.0f + 5.0f * jit), v);
                if (fk_rand01(&E.noise) >= drop) {
                    float cyc = 3.0f + 5.0f * E.r_vol[k];
                    G3.dinc[k] = ff[k] * (1.0f + jit * 0.5f * fk_rand11(&E.noise));
                    G3.dlen[k] = fk_clamp(G3.dinc[k] / cyc, rt[k] * 1.05f, 0.05f);   /* the window, in 1 / samples */
                    G3.dwin[k] = 1.0f;
                    G3.dosc[k] = 0.0f;
                    G3.damp[k] = fk_lerp(1.0f, 0.4f + 0.9f * fk_rand01(&E.noise), jit);
                    G3.dpan[k] = sp > 0.0f ? fk_rand11(&E.noise) * sp * 0.9f : E.r_pan[k] * 0.3f;
                }
            }
            if (G3.dwin[k] > 0.0f) {
                float p = G3.dwin[k], e = p * p * fk_clamp((1.0f - p) * 12.0f, 0.0f, 1.0f), y = fk_sin(G3.dosc[k]) * e * G3.damp[k];
                G3.dosc[k] += G3.dinc[k] * (1.0f - gli * 0.85f * (1.0f - p));
                G3.dwin[k] -= G3.dlen[k];
                y *= k == 0 ? 1.0f : 0.7f;
                l += y * (1.0f - G3.dpan[k]);
                r += y * (1.0f + G3.dpan[k]);
            }
        }
        gl[i] = l * 0.95f;
        gr[i] = r * 0.95f;
    }
    if (E.v.fuse < 0.0f)
        E.cfg.diff = -E.v.fuse;
    else
        E.cfg.sat = E.v.fuse;
}

/* ---- 27 UNDERTOW: the bass. A sine on BASIS that nothing touches, in the middle; above it two FM pairs that growl.
 *      MORPH the FM index, SCAN the ratio (half to five, gliding), SPAN the beating between left and right pair (to
 *      ±12 semitones at the ends), WARP left breath in the index, right the octave below, driven. FUSE left chorus,
 *      right a resonance that follows MORPH */
static void gen_undertow(float *gl, float *gr, int n)
{
    static const float RA[7] = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 5.0f};
    float w = E.v.warp, idx = E.v.morph * E.v.morph * 0.95f, rp = E.v.scan * 5.999f, sp = E.v.span, br = w < 0.0f ? -w : 0.0f;
    float und = w > 0.0f ? w : 0.0f, fr, ratio, det = sp * sp * sp * 12.0f, fb = 0.10f + 0.10f * E.v.morph, dsub = E.f0 / FK_SR;
    int c, i, ri = (int)rp;
    fr = rp - (float)ri;
    fr = fk_clamp((fr - 0.35f) / 0.3f, 0.0f, 1.0f);       /* it rests on the ratios and slides between */
    ratio = fk_lerp(RA[ri], RA[ri + 1], fr);
    G3.sw = fk_wrap(G3.sw + 0.13f * (float)n / FK_SR);
    idx *= 0.85f + 0.15f * fk_sin(G3.sw);
    for (c = 0; c < 2; c++) {
        float *o = c ? gr : gl, dc = osc_inc(c, 0, c ? det + 0.04f : -0.04f), dm = dc * ratio;
        float pc = E.ph[c][0], pm = E.ph[c][1], y1 = E.fb[c][1], z = G3.br_z[c];
        for (i = 0; i < n; i++) {
            float m, x;
            z += (fk_rand11(&E.noise) - z) * 0.02f;
            m = fk_sin(pm + fb * y1);
            y1 = 0.5f * (y1 + m);
            x = fk_sin(pc + idx * (1.0f + br * z * 9.0f) * m);
            pc = ph_step(pc, dc);
            pm = ph_step(pm, dm);
            o[i] = x * 0.42f;
        }
        E.ph[c][0] = pc;
        E.ph[c][1] = pm;
        E.fb[c][1] = y1;
        G3.br_z[c] = fm_flush(z);
    }
    for (i = 0; i < n; i++) {
        float s = fk_sin(G3.pa) * 0.46f;
        if (und > 0.0f)
            s += fk_sat(fk_sin(G3.pb) * (1.0f + 4.0f * und)) * und * 0.34f;
        G3.pa = ph_step(G3.pa, dsub);
        G3.pb = ph_step(G3.pb, dsub * 0.5f);
        gl[i] += s;
        gr[i] += s;
    }
    if (E.v.fuse < 0.0f)
        E.cfg.chorus = -E.v.fuse;
    else
        E.cfg.res = E.v.fuse * 0.55f;
}
