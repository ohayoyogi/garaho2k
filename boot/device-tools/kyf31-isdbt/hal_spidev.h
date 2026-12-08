/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KYF31_ISDBT_HAL_SPIDEV_H
#define KYF31_ISDBT_HAL_SPIDEV_H

#include <stdint.h>

int hal_spidev_open(const char *dev, uint32_t hz);
void hal_spidev_close(void);

/* FCI's print_log goes to stderr when this is set. */
extern int fci_verbose;

#endif
