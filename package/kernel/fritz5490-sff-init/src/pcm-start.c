// SPDX-License-Identifier: GPL-2.0-only
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "ssc_pcm.h"

int main(void)
{
	static const uint16_t words[15] = {
		0xffff, 0xffff, 0xffff, 0, 0x0350, 0x0350, 0x0350, 0x0350,
		0xffff, 0xffff, 0xfefe, 0xfefe, 0xfefe, 0x5555, 0x0042
	};
	struct ssc_pcm_config cfg = { .slots = 15, .frames_per_block = 32, .n_desc = 16 };
	struct ssc_pcm_info info = { 0 };
	struct ssc_pcm_tx_idle idle = { 0 };
	unsigned int i;
	int fd = open("/dev/tdm-pcm0", O_RDWR);

	if (fd < 0) {
		perror("open PCM");
		return 1;
	}
	if (ioctl(fd, SSC_PCM_IOC_INFO, &info))
		goto fail;
	if (info.step == SSC_PCM_STEP_DMA && info.slots == 15) {
		close(fd);
		return 0;
	}
	if (info.step) {
		fprintf(stderr, "PCM already partially initialized (step %u)\n", info.step);
		close(fd);
		return 1;
	}
	if (ioctl(fd, SSC_PCM_IOC_CONFIG, &cfg))
		goto fail;
	for (i = 0; i < 15; i++) {
		idle.frame[2 * i] = words[i] >> 8;
		idle.frame[2 * i + 1] = words[i];
	}
	if (ioctl(fd, SSC_PCM_IOC_TX_IDLE, &idle))
		goto fail;
	for (i = 1; i <= SSC_PCM_STEP_DMA; i++)
		if (ioctl(fd, SSC_PCM_IOC_STEP, &i))
			goto fail;
	close(fd);
	return 0;
fail:
	perror("initialize PCM");
	close(fd);
	return 1;
}
