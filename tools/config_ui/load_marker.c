/* Inert x64 module. SRConfig verifies the unique file path in the live game.
 * No initialization, hooks, engine, file access or network access. */
int _DllMainCRTStartup(void *module, unsigned reason, void *reserved)
{
    (void)module;
    (void)reason;
    (void)reserved;
    return 1;
}
