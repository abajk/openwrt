// SPDX-License-Identifier: GPL-2.0-or-later
/* Xilinx .bit header parser; see fpgabit.h for the layout. */
#include "fpgabit.h"

#include <errno.h>
#include <string.h>

static int get16(const uint8_t *buf, size_t len, size_t *pos, uint16_t *v)
{
	if (len - *pos < 2u)
		return -EINVAL;
	*v = (uint16_t)((buf[*pos] << 8) | buf[*pos + 1]);
	*pos += 2;
	return 0;
}

static int get_string(const uint8_t *buf, size_t len, size_t *pos, char *dst)
{
	uint16_t n;
	size_t k;

	if (get16(buf, len, pos, &n) || len - *pos < n)
		return -EINVAL;
	k = n < FPGABIT_STR_MAX ? n : FPGABIT_STR_MAX - 1u;
	memcpy(dst, buf + *pos, k);
	dst[k] = '\0';
	*pos += n;
	return 0;
}

int fpgabit_parse(const uint8_t *buf, size_t len, struct fpgabit_info *out)
{
	size_t pos = 0;
	uint16_t n;

	memset(out, 0, sizeof(*out));
	if (!buf)
		return -EINVAL;
	/* the opening field, then a length of 1 */
	if (get16(buf, len, &pos, &n) || len - pos < n)
		return -EINVAL;
	pos += n;
	if (get16(buf, len, &pos, &n) || n != 1u)
		return -EINVAL;

	for (;;) {
		char *dst;
		uint8_t key;

		if (pos >= len)
			return -EINVAL;
		key = buf[pos++];
		if (key == 'e') {
			uint32_t d;

			if (len - pos < 4u)
				return -EINVAL;
			d = ((uint32_t)buf[pos] << 24) | ((uint32_t)buf[pos + 1] << 16) |
			    ((uint32_t)buf[pos + 2] << 8) | buf[pos + 3];
			pos += 4;
			if (!d || len - pos < d)
				return -EINVAL;
			out->data = buf + pos;
			out->data_len = d;
			out->trailing = len - pos - d;
			return 0;
		}
		switch (key) {
		case 'a': dst = out->design; break;
		case 'b': dst = out->part; break;
		case 'c': dst = out->date; break;
		case 'd': dst = out->time; break;
		default: return -EINVAL;
		}
		if (get_string(buf, len, &pos, dst))
			return -EINVAL;
	}
}
