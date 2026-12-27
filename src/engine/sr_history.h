#pragma once
#include "sr_log.h"

int sr_history_begin(const WCHAR *folder);
void sr_history_note(HANDLE file);
void sr_history_end(void);
int sr_history_trim(const WCHAR *logs, uint64_t limit, int live, unsigned keep);
