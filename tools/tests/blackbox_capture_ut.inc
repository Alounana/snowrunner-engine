static unsigned test_trigger_id, test_request_id, test_file_id;
static void test_capture_observer(const char *kind, const char *detail, unsigned id)
{
    if (!strcmp(kind, "anomaly") && strstr(detail, "last_normal_tick_hex=")) test_trigger_id = id;
    if (!strcmp(kind, "capture_request")) test_request_id = id;
    if (!strcmp(kind, "snapshot") && strstr(detail, ".log")) test_file_id = id;
}

/* Repeated anomalies must not displace the original trigger, even after ring wrap. */
static int test_sustained_capture(const WCHAR *dir)
{
    const unsigned sizes[] = { 600u, 601u, 1200u, 1800u, 3600u };
    int bad = 0;
    for (unsigned j = 0; j < sizeof(sizes) / sizeof(sizes[0]); j++) {
        WCHAR path[MAX_PATH];
        sr_bb_reset();
        SrBbInput in = make_norm_bb(9900, 0x1000, 1.f / 360.f);
        ULONGLONG offset = j == 4 ? 30000ULL : 0ULL;
        if (offset) {
            for (unsigned i = 0; i < 220; ++i) {
                in.now_ms = 1000ULL + i * 100ULL;
                sr_bb_record_and_check(&in);
            }
        }
        in.now_ms = offset + 9900;
        sr_bb_record_and_check(&in);
        in.fdyn_angle = 41.f;
        in.fdyn_eq = 1.f;
        in.fdyn_diff = 40.f;
        for (unsigned i = 0; i < sizes[j]; i++) {
            unsigned n = sizes[j] > 1800u ? 1800u : sizes[j];
            in.now_ms = offset + 10000ULL + i * 5000ULL / (n - 1u);
            if (!(sr_bb_record_and_check(&in) & SR_ANOM_SPIN_SPIKE)) bad = 1;
        }
        unsigned previous_id = test_file_id;
        sr_bb_observe(test_capture_observer);
        int exported = sr_bb_poll_export(dir, offset + 20100, path, MAX_PATH);
        sr_bb_observe(NULL);
        if (!exported || test_file_id == previous_id || test_file_id != test_trigger_id ||
            test_request_id != test_file_id) return 1;
        unsigned recorded_id = 0;
        FILE *f = _wfopen(path, L"rb");
        if (!f) return 1;
        unsigned pre = 0, trigger = 0, marker = 0, post = 0, late = 0, rows = 0;
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            if (sscanf(line, "capture_id=%u", &recorded_id) == 1) continue;
            if (strstr(line, ">>> TRIGGER <<<")) marker++;
            unsigned when = 0;
            if (sscanf(line, ">>> %ums", &when) == 1) {
                if (when == offset + 10000 && strstr(line, "eq=1.00 angle=41.00 diff=40.00")) trigger++;
                rows++;
            } else if (strncmp(line, "    ", 4) == 0 && sscanf(line, " %ums", &when) == 1) {
                if (when == offset + 9900) pre++;
                if (when == offset + 15000) post++;
                if (when > offset + 15000) late++;
                rows++;
            }
        }
        fclose(f);
        if (recorded_id != test_file_id) bad = 1;
        if (rows > 600 || (offset && rows != 600)) bad = 1;
        if (pre != 1u || trigger != 1u || marker != 1u || post != 1u || late) bad = 1;
    }
    printf("[unit] sustained capture and frame angles: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
