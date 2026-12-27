/*
 * 240Hz.asi — SnowRunner 240 Hz physics plugin (runtime, memory-only)
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Licensed under the GNU General Public License v3.0 or later (see LICENSE).
 *
 * Scans the game's code with byte patterns instead of using a fixed RVA table.
 * Every pattern must match exactly once; every site is validated before
 * anything is written.
 *
 * Safety:
 *   1. Wait until the game's .text is readable/decrypted (SteamStub).
 *   2. Locate all sites by pattern; one byte of doubt -> write nothing.
 *   3. W^X memory layout: code caves (RX) separated from SharedConsts (RW) and
 *      RuntimeState (RW). Emit code while RW, seal RX + FlushInstructionCache
 *      before patching any target site.
 *   4. Write data sites first, then jmp/call sites.
 *   5. Never touch the file on disk, never recompute the PE checksum.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

#define PLUGIN_VER "2.2.0"

#include "sr_core/sr_common.h"
#include "sr_core/sr_ini.h"
#include "sr_core/sr_pe_scan.h"
#include "sr_core/sr_mem.h"
#include "sr_core/sr_lde.h"
#include "sr_core/sr_cave_reloc.h"
#include "sr_core/sr_patch_txn.h"
#include "sr_core/sr_hot_reload.h"

#include "hz240_cfg_gen.h"
#include "hz240/layout.h"
#include "hz240/config_log.h"
#include "hz240/scanner.h"
#include "hz240/mem_wx.h"
#include "hz240/hooks_runtime.h"
#include "hz240/emit_apply.h"
#include "hz240/patch_txn.h"
#include "hz240/hot_reload.h"
#include "hz240/worker.h"
