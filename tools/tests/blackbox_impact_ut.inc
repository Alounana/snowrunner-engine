#include "../../src/tweaks/features/impact_step_hit.h"

static int test_impact_watch(const WCHAR *dir)
{
    int bad = twk_impact_step_hit(.01f, .01f, .01f) || !twk_impact_step_hit(.011f, 0, 0) ||
              !twk_impact_step_hit(0, .011f, 0) || !twk_impact_step_hit(0, 0, .011f);
    for (unsigned hz = 60; hz <= 360; hz += 60) {
        /* Spread 1.5 m/s evenly, then replay 20 discrete events at 50 ms intervals. */
        for (unsigned discrete = 0; discrete <= 1; ++discrete) {
            sr_bb_reset();
            SrBbInput in = make_norm_bb(10000, 0x1300, 1.f / hz);
            sr_bb_record_and_check(&in);
            unsigned bursts = 0;
            for (unsigned i = 1; i <= hz; ++i) {
                float cut = discrete ? (i % (hz / 20) ? 0.f : .075f) : 1.5f / hz;
                in.now_ms = 10000 + i * 1000 / hz;
                in.impact_damp_hits += twk_impact_step_hit(0, cut, 0);
                unsigned mask = sr_bb_record_and_check(&in);
                if (mask & SR_ANOM_SUSP_SATURATE) {
                    ++bursts;
                    if (in.impact_damp_hits != bursts * 20) bad = 1;
                }
            }
            unsigned expected = discrete ? 20 : (hz <= 120 ? hz : 0);
            if (in.impact_damp_hits != expected || bursts != expected / 20) bad = 1;
            printf("[unit] impact %u Hz discrete=%u hits=%u bursts=%u\n", hz, discrete, in.impact_damp_hits, bursts);
        }
        for (unsigned flags = 0; flags < 8; ++flags) {
            sr_bb_reset();
            SrBbInput in = make_norm_bb(10000, 0x1300, 1.f / hz);
            in.susp_hit = 1;
            in.susp_k = 6.f;
            in.susp_d = 8.f;
            if (sr_bb_record_and_check(&in)) bad = 1;
            in.now_ms += (flags & 1) ? 1000 : 1001;
            in.impact_damp_hits = 20;
            if (flags & 2) in.susp_k = 0;
            if (flags & 4) in.susp_d = -.01f;
            unsigned mask = sr_bb_record_and_check(&in);
            if (mask != (flags ? SR_ANOM_SUSP_SATURATE : 0u)) bad = 1;
            if (!flags) continue;
            WCHAR path[MAX_PATH];
            if (!sr_bb_poll_export(dir, 18000, path, MAX_PATH)) return 1;
            FILE *f = _wfopen(path, L"rb");
            if (!f) return 1;
            char line[512];
            unsigned seen = 0;
            while (fgets(line, sizeof(line), f)) {
                if (!strstr(line, "triggered=SUSP_SATURATE")) continue;
                if (strstr(line, "impact_burst=1 impact_steps=20 impact_window_ms=1000")) seen |= 1;
                if (strstr(line, "susp_k_out=1")) seen |= 2;
                if (strstr(line, "susp_d_out=1")) seen |= 4;
            }
            fclose(f);
            if (!DeleteFileW(path)) return 1;
            if (seen != flags) bad = 1;
        }
    }
    printf("[unit] impact watch: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
