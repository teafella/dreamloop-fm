/* SPDX-License-Identifier: GPL-3.0-only
 * The master effects after DRIVE: DIST (9 types), CHORUS and PHASER. Included by pl_engine.c, which owns the buffers.
 * The laws are InfeKt-FM1's (github.com/j0kerpack/InfeKt-FM1, firmware/cleaner/engine/sy_fx.c chorus(), phaser(),
 * distortion(); sy_cln_d14_ref.h, sy_dist_tab.c; Copyright (C) 2026 J0KERPACK, GPL-3.0-only): the measured curves of
 * DIST types 1-4 (stored as 16 bit), type 5's two tables as 33 nodes, the mix laws of the chorus and the phaser, the
 * phaser's allpass sections (swept 849 Hz x 2^((st - 64) / 13.28), a triangle) and the chorus' antiphase delays.
 *
 * Settings: S.mfx[3][4] (pl_app.h), four 0..127 values each, pushed by eng_set_mfx.
 *   DIST   TYPE 0..11 (0 off) AMOUNT MIX LEVEL (64 = 0 dB, +-12 dB)
 *   CHORUS MIX RATE DEPTH FEEDBACK (64 = none; the delay is fixed at 7 ms, the swing is DEPTH of it)
 *   PHASER MIX RATE DEPTH FEEDBACK (64 = none; four sections, the sweep starts at 370 Hz and goes DEPTH of the way up)
 * DIST and CHORUS run on the sum after DRIVE, before the reverb; the PHASER after the reverb. Each costs nothing while
 * its type or mix is 0. */
extern const int16_t PL_SINE[1024];
static volatile uint8_t mfx_v[3][4] PL_POOL;       /* (zero until pushed: all off) */
void eng_set_mfx(const uint8_t v[3][4])
{
    int i, j;
    for (i = 0; i < 3; i++) for (j = 0; j < 4; j++) mfx_v[i][j] = v[i][j];
}

/* sin(2 pi cyc) from the app's one stored sine, linear between its 1024 points */
static float mfx_sin(float cyc)
{
    const float p = (cyc - pl_floorf(cyc)) * 1024.0f;
    const int i = (int)p;
    const float f = p - (float)i;
    return ((float)PL_SINE[i & 1023] * (1.0f - f) + (float)PL_SINE[(i + 1) & 1023] * f) * (1.0f / 32767.0f);
}
/* the LFOs' rate: 0.05 Hz .. 36 Hz, exponential in the knob */
static float mfx_hz(int rate) { return 0.05f * pl_exp2f((float)rate * (9.5f / 127.0f)); }

