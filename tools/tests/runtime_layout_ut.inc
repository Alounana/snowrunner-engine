/* Resolver only. No image is mapped and no game or host is started. */
#include <shellapi.h>
static int test_runtime_layout(int check_proxy)
{
    WCHAR bin[MAX_PATH], image[MAX_PATH], home[MAX_PATH], path[MAX_PATH], other[MAX_PATH];
    SrLayout layout;
    swprintf(bin, MAX_PATH, L"build\\layout_%lu", GetCurrentProcessId());
#define CHECK_LAYOUT(expr)                                                                                             \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            printf("layout FAIL line %d\n", __LINE__);                                                                 \
            return 1;                                                                                                  \
        }                                                                                                              \
    } while (0)
#define DIR(rel)                                                                                                       \
    do {                                                                                                               \
        join_w(path, MAX_PATH, bin, L##rel);                                                                           \
        CHECK_LAYOUT(CreateDirectoryW(path, NULL));                                                                    \
    } while (0)
#define DROP(rel)                                                                                                      \
    do {                                                                                                               \
        join_w(path, MAX_PATH, bin, L##rel);                                                                           \
        CHECK_LAYOUT(RemoveDirectoryW(path));                                                                          \
    } while (0)
#define FILE_AT(dst, rel)                                                                                              \
    do {                                                                                                               \
        join_w(dst, MAX_PATH, bin, L##rel);                                                                            \
        HANDLE h = CreateFileW(dst, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);                  \
        CHECK_LAYOUT(h != INVALID_HANDLE_VALUE);                                                                       \
        CloseHandle(h);                                                                                                \
    } while (0)
#define RESOLVE(self) sr_layout_resolve(bin, self, &layout)
    CHECK_LAYOUT(CreateDirectoryW(bin, NULL));
    /* A failed diagnostic must not redirect bytes into a different file. */
    FILE_AT(path, "\\proxy_loader.log");
    CHECK_LAYOUT(!sr_loader_failure(bin, "SR_Engine.asi", 5) && DeleteFileW(path));
    CHECK_LAYOUT(sr_loader_failure(bin, "SR_Engine.asi", 5));
    WIN32_FILE_ATTRIBUTE_DATA before, after;
    CHECK_LAYOUT(GetFileAttributesExW(path, GetFileExInfoStandard, &before) && before.nFileSizeLow);
    CHECK_LAYOUT(sr_loader_failure(bin, "SR_Engine.asi", 5));
    CHECK_LAYOUT(GetFileAttributesExW(path, GetFileExInfoStandard, &after) &&
                 after.nFileSizeLow == before.nFileSizeLow * 2);
    join_w(other, MAX_PATH, bin, L"\\extra.log");
    if (CreateHardLinkW(other, path, NULL)) {
        CHECK_LAYOUT(!sr_loader_failure(bin, "SR_Engine.asi", 5) && DeleteFileW(other));
    } else {
        printf("loader log hard link unavailable (%lu)\n", GetLastError());
    }
    HANDLE log_lock = CreateFileW(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK_LAYOUT(log_lock != INVALID_HANDLE_VALUE && !sr_loader_failure(bin, "SR_Engine.asi", 5));
    CloseHandle(log_lock);
    CHECK_LAYOUT(SetFileAttributesW(path, FILE_ATTRIBUTE_READONLY) && !sr_loader_failure(bin, "SR_Engine.asi", 5));
    CHECK_LAYOUT(SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL) && MoveFileW(path, other));
    if (CreateSymbolicLinkW(path, L"extra.log", 2u)) {
        CHECK_LAYOUT(!sr_loader_failure(bin, "SR_Engine.asi", 5) && DeleteFileW(path));
    } else {
        printf("loader log symlink unavailable (%lu)\n", GetLastError());
    }
    CHECK_LAYOUT(GetFileAttributesExW(other, GetFileExInfoStandard, &before) &&
                 before.nFileSizeLow == after.nFileSizeLow && DeleteFileW(other));
    CHECK_LAYOUT(sr_loader_failure(bin, "SR_Engine.asi", 5) && DeleteFileW(path));
    DIR("\\proxy_loader.log");
    CHECK_LAYOUT(!sr_loader_failure(bin, "SR_Engine.asi", 5));
    DROP("\\proxy_loader.log");
    printf("loader log isolation: PASS\n");
    if (check_proxy) {
        int argc = 0;
        WCHAR **args = CommandLineToArgvW(GetCommandLineW(), &argc);
        CHECK_LAYOUT(args && argc == 3);
        DIR("\\SR_Plugin");
        join_w(image, MAX_PATH, bin, L"\\SR_Plugin\\SR_Engine.asi");
        CHECK_LAYOUT(!RESOLVE(NULL) && !layout.engine[0]);
        CHECK_LAYOUT(CopyFileW(args[2], image, TRUE));
        LocalFree(args);
        CHECK_LAYOUT(RESOLVE(NULL) && !wcscmp(layout.engine, image));
        CHECK_LAYOUT(GetFileAttributesW(layout.runtime) == INVALID_FILE_ATTRIBUTES);
        DIR("\\SR_Plugin\\Runtime");
        FILE_AT(path, "\\SR_Plugin\\Runtime\\SR_Engine.disabled");
        FILE_AT(other, "\\SR_Plugin\\Runtime\\update.pending");
        CHECK_LAYOUT(!RESOLVE(NULL) && !layout.engine[0] && !layout.runtime[0]);
        CHECK_LAYOUT(DeleteFileW(other) && !RESOLVE(NULL) && !RESOLVE(image));
        CHECK_LAYOUT(DeleteFileW(path) && RESOLVE(NULL));
        FILE_AT(other, "\\SR_Plugin\\Runtime\\install.pending");
        CHECK_LAYOUT(!RESOLVE(NULL) && !layout.engine[0] && DeleteFileW(other) && RESOLVE(NULL));
        FILE_AT(other, "\\SR_Plugin\\Runtime\\removed.json");
        CHECK_LAYOUT(!RESOLVE(NULL) && DeleteFileW(other) && RESOLVE(NULL));
        FILE_AT(other, "\\SR_Plugin\\Runtime\\SR_Switch.v2");
        CHECK_LAYOUT(!RESOLVE(NULL) && DeleteFileW(other) && RESOLVE(NULL));
        join_w(other, MAX_PATH, bin, L"\\renamed.asi");
        CHECK_LAYOUT(CopyFileW(image, other, TRUE));
        CHECK_LAYOUT(!RESOLVE(NULL) && !RESOLVE(image) && DeleteFileW(other) && RESOLVE(NULL));
        FILE_AT(other, "\\SR_Hosted.v2");
        CHECK_LAYOUT(!RESOLVE(NULL) && DeleteFileW(other) && RESOLVE(NULL));
        CHECK_LAYOUT(DeleteFileW(image) && !RESOLVE(NULL) && !layout.engine[0]);
        DROP("\\SR_Plugin\\Runtime");
        DROP("\\SR_Plugin");
        printf("proxy layout refusal and retry: PASS\n");
    }
    DIR("\\plugins");
    DIR("\\plugins\\中文 [BackupTruck] & 1");
    DIR("\\scripts");
    DIR("\\modloader");
    FILE_AT(image, "\\plugins\\中文 [BackupTruck] & 1\\SR_Engine.asi");
    join_w(home, MAX_PATH, bin, L"\\SR_Plugin");
    CHECK_LAYOUT(!RESOLVE(NULL) && !RESOLVE(L"wrong") && GetFileAttributesW(home) == INVALID_FILE_ATTRIBUTES);
    DIR("\\plugins\\中文 [BackupTruck] & 1\\SR_Plugin");
    DIR("\\plugins\\中文 [BackupTruck] & 1\\SR_Plugin\\Runtime");
    FILE_AT(other, "\\plugins\\中文 [BackupTruck] & 1\\SR_Plugin\\Runtime\\SR_Engine.disabled");
    CHECK_LAYOUT(!RESOLVE(image) && GetFileAttributesW(home) == INVALID_FILE_ATTRIBUTES);
    FILE_AT(path, "\\SR_Engine.dll");
    CHECK_LAYOUT(DeleteFileW(image) && !RESOLVE(path) && DeleteFileW(path));
    FILE_AT(image, "\\plugins\\中文 [BackupTruck] & 1\\SR_Engine.asi");
    CHECK_LAYOUT(DeleteFileW(other));
    FILE_AT(other, "\\plugins\\中文 [BackupTruck] & 1\\SR_Plugin\\readme.txt");
    CHECK_LAYOUT(RESOLVE(image) && layout.hosted && !wcscmp(layout.engine, image));
    join_w(path, MAX_PATH, home, L"\\Config");
    CHECK_LAYOUT(!wcscmp(layout.config, path) && RESOLVE(image));
    CHECK_LAYOUT(DeleteFileW(other));
    DROP("\\plugins\\中文 [BackupTruck] & 1\\SR_Plugin\\Runtime");
    DROP("\\plugins\\中文 [BackupTruck] & 1\\SR_Plugin");
    FILE_AT(other, "\\modloader\\SR_Engine.dll");
    CHECK_LAYOUT(!RESOLVE(image) && !RESOLVE(other));
    CHECK_LAYOUT(DeleteFileW(image));
    CHECK_LAYOUT(RESOLVE(other) && !RESOLVE(NULL));
    CHECK_LAYOUT(DeleteFileW(other));
    DIR("\\scripts\\Backups");
    FILE_AT(image, "\\scripts\\Backups\\SR_Engine.dll");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(image));
    DROP("\\scripts\\Backups");
    DIR("\\scripts\\SR_Plugin");
    FILE_AT(image, "\\scripts\\SR_Plugin\\SR_Engine.asi");
    CHECK_LAYOUT(!RESOLVE(image));
    DROP("\\SR_Plugin\\Config");
    DROP("\\SR_Plugin\\Logs");
    DROP("\\SR_Plugin\\Runtime");
    DROP("\\SR_Plugin");
    CHECK_LAYOUT(RESOLVE(image) && DeleteFileW(image));
    FILE_AT(other, "\\scripts\\SR_Plugin\\Config\\240Hz.ini");
    CHECK_LAYOUT(SetFileAttributesW(other, FILE_ATTRIBUTE_READONLY));
    DIR("\\scripts\\custom");
    FILE_AT(image, "\\scripts\\custom\\SR_Engine.dll");
    join_w(path, MAX_PATH, bin, L"\\scripts\\SR_Plugin\\Config");
    CHECK_LAYOUT(RESOLVE(image) && !wcscmp(layout.config, path));
    CHECK_LAYOUT(SetFileAttributesW(other, FILE_ATTRIBUTE_NORMAL) && DeleteFileW(other));
    FILE_AT(other, "\\scripts\\SR_Plugin\\Runtime\\SR_Engine.disabled");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other));
    DIR("\\scripts\\SR_Plugin\\Runtime\\SR_Defaults.v2");
    CHECK_LAYOUT(!RESOLVE(image));
    DROP("\\scripts\\SR_Plugin\\Runtime\\SR_Defaults.v2");
    FILE_AT(other, "\\plugins\\240Hz.dll");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other));
    CHECK_LAYOUT(DeleteFileW(image));
    join_w(path, MAX_PATH, bin, L"\\scripts\\SR_Plugin\\Config");
    FILE_AT(image, "\\SR_Engine.asi");
    CHECK_LAYOUT(RESOLVE(image) && !wcscmp(layout.config, path) && !RESOLVE(NULL));
    CHECK_LAYOUT(GetFileAttributesW(home) == INVALID_FILE_ATTRIBUTES && DeleteFileW(image));
    /* All pairs, including P3 top vs child, must reject both actual paths before any write. */
    CHECK_LAYOUT(GetFileAttributesW(home) == INVALID_FILE_ATTRIBUTES);
    DIR("\\OptiScaler");
    FILE_AT(image, "\\SR_Engine.asi");
    CHECK_LAYOUT(RESOLVE(image) && DeleteFileW(image));
    join_w(path, MAX_PATH, bin, L"\\OptiScaler\\plugins");
    CHECK_LAYOUT(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
    DIR("\\OptiScaler\\plugins");
    DIR("\\update");
    DIR("\\update\\中文 StageCoach");
    const WCHAR *positions[] = { L"\\SR_Engine.asi", L"\\modloader\\SR_Engine.dll",
                                 L"\\OptiScaler\\plugins\\SR_Engine.asi", L"\\update\\SR_Engine.asi",
                                 L"\\update\\中文 StageCoach\\SR_Engine.dll" };
    join_w(path, MAX_PATH, bin, L"\\scripts\\SR_Plugin\\Config");
    for (unsigned i = 0; i < sizeof positions / sizeof positions[0]; ++i) {
        join_w(image, MAX_PATH, bin, positions[i]);
        HANDLE f = CreateFileW(image, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK_LAYOUT(f != INVALID_HANDLE_VALUE);
        CloseHandle(f);
        CHECK_LAYOUT(RESOLVE(image) && !wcscmp(layout.config, path) && !RESOLVE(NULL));
        for (unsigned j = 0; j < i; ++j) {
            join_w(other, MAX_PATH, bin, positions[j]);
            f = CreateFileW(other, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
            CHECK_LAYOUT(f != INVALID_HANDLE_VALUE);
            CloseHandle(f);
            CHECK_LAYOUT(!RESOLVE(image) && !RESOLVE(other) && DeleteFileW(other));
        }
        FILE_AT(other, "\\scripts\\SR_Plugin\\Runtime\\update.pending");
        CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other));
        FILE_AT(other, "\\scripts\\SR_Plugin\\Runtime\\SR_Engine.disabled");
        CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other));
        CHECK_LAYOUT(RESOLVE(image) && GetFileAttributesW(home) == INVALID_FILE_ATTRIBUTES && DeleteFileW(image));
    }
    FILE_AT(image, "\\OptiScaler\\plugins\\SR_Engine.asi");
    join_w(path, MAX_PATH, bin, L"\\.\\optiscaler\\.\\PLUGINS\\sr_engine.ASI");
    CHECK_LAYOUT(RESOLVE(path));
    DIR("\\OptiScaler\\plugins\\SR_Plugin");
    FILE_AT(other, "\\OptiScaler\\plugins\\SR_Plugin\\SR_Tweaks.ini");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other));
    DROP("\\OptiScaler\\plugins\\SR_Plugin");
    FILE_AT(other, "\\update\\other.dll");
    HANDLE locked = CreateFileW(other, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK_LAYOUT(locked != INVALID_HANDLE_VALUE && RESOLVE(image));
    CloseHandle(locked);
    CHECK_LAYOUT(DeleteFileW(other));
    join_w(other, MAX_PATH, bin, L"\\update\\alias.dll");
    if (CreateHardLinkW(other, image, NULL)) {
        CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other) && RESOLVE(image));
    } else {
        CHECK_LAYOUT(GetLastError() == ERROR_NOT_SUPPORTED || GetLastError() == ERROR_INVALID_FUNCTION);
    }
    CHECK_LAYOUT(DeleteFileW(image));
    FILE_AT(image, "\\update\\中文 StageCoach\\SR_Engine.dll");
    FILE_AT(other, "\\update\\update.pending");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other));
    FILE_AT(other, "\\update\\中文 StageCoach\\SR_Engine.asi.pending");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other));
    FILE_AT(other, "\\update\\中文 StageCoach\\other.tmp");
    CHECK_LAYOUT(RESOLVE(image) && DeleteFileW(other) && DeleteFileW(image));
    DIR("\\update\\staging");
    FILE_AT(image, "\\update\\staging\\SR_Engine.asi");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(image));
    DROP("\\update\\staging");
    DIR("\\update\\车辆包.PENDING");
    FILE_AT(image, "\\update\\车辆包.PENDING\\SR_Engine.asi");
    CHECK_LAYOUT(!RESOLVE(image));
    FILE_AT(other, "\\OptiScaler\\plugins\\SR_Engine.dll");
    CHECK_LAYOUT(!RESOLVE(other) && DeleteFileW(image) && RESOLVE(other) && DeleteFileW(other));
    DROP("\\update\\车辆包.PENDING");
    FILE_AT(image, "\\update\\SR_Engine.asi");
    FILE_AT(other, "\\update\\SR_Engine.dll.new");
    CHECK_LAYOUT(!RESOLVE(image) && DeleteFileW(other) && RESOLVE(image) && DeleteFileW(image));
    DROP("\\update\\中文 StageCoach");
    /* Exercise the actual MAX_PATH boundary without relying on the checkout path length. */
    DWORD len = GetFullPathNameW(bin, MAX_PATH, other, NULL);
    CHECK_LAYOUT(len && len < MAX_PATH);
    join_w(path, MAX_PATH, other, L"\\update\\");
    size_t limit = MAX_PATH - 1 - wcslen(L"\\SR_Engine.asi");
    CHECK_LAYOUT(wcslen(path) < limit);
    for (size_t k = wcslen(path); k < limit; ++k)
        path[k] = L'x';
    path[limit] = 0;
    CHECK_LAYOUT(CreateDirectoryW(path, NULL));
    join_w(image, MAX_PATH, path, L"\\SR_Engine.asi");
    HANDLE edge = CreateFileW(image, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK_LAYOUT(edge != INVALID_HANDLE_VALUE);
    CloseHandle(edge);
    CHECK_LAYOUT(wcslen(image) == MAX_PATH - 1 && sr_layout_resolve(other, image, &layout));
    WCHAR too_long[MAX_PATH + 1];
    join_w(too_long, MAX_PATH + 1, image, L"x");
    CHECK_LAYOUT(!sr_layout_resolve(other, too_long, &layout) && !layout.version && !layout.engine[0] &&
                 !layout.runtime[0] && !layout.config[0] && !layout.logs[0]);
    CHECK_LAYOUT(DeleteFileW(image) && RemoveDirectoryW(path));
    DROP("\\update");
    DROP("\\OptiScaler\\plugins");
    DROP("\\OptiScaler");
    /* An intermediate link must not turn an unsupported directory into a P2 location. */
    DIR("\\mods");
    DIR("\\mods\\plugins");
    FILE_AT(image, "\\mods\\plugins\\SR_Engine.dll");
    join_w(path, MAX_PATH, bin, L"\\OptiScaler");
    if (CreateSymbolicLinkW(path, L"mods", SYMBOLIC_LINK_FLAG_DIRECTORY | 2u)) {
        CHECK_LAYOUT(!sr_loader_failure(path, "SR_Engine.asi", 5));
        join_w(other, MAX_PATH, bin, L"\\OptiScaler\\plugins\\SR_Engine.dll");
        CHECK_LAYOUT(GetFileAttributesW(other) != INVALID_FILE_ATTRIBUTES && !RESOLVE(other));
        CHECK_LAYOUT(RemoveDirectoryW(path));
        printf("layout directory symlink: PASS\n");
    } else {
        printf("layout directory symlink unavailable (%lu)\n", GetLastError());
    }
    CHECK_LAYOUT(DeleteFileW(image));
    DROP("\\mods\\plugins");
    DROP("\\mods");
    DROP("\\scripts\\custom");
    DROP("\\scripts\\SR_Plugin\\Config");
    DROP("\\scripts\\SR_Plugin\\Logs");
    DROP("\\scripts\\SR_Plugin\\Runtime");
    DROP("\\scripts\\SR_Plugin");
    DROP("\\scripts");
    DROP("\\plugins\\中文 [BackupTruck] & 1");
    DROP("\\plugins");
    DROP("\\modloader");
    CHECK_LAYOUT(RemoveDirectoryW(bin));
#undef RESOLVE
#undef FILE_AT
#undef DROP
#undef DIR
#undef CHECK_LAYOUT
    printf("engine runtime layout: PASS\n");
    return 0;
}
