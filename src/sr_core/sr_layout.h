#ifndef SR_LAYOUT_H
#define SR_LAYOUT_H

typedef struct {
    int version, hosted, runtime_missing;
    WCHAR backups[MAX_PATH];
    WCHAR origin[20], entry[32], loader[32];
    WCHAR engine[MAX_PATH], config[MAX_PATH], logs[MAX_PATH], runtime[MAX_PATH];
} SrLayout;

/* self == NULL for the proxy. Resolve before log rotation or INI creation. Failure clears out. */
int sr_layout_resolve(const WCHAR *bin, const WCHAR *self, SrLayout *out);
extern SrLayout sr_live_layout;
int sr_launch_identity(const WCHAR *path, char *proof);
int sr_layout_leaf(WCHAR *path, unsigned cap, const WCHAR *dir, const WCHAR *leaf);
void sr_launch_attempt(const SrLayout *layout);
int sr_loader_failure(const WCHAR *dir, const char *name, unsigned long error);
#endif
