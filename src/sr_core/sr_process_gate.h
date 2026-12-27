#ifndef SR_PROCESS_GATE_H
#define SR_PROCESS_GATE_H

#include <stddef.h>
#include <windows.h>

/*
 * Read-only host process gate for proxy loaders.
 *
 * Isolates helper tools (e.g. crash_reporter.exe, resource converters, test harnesses)
 * and renamed non-game binaries without locking to a single game build number or
 * relying on .rsrc version resources. Never writes to disk.
 */
int sr_process_match_game_image(const WCHAR *exe_path, const void *image_base, size_t image_size, int is_mapped_image);

/*
 * Verify that the current host process is SnowRunner.exe with matching core PE64
 * game imports and that self_mod resides in the same directory as the host EXE.
 * On success writes the folded host directory to out_dir (if non-NULL) and returns 1.
 * On failure clears out_dir (if non-NULL and cap > 0) and returns 0.
 */
int sr_process_is_game_host(HMODULE self_mod, WCHAR *out_dir, DWORD cap);

#endif
