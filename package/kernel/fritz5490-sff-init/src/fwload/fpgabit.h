/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Xilinx .bit files: find the configuration data behind the file header.
 *
 * The header (public, widely documented layout): a 16-bit big-endian
 * length and that many bytes, then a 16-bit length of 1 and the key 'a';
 * keys 'a' (design name), 'b' (part), 'c' (date) and 'd' (time) each
 * followed by a 16-bit length and a NUL-terminated string; key 'e'
 * followed by a 32-bit big-endian length and the configuration data.
 *
 * Pure function on a memory buffer, so it runs on the box and in host
 * tests. Used for the FRITZ!Box 7490's FPGA (docs/models/7490-DECT-analysis.md).
 */
#ifndef OPENDECTCELL_FPGABIT_H
#define OPENDECTCELL_FPGABIT_H

#include <stddef.h>
#include <stdint.h>

#define FPGABIT_STR_MAX 64u

struct fpgabit_info {
	char design[FPGABIT_STR_MAX];
	char part[FPGABIT_STR_MAX];
	char date[FPGABIT_STR_MAX];
	char time[FPGABIT_STR_MAX];
	const uint8_t *data;	/* into the caller's buffer */
	size_t data_len;
	size_t trailing;	/* bytes after the data (normally 0) */
};

/*
 * Parse buf. Return 0, or -EINVAL if it is not a .bit file or a field
 * runs past the end. Strings longer than FPGABIT_STR_MAX - 1 are cut.
 */
int fpgabit_parse(const uint8_t *buf, size_t len, struct fpgabit_info *out);

#endif