static const uint16_t DS[4][2][113] = {{{5059, 5668, 6300, 6913, 7519, 8128, 8735, 9345, 9940, 11103, 12277, 13403,
                14508, 15614, 16651, 17702, 18707, 20650, 22475, 24195, 25814, 27330, 28751, 30075,
                31336, 33602, 35579, 37325, 38867, 40238, 41460, 42549, 43551, 45251, 46644, 47814,
                48812, 49668, 50412, 51060, 51646, 52619, 53393, 54035, 54571, 55029, 55423, 55762,
                56068, 56571, 56963, 57293, 57565, 57782, 57985, 58157, 58307, 58559, 58760, 58885,
                59011, 59136, 59261, 59387, 59512, 59638, 59763, 59889, 60014, 60140, 60265, 60391,
                60516, 60642, 60767, 60893, 61018, 61143, 61269, 61394, 61520, 61645, 61771, 61896,
                62022, 62147, 62273, 62398, 62524, 62649, 62775, 62900, 63026, 63151, 63277, 63402,
                63527, 63653, 63778, 63904, 64029, 64155, 64280, 64406, 64531, 64657, 64782, 64908,
                65033, 65159, 65284, 65410, 65535},
        {5333, 6000, 6665, 7294, 7925, 8556, 9187, 9818, 10449, 11711, 12971, 14106,
                15247, 16384, 17526, 18656, 19641, 21632, 23610, 25290, 27020, 28564, 29981, 31404,
                32635, 34963, 36959, 38721, 40272, 41646, 42869, 43958, 44957, 46647, 48031, 49194,
                50181, 51029, 51764, 52404, 52983, 53940, 54703, 55333, 55862, 56313, 56700, 57035,
                57334, 57833, 58224, 58550, 58820, 59048, 59246, 59419, 59570, 59821, 60022, 60184,
                60321, 60436, 60535, 60620, 60694, 60819, 60919, 61020, 61120, 61220, 61321, 61421,
                61521, 61622, 61722, 61822, 61923, 62023, 62123, 62224, 62324, 62424, 62525, 62625,
                62725, 62826, 62926, 63026, 63127, 63227, 63327, 63428, 63528, 63628, 63729, 63829,
                63930, 64030, 64130, 64231, 64331, 64431, 64532, 64632, 64732, 64833, 64933, 65033,
                65134, 65234, 65334, 65435, 65535}},
    {{3840, 4307, 4784, 5258, 5728, 6197, 6664, 7132, 7588, 8507, 9410, 10304,
                11182, 12052, 12901, 13743, 14567, 16165, 17699, 19166, 20567, 21904, 23175, 24379,
                25539, 27667, 29573, 31289, 32835, 34228, 35489, 36626, 37674, 39491, 40996, 42278,
                43383, 44322, 45151, 45880, 46536, 47634, 48516, 49245, 49858, 50384, 50824, 51212,
                51564, 52144, 52600, 52981, 53292, 53560, 53790, 53993, 54195, 54398, 54600, 54803,
                55005, 55208, 55410, 55613, 55815, 56018, 56220, 56423, 56625, 56828, 57030, 57233,
                57435, 57638, 57840, 58043, 58245, 58448, 58650, 58853, 59055, 59258, 59460, 59663,
                59865, 60068, 60270, 60473, 60675, 60878, 61080, 61283, 61485, 61688, 61890, 62093,
                62295, 62498, 62700, 62903, 63105, 63308, 63510, 63713, 63915, 64118, 64320, 64522,
                64725, 64927, 65130, 65332, 65535},
        {6144, 6912, 7680, 8449, 9217, 9985, 10753, 11520, 12292, 13818, 15389, 16649,
                17819, 19012, 20199, 21385, 22579, 24936, 27377, 29173, 30756, 32397, 34003, 35688,
                36960, 39108, 41379, 43053, 44559, 46041, 47103, 48256, 49183, 50826, 52139, 53245,
                54179, 54977, 55668, 56265, 56807, 57700, 58410, 58997, 59488, 59905, 60264, 60573,
                60852, 61309, 61670, 61965, 62214, 62425, 62607, 62762, 62902, 63135, 63317, 63467,
                63594, 63699, 63790, 63873, 63943, 64058, 64152, 64226, 64289, 64343, 64388, 64428,
                64461, 64518, 64564, 64590, 64615, 64641, 64666, 64692, 64717, 64743, 64769, 64794,
                64820, 64845, 64871, 64896, 64922, 64947, 64973, 64998, 65024, 65050, 65075, 65101,
                65126, 65152, 65177, 65203, 65228, 65254, 65280, 65305, 65331, 65356, 65382, 65407,
                65433, 65458, 65484, 65509, 65535}},
    {{5415, 6093, 6769, 7448, 8114, 8737, 9366, 9994, 10622, 11878, 13132, 14395,
                15619, 16699, 17801, 18891, 20007, 22140, 23944, 25814, 27580, 29057, 30606, 32031,
                33270, 35677, 37710, 39514, 41113, 42519, 43770, 44890, 45913, 47649, 49068, 50263,
                51274, 52144, 52899, 53555, 54149, 55130, 55914, 56564, 57105, 57565, 57962, 58306,
                58615, 59122, 59527, 59859, 60135, 60371, 60573, 60747, 60903, 61163, 61365, 61534,
                61673, 61791, 61893, 61981, 62059, 62187, 62286, 62370, 62440, 62511, 62581, 62651,
                62722, 62792, 62862, 62933, 63003, 63073, 63144, 63214, 63284, 63355, 63425, 63495,
                63566, 63636, 63706, 63777, 63847, 63917, 63988, 64058, 64128, 64199, 64269, 64339,
                64410, 64480, 64550, 64621, 64691, 64761, 64832, 64902, 64972, 65043, 65113, 65183,
                65254, 65324, 65394, 65465, 65535},
        {5682, 6392, 7103, 7813, 8523, 9234, 9944, 10655, 11364, 12785, 14206, 15627,
                17047, 18469, 19888, 21312, 22718, 25608, 28273, 29584, 31034, 32448, 33870, 35294,
                36702, 39585, 42245, 43513, 44925, 46294, 47706, 48960, 49675, 51259, 52730, 53650,
                54672, 55414, 56072, 56699, 57188, 58073, 58757, 59327, 59802, 60205, 60551, 60852,
                61121, 61562, 61913, 62200, 62440, 62643, 62817, 62967, 63103, 63323, 63501, 63646,
                63767, 63861, 63947, 64023, 64089, 64188, 64278, 64350, 64410, 64460, 64505, 64543,
                64576, 64632, 64675, 64712, 64741, 64766, 64788, 64807, 64822, 64850, 64872, 64894,
                64916, 64938, 64960, 64982, 65005, 65027, 65049, 65071, 65093, 65115, 65137, 65159,
                65181, 65204, 65226, 65248, 65270, 65292, 65314, 65336, 65358, 65380, 65402, 65425,
                65447, 65469, 65491, 65513, 65535}},
    {{5666, 6374, 7083, 7791, 8499, 9208, 9916, 10624, 11332, 12749, 14165, 15582,
                16998, 18415, 19830, 21251, 22654, 25528, 28215, 29538, 30981, 32391, 33809, 35228,
                36634, 39503, 42198, 43471, 44876, 46235, 47639, 48915, 49629, 51199, 52684, 53608,
                54624, 55380, 56029, 56665, 57152, 58041, 58726, 59298, 59774, 60178, 60525, 60827,
                61096, 61538, 61890, 62178, 62418, 62621, 62796, 62947, 63082, 63305, 63478, 63621,
                63742, 63843, 63930, 64006, 64073, 64185, 64272, 64345, 64405, 64456, 64500, 64538,
                64572, 64628, 64671, 64708, 64738, 64763, 64785, 64804, 64819, 64847, 64869, 64892,
                64914, 64936, 64958, 64980, 65003, 65025, 65047, 65069, 65091, 65113, 65136, 65158,
                65180, 65202, 65224, 65247, 65269, 65291, 65313, 65335, 65358, 65380, 65402, 65424,
                65446, 65468, 65491, 65513, 65535},
        {4696, 5284, 5870, 6458, 7045, 7632, 8219, 8807, 9394, 10568, 11742, 12917,
                14091, 15265, 16440, 17614, 18789, 21137, 23486, 25835, 28183, 30532, 32882, 35223,
                37602, 42206, 43315, 44522, 45703, 46891, 48079, 49262, 50461, 52797, 53667, 54584,
                55474, 56426, 57083, 57508, 57990, 58915, 59472, 60059, 60470, 60854, 61177, 61444,
                61701, 62103, 62425, 62689, 62910, 63096, 63255, 63393, 63517, 63719, 63880, 64012,
                64122, 64215, 64295, 64363, 64426, 64526, 64604, 64671, 64726, 64773, 64813, 64848,
                64880, 64930, 64971, 65005, 65032, 65057, 65077, 65094, 65110, 65136, 65156, 65173,
                65187, 65199, 65208, 65216, 65224, 65237, 65250, 65263, 65275, 65288, 65301, 65314,
                65327, 65340, 65353, 65366, 65379, 65392, 65405, 65418, 65431, 65444, 65457, 65470,
                65483, 65496, 65509, 65522, 65535}}};
