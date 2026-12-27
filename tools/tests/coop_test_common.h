#ifndef COOP_TEST_COMMON_H
#define COOP_TEST_COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "coop_internal.h"

unsigned char *coop_test_map_exe(const char *path, unsigned int *out_img);
int coop_test_setup_image(const char *path, unsigned char **out_base, unsigned int *out_img, Locate *out_L);
int test_coop_diag_ring_and_rules(void);
int test_coop_diag_keep_on_toggle(const char *path);
int test_coop_strict_tp_cave(const unsigned char *p, const unsigned char *site);
int test_coop_phase3_fixes_ut(void);

#endif /* COOP_TEST_COMMON_H */
