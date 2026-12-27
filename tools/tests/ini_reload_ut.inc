static int test_hot_candidate(void (*cold)(const char *, DWORD), int (*parse)(const char *, DWORD), const char *group, const char *invalid_number)
{
    int bad = 0;
    int prev_reload = g_reload_hotkey, prev_toggle = g_toggle_hotkey;
    for (int mask = 0; mask < 8; ++mask) {
        int parent = mask & 1, reload = (mask >> 1) & 1, toggle = (mask >> 2) & 1;
        int r, t;
        char ini[96];
        int len = snprintf(ini, sizeof ini, "Hotkeys=%d\nReloadHotkey=%d\nToggleHotkey=%d\n", parent, reload, toggle);
        cold(ini, (DWORD)len);
        bad |= g_hotkeys != parent || g_reload_hotkey != reload || g_toggle_hotkey != toggle;
        const char candidate[] = "Enabled=1\nReloadHotkey=0\nToggleHotkey=1";
        bad |= !parse(candidate, sizeof candidate - 1) || g_reload_hotkey != 0 || g_toggle_hotkey != 1;
        sr_bind_hotkeys(parent, reload, toggle, VK_F10, &r, &t);
        bad |= r != (parent && reload ? VK_F9 : 0) || t != (parent && toggle ? VK_F10 : 0);
    }
    g_reload_hotkey = prev_reload;
    g_toggle_hotkey = prev_toggle;
    const char *reject[] = {
        "UnknownSetting=1", "Enabled=banana", "Enabled=trueX", "Enabled=1\nEnabled= # truncated", group, invalid_number
    };
    g_enabled = 0;
    for (unsigned i = 0; i < sizeof(reject) / sizeof(reject[0]); i++) {
        bad |= parse(reject[i], (DWORD)strlen(reject[i])) || g_enabled != 0;
    }
    const char mixed[] = "UnknownSetting=1\nEnabled=on ; comment";
    bad |= !parse(mixed, sizeof(mixed) - 1) || !g_enabled;
    bad |= !parse("Enabled=0", 9) || g_enabled;
    SrIniRetry retry = { 0 };
    SrIniStamp cur = { 1, 2, 3 };
    for (int i = 0; i < 4; i++)
        bad |= sr_ini_retry_after(&retry, &cur, ERROR_SHARING_VIOLATION, 100) != (100ULL + (250ULL << i));
    bad |= sr_ini_retry_after(&retry, &cur, ERROR_LOCK_VIOLATION, 100) != 0;
    bad |= sr_ini_retry_after(&retry, &cur, ERROR_LOCK_VIOLATION, 100) != 350;
    cur.wt_lo++;
    bad |= sr_ini_retry_after(&retry, &cur, ERROR_LOCK_VIOLATION, 100) != 350;
    bad |= sr_ini_retry_after(&retry, &cur, ERROR_INVALID_DATA, 100) != 0;
    printf("[unit] strict hot INI and bounded lock retries: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