static const float DA[4][2][9] = {{{0.67538f, 0.57538f, 0.46984f, 0.39062f, 0.32729f, 0.27447f, 0.23224f, 0.20069f, 0.18081f},
        {-0.33132f, -0.28221f, -0.23044f, -0.19159f, -0.16052f, -0.13461f, -0.11389f, -0.098347f, -0.088648f}},
    {{1.2073f, 1.0288f, 0.84027f, 0.69966f, 0.58625f, 0.5011f, 0.42582f, 0.37848f, 0.34306f},
        {-0.13238f, -0.11275f, -0.092064f, -0.076545f, -0.064131f, -0.054815f, -0.046538f, -0.041365f, -0.037489f}},
    {{0.38882f, 0.33725f, 0.28864f, 0.25521f, 0.22786f, 0.20657f, 0.18833f, 0.1792f, 0.17352f},
        {-0.094355f, -0.081837f, -0.070044f, -0.061935f, -0.055303f, -0.05014f, -0.045716f, -0.043515f, -0.042125f}},
    {{0.16364f, 0.15088f, 0.13931f, 0.13042f, 0.12275f, 0.11507f, 0.10867f, 0.10484f, 0.10244f},
        {-0.081494f, -0.075137f, -0.069407f, -0.064948f, -0.061127f, -0.057303f, -0.054118f, -0.052206f, -0.051014f}}};
