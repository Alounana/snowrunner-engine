int sr_test_block_anomalies;
extern uint32_t sr_test_jsonl_used(uint32_t next);

static int has_boot_limit_note(const WCHAR *path)
{
    FILE *f = _wfopen(path,L"rb");
    if(!f) return 0;
    char tail[1025] = {0};
    int ok=fseek(f,-1024,SEEK_END)==0 && fread(tail,1,1024,f)==1024 &&
        strstr(tail,"File byte limit reached: boot.log")!=NULL;
    fclose(f);
    return ok;
}

static int test_session_limits(void)
{
    const WCHAR *root = L"build\\tmp\\test_log_limit";
    const WCHAR *boot = L"build\\tmp\\test_log_limit\\SR_Logs\\latest\\boot.log";
    const WCHAR *trace = L"build\\tmp\\test_log_limit\\SR_Logs\\latest\\trace.log";
    const WCHAR *coop = L"build\\tmp\\test_log_limit\\SR_Logs\\latest\\coop.log";
    const WCHAR *soil = L"build\\tmp\\test_log_limit\\SR_Logs\\latest\\offroad_soil.csv";
    const unsigned int mib = 1024u * 1024u;
    WIN32_FILE_ATTRIBUTE_DATA a, b, c;
    char line[510];
    int bad = 0;
    rm_tree_recursive_w(root);
    CreateDirectoryW(root, NULL);
    if (!sr_log_init(root)) return 1;
    sr_log_set_limit(SR_LOG_CH_TRACE,1);
    sr_log_set_limit(SR_LOG_CH_COOP,2);
    sr_log_set_limit(SR_LOG_CH_BOOT,1);
    memset(line, 'a', sizeof(line));
    for (unsigned i = 0; i <= 2u*mib / 512u; ++i) {
        sr_log_push(SR_LOG_CH_TRACE, 1, line, sizeof(line));
        sr_log_push(SR_LOG_CH_COOP,0,line,sizeof(line));
        if (i % 256u == 255u) sr_log_drain();
    }
    sr_log_push_ts(SR_LOG_CH_BOOT, 0, "after_limit");
    for(unsigned i=0;i<=(mib/512u);i++) {
        sr_log_push(SR_LOG_CH_BOOT,0,line,sizeof(line));
        if(i%256u==255u) sr_log_drain();
    }
    sr_log_push_ts(SR_LOG_CH_SOIL, 1, "late_csv");
    sr_log_drain();
    const WCHAR *dir = sr_log_get_anomalies_dir();
    uint32_t old = sr_test_jsonl_used(19u * 1024u * 1024u - 1025u * 512u);
    if (!sr_coop_diag_export_manual(111u, dir) || sr_coop_diag_export_manual(112u, dir)) bad = 1;
    uint32_t used = sr_test_jsonl_used(old);
    if (used >= 19u * 1024u * 1024u) bad = 1;
    sr_log_shutdown();
    if (!GetFileAttributesExW(boot, GetFileExInfoStandard, &a) ||
        !GetFileAttributesExW(trace, GetFileExInfoStandard, &b) ||
        !GetFileAttributesExW(coop, GetFileExInfoStandard, &c) ||
        a.nFileSizeLow > mib || b.nFileSizeLow != mib || c.nFileSizeLow!=2u*mib ||
        !file_contains_ascii_w(boot, "File byte limit reached: trace.log") ||
        !file_contains_ascii_w(boot, "File byte limit reached: coop.log") ||
        !has_boot_limit_note(boot) ||
        !file_contains_ascii_w(soil, "late_csv") || !file_contains_ascii_w(boot, "after_limit"))
        bad = 1;
    sr_test_block_anomalies = 1;
    if (!sr_log_init(root) || *sr_log_get_anomalies_dir()) bad = 1;
    sr_test_block_anomalies = 0;
    sr_log_push_ts(SR_LOG_CH_BOOT, 0, "fresh_budget");
    sr_log_shutdown();
    if (!file_contains_ascii_w(boot, "fresh_budget") || !file_contains_ascii_w(boot, "anomalies unavailable")) bad = 1;
    if (!sr_log_init(root) || !*sr_log_get_anomalies_dir()) bad = 1;
    sr_log_shutdown();
    rm_tree_recursive_w(root);
    printf("[unit] session limits and snapshot isolation: %s\n", bad ? "FAILED" : "PASS");
    return bad;
}
