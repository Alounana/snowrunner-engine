static int watch_export_at(const WCHAR *dir, ULONGLONG now, int expected)
{
    WCHAR path[MAX_PATH];
    int ok = sr_bb_poll_export(dir, now, path, MAX_PATH);
    if (ok && !DeleteFileW(path)) return 1;
    return !!ok != expected;
}

static int test_watch_rotation(const WCHAR *dir)
{
    int bad = 0;
    const unsigned both = SR_ANOM_GEAR_HUNT | SR_ANOM_SUSP_SATURATE;
    const unsigned counts[] = { 7, 8, 9, 32, 33 };
    for (unsigned k = 0; k < sizeof(counts) / sizeof(counts[0]); ++k) {
        unsigned n = counts[k], seen = 0;
        sr_bb_reset();
        for (unsigned step = 0; step <= 6; ++step) {
            for (unsigned i = 0; i < n; ++i) {
                SrBbInput in = make_norm_bb(1000 + step * 100 + i, 0x1000 + i, .01f);
                in.main_body = 0x2000 + i;
                in.gear = 1 + ((step + i) % 2);
                in.impact_damp_hits = i * 100 + (step == 6 ? 20 : step * 3);
                unsigned mask = sr_bb_record_and_check(&in);
                if (mask == both) ++seen;
                if (mask != (step == 6 && (n <= 32 || i < 31) ? both : 0u)) bad = 1;
            }
        }
        printf("[unit] blackbox rotation n=%u gear+impact=%u\n", n, seen);
    }
    for (unsigned reuse = 0; reuse <= 1; ++reuse) {
        sr_bb_reset();
        SrBbInput in = make_norm_bb(10000, 1, .01f);
        in.main_body = 2;
        for (unsigned i = 0; i <= 5; ++i) {
            in.gear = 1 + i % 2;
            in.impact_damp_hits = i * 3;
            if (sr_bb_record_and_check(&in)) bad = 1;
            in.now_ms += 100;
        }
        in.main_body += reuse;
        in.gear = 1;
        in.linvel[0] = -10.f;
        in.impact_damp_hits = 20;
        unsigned mask = sr_bb_record_and_check(&in);
        printf("[unit] blackbox body changed=%u mask=%u\n", reuse, mask);
        if (mask != (reuse ? 0u : both | SR_ANOM_LAUNCH_SPIKE)) bad = 1;
        if (reuse) {
            for (unsigned i = 1; i <= 6; ++i) {
                in.now_ms += 100;
                in.gear = 1 + i % 2;
                in.impact_damp_hits = 20 + (i == 6 ? 20 : i * 3);
                if (sr_bb_record_and_check(&in) != (i == 6 ? both : 0u)) bad = 1;
            }
        }
    }
    /* A suppressed trigger still returns the rule bit. Check file creation separately. */
    sr_bb_reset();
    SrBbInput a = make_norm_bb(10000, 1, .01f);
    a.angvel[0] = 11.f;
    if (sr_bb_record_and_check(&a) != SR_ANOM_SPIN_SPIKE) bad = 1;
    bad |= watch_export_at(dir, 15000, 1);
    SrBbInput b = make_norm_bb(15999, 2, .01f);
    b.susp_hit = 1;
    if (sr_bb_record_and_check(&b) != SR_ANOM_SUSP_SATURATE) bad = 1;
    b.now_ms++;
    if (sr_bb_record_and_check(&b) != SR_ANOM_SUSP_SATURATE) bad = 1;
    bad |= watch_export_at(dir, 20999, 0);
    bad |= watch_export_at(dir, 21000, 1);
    a.truck = 3;
    a.now_ms = 39999;
    if (sr_bb_record_and_check(&a) != SR_ANOM_SPIN_SPIKE) bad = 1;
    a.now_ms++;
    if (sr_bb_record_and_check(&a) != SR_ANOM_SPIN_SPIKE) bad = 1;
    bad |= watch_export_at(dir, 44999, 0);
    bad |= watch_export_at(dir, 45000, 1);
    return bad;
}
