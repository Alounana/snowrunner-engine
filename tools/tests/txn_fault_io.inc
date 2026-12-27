/* Test translation unit only. Count write attempts, excluding protection restores. */
static unsigned int txn_attempt, txn_block_mask, txn_read_mask;

static BOOL txn_test_protect(void *addr, SIZE_T size, DWORD prot, DWORD *old)
{
    if ((txn_block_mask || txn_read_mask) && prot == PAGE_EXECUTE_READWRITE) {
        txn_attempt++;
        if (txn_attempt < 32 && (txn_block_mask & (1u << txn_attempt))) return FALSE;
    }
    return VirtualProtect(addr, size, prot, old);
}

static BOOL txn_test_read(HANDLE proc, const void *addr, void *buf, SIZE_T size, SIZE_T *got)
{
    if (txn_attempt < 32 && (txn_read_mask & (1u << txn_attempt))) return FALSE;
    return ReadProcessMemory(proc, addr, buf, size, got);
}
