/* Exercise the actual generated jumps on the resolver thread, before and
 * after publication of the verified System32 handle. No game or network changes. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "candidate_exports.h"

#define DECL(i) extern void sr_cand_thunk_##i(void);
SR_CAND_THUNK_LIST(DECL)
#undef DECL

typedef ULONG(WINAPI *Info)(void *, ULONG *);
typedef ULONG(WINAPI *Addresses)(ULONG, ULONG, void *, void *, ULONG *);
static Info info;
static Addresses addresses;
static int stages, failed;

void cand_test_reenter(HMODULE original)
{
    ULONG a = 0, b = 0;
    SetLastError(0);
    ULONG ra = info(NULL, &a);
    DWORD ea = GetLastError();
    SetLastError(0);
    ULONG rb = addresses(0, 0, NULL, NULL, &b);
    DWORD eb = GetLastError();
    if (!original) {
        if (ra != ERROR_PROC_NOT_FOUND || rb != ERROR_PROC_NOT_FOUND || ea != ra || eb != rb || a || b) failed = 1;
        stages |= 1;
    } else {
        ULONG na = 0, nb = 0;
        Info real_info = (Info)(void *)GetProcAddress(original, "GetAdaptersInfo");
        Addresses real_addresses = (Addresses)(void *)GetProcAddress(original, "GetAdaptersAddresses");
        if (!real_info || !real_addresses || real_info(NULL, &na) != ra ||
            real_addresses(0, 0, NULL, NULL, &nb) != rb || (a > 0) != (na > 0) || (b > 0) != (nb > 0))
            failed = 1;
        stages |= 2;
    }
    printf("[candidate] nested %s: %lu %lu\n", original ? "published" : "unavailable", ra, rb);
}

int main(void)
{
#define BIND(idx, ord, flags, name, leader, error)                                                                     \
    if (name && !strcmp(name, "GetAdaptersInfo")) info = (Info)sr_cand_thunk_##idx;                                    \
    if (name && !strcmp(name, "GetAdaptersAddresses")) addresses = (Addresses)sr_cand_thunk_##idx;
    SR_CAND_EXPORT_LIST(BIND)
#undef BIND
    if (!info || !addresses) return 1;
    ULONG bytes = 0;
    ULONG rc = info(NULL, &bytes);
    if (stages != 3 || failed || (rc != ERROR_NO_DATA && (rc != ERROR_BUFFER_OVERFLOW || !bytes))) return 1;
    puts("[candidate] resolver reentry PASS");
    return 0;
}
