/* Nested primary impulse and continuous batch, no live game required. */
static unsigned curb_stale, curb_jump;
static unsigned curb_seen, curb_calls, curb_errors, curb_gaps;
static void curb_sink(int trace, int ts, const char *s, unsigned n)
{
    (void)trace;
    (void)ts;
    (void)n;
    if (strstr(s, "[CurbGap]")) ++curb_gaps;
    if (strstr(s, "[CurbStep]") && strstr(s, " seq=6 ") && strstr(s, " linked=1 ") && strstr(s, "vy=/0/")) ++curb_jump;
    if (!strstr(s, "[CurbTOI]")) return;
    if (strstr(s, " match=0 ")) {
        ++curb_stale;
        return;
    }
    ++curb_seen;
    if (!strstr(s, " match=1 ") || !strstr(s, " cap=129 ") ||
        !(strstr(s, " side=0 ") ? strstr(s, " n=/0/10000/0 ") : strstr(s, " n=/0/-10000/0 ")) ||
        !(strstr(s, " stage=1 ") ? strstr(s, " mNs=/200000") : strstr(s, " mNs=/300000")))
        ++curb_errors;
}
static unsigned char __fastcall curb_fake_first(uintptr_t w, uintptr_t ev, float f, uintptr_t list)
{
    (void)ev;
    if (f != .125f || list != 77) ++curb_errors;
    ++curb_calls;
    *(float *)(w + OFF_BODY_LINVEL + 4) += 2;
    return 93;
}
static uintptr_t __fastcall curb_fake_batch(uintptr_t w, uintptr_t b, uintptr_t c, uintptr_t ev, uintptr_t e,
                                            uintptr_t f, uintptr_t g, uintptr_t h)
{
    if (b != 2 || c != 3 || e != 5 || f != 6 || g != 7 || h != 8) ++curb_errors;
    if (curb_first_hook(w, ev, .125f, 77) != 93) ++curb_errors;
    *(float *)(w + OFF_BODY_LINVEL + 4) += 1;
    return 0x123456789ULL;
}
static int test_curb(void)
{
    CurbFirst first = curb_first_orig;
    CurbBatch batch = curb_batch_orig;
    int on = g_enabled, log = g_log_on, prof = g_offroad_prof;
    curb_reset();
    curb_stale = curb_jump = 0;
    curb_seen = curb_calls = curb_errors = curb_gaps = 0;
    curb_first_orig = curb_fake_first;
    curb_batch_orig = curb_fake_batch;
    g_enabled = g_log_on = g_offroad_prof = 1;
    twk_set_log_sink(curb_sink);
    uintptr_t wheels[2][96] = { 0 }, event[24] = { 0 };
    uintptr_t w = (uintptr_t)wheels[0], other = (uintptr_t)wheels[1], ev = (uintptr_t)event;
    TruckFrameSnapshot s = { 0 };
    SuspTraceInfo tr = { 0 };
    tr.ride_count = 1;
    tr.ride[0].wheel_body = w;
    *(float *)(w + OFF_BODY_INV_MASS) = .01f;
    *(float *)(ev + 132) = 1;
    *(unsigned char *)(ev + 58) = 129;
    ride_bind(0, w);
    for (unsigned side = 0; side < 2; side++) {
        event[2 + side] = w;
        event[3 - side] = other;
        if (curb_batch_hook(w, 2, 3, ev, 5, 6, 7, 8) != 0x123456789ULL) ++curb_errors;
        curb_flush(&s, &tr, 1 + side, 1, 4 + side * 4, curb_interval(), 1);
    }
    if (curb_seen != 4 || curb_calls != 2 || curb_gaps) ++curb_errors;
    for (unsigned i = 0; i < 34; i++)
        curb_first_hook(w, ev, .125f, 77);
    curb_flush(&s, &tr, 3, 1, 12, curb_interval(), 1);
    ride_bind(0, 0);
    curb_first_hook(w, ev, .125f, 77);
    curb_flush(&s, &tr, 4, 1, 16, curb_interval(), 1);
    if (curb_seen != 36 || curb_calls != 37 || curb_gaps != 1) ++curb_errors;
    ride_bind(0, w);
    curb_first_hook(w, ev, .125f, 77);
    (void)curb_interval();
    curb_flush(&s, &tr, 5, 1, 20, curb_interval(), 0);
    tr.ride[0].wheel_vy = 3;
    curb_flush(&s, &tr, 6, 1, 24, curb_interval(), 1);
    if (curb_stale != 1 || curb_jump != 1) ++curb_errors;
    ride_bind(0, 0);
    twk_set_log_sink(NULL);
    g_enabled = on;
    g_log_on = log;
    g_offroad_prof = prof;
    curb_reset();
    curb_first_orig = first;
    curb_batch_orig = batch;
    printf("[unit] curb nested responses, side, overflow, unbind: %u errors\n", curb_errors);
    return curb_errors != 0;
}
