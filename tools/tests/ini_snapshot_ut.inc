static int test_ini_snapshot(void)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH];
    const char *cases[] = { "", ";comment=1", " [main]\nEnabled=", "Enabled=0\n" };
    int bad = 0, missing;
    DWORD n;
    if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"ini", 0, path)) return 1;
    for (unsigned i = 0; i < 4; i++) {
        HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, TRUNCATE_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) { bad = 1; break; }
        if (!WriteFile(h, cases[i], (DWORD)strlen(cases[i]), &n, NULL)) bad = 1;
        if (i == 3 && sr_ini_read_snapshot(path, &n, 1, &missing)) bad = 1;
        CloseHandle(h);
        char *data = sr_ini_read_snapshot(path, &n, 1, &missing);
        if (missing || ((data != NULL) != (i == 3)) || (data && strcmp(data, cases[i]))) bad = 1;
        if (data) HeapFree(GetProcessHeap(), 0, data);
    }
    DeleteFileW(path);
    if (sr_ini_read_snapshot(path, &n, 1, &missing) || !missing) bad = 1;
    if (sr_ini_create_default(L"", "x", 1) || sr_ini_read_snapshot(L"", &n, 0, &missing) || missing)
        bad = 1;
    if (!sr_ini_create_default(path, "Enabled=0", 9) || sr_ini_create_default(path, "Enabled=1", 9)) bad = 1;
    char *saved = sr_ini_read_snapshot(path, &n, 0, &missing);
    if (!saved || n != 9 || memcmp(saved, "Enabled=0", 9)) bad = 1;
    if (saved) HeapFree(GetProcessHeap(), 0, saved);
    DeleteFileW(path);
    printf("[unit] test_ini_snapshot: %s\n", bad ? "FAIL" : "PASS");
    return bad;
}