static const float DK[4][2][9] = {{{2.5825f, 3.3056f, 4.3128f, 5.604f, 7.2568f, 9.4003f, 12.189f, 15.776f, 20.221f},
        {4.9719f, 6.3641f, 8.3031f, 10.789f, 13.971f, 18.098f, 23.468f, 30.478f, 38.93f}},
    {{1.886f, 2.4141f, 3.1496f, 4.0785f, 5.2814f, 6.8414f, 8.8405f, 11.481f, 14.665f},
        {10.25f, 13.12f, 17.117f, 22.242f, 28.802f, 37.309f, 48.379f, 62.832f, 80.256f}},
    {{5.8692f, 7.5126f, 9.8016f, 12.736f, 16.493f, 21.364f, 27.703f, 35.978f, 45.956f},
        {19.732f, 25.257f, 32.953f, 42.819f, 55.448f, 71.825f, 93.136f, 120.54f, 154.5f}},
    {{19.743f, 25.272f, 33.086f, 42.843f, 55.479f, 71.866f, 93.189f, 121.03f, 154.59f},
        {35.868f, 45.911f, 59.9f, 77.834f, 100.79f, 130.56f, 169.3f, 219.87f, 280.85f}}};
static const uint16_t D5G[33] = {1505,1736,1983,2247,2527,2808,3087,3360,3624,4026,4425,4815,
    5193,5818,6451,7087,7722,8690,9681,10690,11709,13624,15702,17945,
    20358,23681,27283,31173,35354,41112,47353,54088,59467
};      /* the hard clip's gain x 1000 and limit x 65535 every 4th intensity */
static const uint16_t D5L[33] = {6166,6166,6166,6166,6166,5941,5716,5491,5266,5074,4881,4688,
    4496,4367,4239,4110,3982,3886,3789,3693,3597,3629,3661,3693,
    3725,3757,3789,3821,3853,3886,3918,3950,3974
};


typedef struct { float hp, ph, hold; } dist_st_t;
static dist_st_t ds[2] PL_POOL;
/* what each type's output is multiplied by so that the types come out alike in level at AMOUNT 64 (measured: host/mfx_test.c) */
#define DG1 1.167f
#define DG2 1.129f
#define DG3 1.303f
#define DG4 1.691f
#define DG5 2.403f
#define DG6 3.694f
static const float DIST_GAIN[10] = {1.0f, DG1, DG2, DG3, DG4, DG5, DG6, 1.0f, 1.0f, 1.0f};

static float d_node(const uint16_t *t, float it, float scale)      /* 33 nodes 4 intensities apart, linear between */
{
    int k = (int)(it * 0.25f);
    float w;
    if (k > 31) k = 31;
    w = it * 0.25f - (float)k;
    return ((float)t[k] + w * ((float)t[k + 1] - (float)t[k])) * scale;
}
static float d_abs(float x) { return x < 0.0f ? -x : x; }
static float d_s(const uint16_t *S, float z)       /* the shape S at z: linear between the points 2^-3 (1 + q / 8) .. */
{
    union { float f; uint32_t u; } u;
    int e, j;
    u.f = z;
    e = (int)(u.u >> 23) - (127 - 3);
    if (e < 0) return z * (float)S[0] * (8.0f / 65535.0f);
    j = e * 8 + (int)((u.u >> 20) & 7u);
    if (j >= 112) return (float)S[112] * (1.0f / 65535.0f);
    return ((float)S[j] + (float)(u.u & 0xFFFFFu) * (1.0f / 1048576.0f) * ((float)S[j + 1] - (float)S[j])) * (1.0f / 65535.0f);
}

