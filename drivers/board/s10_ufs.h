/* SPDX-License-Identifier: BSD-2-Clause
 *
 * The Galaxy S10's flash read by this kernel itself (board/s10_ufs.c), as board/ufs.c uses it. There is no write here. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ufshc.h"                      /* struct ufshc_loader: what the loader's page says of the controller */

bool s10_ufs_board(void);
bool s10_ufs_probe(const struct ufshc_loader *loader, bool read);
bool s10_ufs_list_in(void);             /* our list is in the controller, or may be */
int s10_ufs_switch_in(void);
int s10_ufs_switch_out(void);
int s10_ufs_read(uint8_t lun, uint64_t offset, uint8_t *to, uint64_t length);
void s10_ufs_report(void);
void s10_ufs_quiesce(void);