static void dist_run(float *l, float *r, int n)
{
    const int t = mfx_v[0][0];
    const float it = (float)mfx_v[0][1], q = it * (1.0f / 127.0f), mix = (float)mfx_v[0][2] * (1.0f / 127.0f),
                trim = pl_exp2f(((float)mfx_v[0][3] - 64.0f) * (1.0f / 32.0f)) * DIST_GAIN[t < 10 ? t : 0];
    int c, i;
    if (t < 1 || t > 9 || mix <= 0.0f) return;
    for (c = 0; c < 2; c++) {
        float *x = c ? r : l;
        dist_st_t *s = &ds[c];
        float dry[BLK];
        for (i = 0; i < n; i++) dry[i] = x[i];
        switch (t) {
        case 1: case 2: case 3: case 4: {
            const int k = it >= 112.0f ? 7 : (int)(it * (1.0f / 16.0f));
            const float w = k == 7 ? (it - 112.0f) * (1.0f / 15.0f) : it * (1.0f / 16.0f) - (float)k;
            float ca[2], cb[2], ka[2], kb[2];
            int h;
            for (h = 0; h < 2; h++) {
                ca[h] = (1.0f - w) * DA[t - 1][h][k]; cb[h] = w * DA[t - 1][h][k + 1];
                ka[h] = DK[t - 1][h][k]; kb[h] = DK[t - 1][h][k + 1];
            }
            for (i = 0; i < n; i++) {
                const float v = pl_clampf(x[i], -1.0f, 1.0f), z = d_abs(v);
                h = v < 0.0f;
                x[i] = ca[h] * d_s(DS[t - 1][h], ka[h] * z) + cb[h] * d_s(DS[t - 1][h], kb[h] * z);
            }
            break;
        }
        case 5: {
            const float g = d_node(D5G, it, 0.001f), lim = d_node(D5L, it, 1.0f / 65535.0f);
            for (i = 0; i < n; i++) x[i] = pl_clampf(g * x[i], -lim, lim);
            break;
        }
        case 6: {
            static const float A[9] = {0.06248f, 0.06054f, 0.05858f, 0.05663f, 0.05466f, 0.05278f, 0.05071f, 0.04879f, 0.04689f};
            const int k = it >= 112.0f ? 7 : (int)(it * (1.0f / 16.0f));
            const float w = k == 7 ? (it - 112.0f) * (1.0f / 15.0f) : it * (1.0f / 16.0f) - (float)k;
            const float amp = A[k] + w * (A[k + 1] - A[k]), kk = 4.0f * pl_exp2f(0.748f * it * (1.0f / 32.0f));
            for (i = 0; i < n; i++) x[i] = amp * mfx_sin(kk * pl_clampf(x[i], -1.0f, 1.0f));
            break;
        }
        case 7: {                                   /* rectifier: the signal and its absolute value, DC removed */
            const float dr = 1.0f - q * q, rect = 2.0f * pl_exp2f(1.4f * pl_log2f(q > 1e-6f ? q : 1e-6f)), a = 20.9f * 6.2832f * INV_SR;
            float z = s->hp;
            for (i = 0; i < n; i++) { const float v = dr * x[i] + rect * d_abs(x[i]); z += a * (v - z); x[i] = v - z; }
            s->hp = z;
            break;
        }
        case 8: {                                   /* quantiser: 512 steps at 0, 8 at 127 */
            static const float Q8[9] = {512.0f, 256.0f, 128.0f, 64.0f, 512.0f / 12.0f, 32.0f, 512.0f / 24.0f, 16.0f, 8.0f};
            const float qq = it * (1.0f / 16.0f);
            const int k = (int)qq;
            const float ist = Q8[k] + (qq - (float)k) * (Q8[k + 1] - Q8[k]), st = 1.0f / ist;
            for (i = 0; i < n; i++) x[i] = st * pl_floorf(x[i] * ist + 0.5f);
            break;
        }
        default: {                                  /* 9: rate reducer, a sample and hold */
            float inc = 1.0f, ph = s->ph, h = s->hold;
            if (it > 2.0f) inc = 0.4810875f * pl_exp2f(-(it - 2.0f) * 0.01953f); else if (it > 1.0f) inc = 1.0f - (it - 1.0f) * 0.5189f;
            for (i = 0; i < n; i++) {
                const float o = h;
                ph += inc;
                if (ph >= 1.0f) { ph -= pl_floorf(ph); h = x[i]; }
                x[i] = o;
            }
            s->ph = ph; s->hold = h;
            break;
        }
        }
        for (i = 0; i < n; i++) x[i] = dry[i] + (x[i] * trim - dry[i]) * mix;
    }
}

/* ---- CHORUS: two delay lines in antiphase, a smoothed sine LFO, a feedback; InfeKt's mix law (equal power to 64, then
 * the dry fades to nothing and the wet to full). The delay is 321 frames (7.3 ms, InfeKt's delay 40) and the swing
 * 8 x 40 frames x DEPTH / 128, so the lines read from 321 down to 4 frames behind. */
#define CH_N 512
#define CH_D 321.0f
static int16_t ch_buf[2][CH_N] PL_POOL;                /* x 8192: +-4 */
static float ch_ph PL_POOL, ch_u PL_POOL;
static uint32_t ch_w PL_POOL;
static uint8_t ch_was PL_POOL;                         /* it ran last block */

static void chorus_run(const float *in, float *l, float *r, int n)   /* in: the sounds' sends; l, r: the sum, the wet is added */
{
    float m = (float)mfx_v[1][0], wet;
    const float dph = mfx_hz(mfx_v[1][1]) * INV_SR, fb = 0.977f * ((float)mfx_v[1][3] - 64.0f) * (1.0f / 64.0f),
                dm = 320.0f * (float)mfx_v[1][2] * (1.0f / 128.0f), d0 = CH_D - dm,
                sm = 1.0f - pl_exp2f(-1.4427f * 2.0f * PL_PI * 200.0f * INV_SR);   /* tau 0.8 ms */
    float ph = ch_ph, u = ch_u;
    uint32_t w = ch_w;
    int i;
    m += pl_maxf(0.0f, m - 126.0f);                    /* 127 counts as 128 */
    wet = m <= 64.0f ? 0.707f * m * (1.0f / 64.0f) : 0.707f + 0.293f * (m - 64.0f) * (1.0f / 64.0f);
    for (i = 0; i < n; i++) {
        float dl, dr, yl, yr;
        int a, b;
        ph += dph;
        if (ph >= 1.0f) ph -= 1.0f;
        u += sm * (0.5f - 0.5f * mfx_sin(ph + 0.25f) - u);
        dl = pl_maxf(1.0f, CH_D - dm * u);
        dr = pl_maxf(1.0f, d0 + dm * u);
        a = (int)dl; b = (int)dr;
        {
            const float fl = dl - (float)a, fr = dr - (float)b;
            const float l0 = (float)ch_buf[0][(w - (uint32_t)a) & (CH_N - 1)], l1 = (float)ch_buf[0][(w - (uint32_t)a - 1u) & (CH_N - 1)],
                        r0 = (float)ch_buf[1][(w - (uint32_t)b) & (CH_N - 1)], r1 = (float)ch_buf[1][(w - (uint32_t)b - 1u) & (CH_N - 1)];
            yl = (l0 + (l1 - l0) * fl) * (1.0f / 8192.0f);
            yr = (r0 + (r1 - r0) * fr) * (1.0f / 8192.0f);
        }
        ch_buf[0][w & (CH_N - 1)] = (int16_t)(pl_clampf(in[i] + fb * yl, -3.99f, 3.99f) * 8192.0f);
        ch_buf[1][w & (CH_N - 1)] = (int16_t)(pl_clampf(in[i] + fb * yr, -3.99f, 3.99f) * 8192.0f);
        w++;
        l[i] += wet * yl;
        r[i] += wet * yr;
    }
    ch_ph = ph; ch_u = u; ch_w = w;
}

/* ---- PHASER: four second-order allpass sections a side (a low Q, 0.82), their notch swept by a triangle from 370 Hz
 * upwards by DEPTH of the way to the top (the right side 1.105 x the left), the feedback (up to 0.7) round all four; InfeKt's
 * crossfade (the dry 1 - 0.302 q, the wet 0.698 q up to 64, then the other way) */
static float ph_z[2][8] PL_POOL, ph_fz[2] PL_POOL, ph_ph PL_POOL;

static void phaser_run(const float *in, float *l, float *r, int n)
{
    const float v = (float)mfx_v[2][0], dep = (float)mfx_v[2][2] * (1.0f / 128.0f), fb = 0.7f * ((float)mfx_v[2][3] - 64.0f) * (1.0f / 64.0f);
    float wet, u, b0[2], b1[2];
    int c, i, s;
    if (v <= 64.0f) wet = 0.698f * (v * (1.0f / 64.0f));
    else wet = 1.0f - 0.302f * ((127.0f - v) * (1.0f / 63.0f));
    ph_ph += mfx_hz(mfx_v[2][1]) * INV_SR * (float)n;
    ph_ph -= pl_floorf(ph_ph);
    u = d_abs(1.0f - 2.0f * ph_ph);                    /* a triangle: the notch moves at a constant rate in octaves */
    for (c = 0; c < 2; c++) {
        const float st = 49.0f + dep * (127.3f - 48.0f) * u,
                    f = pl_minf(849.0f * pl_exp2f((st - 64.0f) * (1.0f / 13.28f)) * (c ? 1.105f : 1.0f), 0.47f * SR),
                    w = f * INV_SR * PL_TWO_PI, al = pl_sinf(w) * (1.0f / 1.64f), ia = 1.0f / (1.0f + al);
        b0[c] = (1.0f - al) * ia;
        b1[c] = -2.0f * pl_cosf(w) * ia;
    }
    for (c = 0; c < 2; c++) {
        float *x = c ? r : l, *z = ph_z[c], fbv = ph_fz[c];
        for (i = 0; i < n; i++) {
            float y = in[i] + fb * fbv;
            for (s = 0; s < 4; s++) {                  /* transposed direct form II: b0 b1 1 over 1 b1 b0 */
                const float o = b0[c] * y + z[2 * s];
                z[2 * s] = b1[c] * y - b1[c] * o + z[2 * s + 1];
                z[2 * s + 1] = y - b0[c] * o;
                y = o;
            }
            fbv = y;
            x[i] += wet * y;
        }
        ph_fz[c] = fbv;
    }
}

/* DIST on the sum (before the reverb); CHORUS and PHASER are sends: the sounds' own sends go in, only the wet comes back (the
 * chorus before the reverb, the phaser after it). A send effect runs while a send is on and for two seconds after (its tails);
 * idle, its state is cleared once */
static void mfx_pre(float *l, float *r, const float *chb, int *live, int n)
{
    const int dist_on = mfx_v[0][0] >= 1 && mfx_v[0][0] <= 9 && mfx_v[0][2] > 0;
    if (dist_on) dist_run(l, r, n);
    else pl_memset(ds, 0, sizeof ds);
    if (mfx_v[1][0] > 0 && *live > 0) { chorus_run(chb, l, r, n); ch_was = 1; *live -= n; }
    else if (ch_was) { pl_memset(ch_buf, 0, sizeof ch_buf); ch_u = 0.0f; ch_was = 0; }
}
static uint8_t ph_was PL_POOL;
static void mfx_post(float *l, float *r, const float *phb, int *live, int n)
{
    if (mfx_v[2][0] > 0 && *live > 0) { phaser_run(phb, l, r, n); ph_was = 1; *live -= n; }
    else if (ph_was) { pl_memset(ph_z, 0, sizeof ph_z); pl_memset(ph_fz, 0, sizeof ph_fz); ph_was = 0; }
}
