/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _TDM_SFF_H
#define _TDM_SFF_H
#include <linux/types.h>
struct device;
struct tdm_sff;
struct tdm_sff *tdm_sff_create(struct device *dev, void *owner);
int tdm_sff_enable(struct tdm_sff *sff);
void tdm_sff_destroy(struct tdm_sff *sff);
void tdm_sff_rx(struct tdm_sff *sff, const u8 *frame, unsigned int slots);
void tdm_sff_tx(struct tdm_sff *sff, u8 *frame, unsigned int slots);
int tdm_sff_claim(void *owner);
void tdm_sff_release(void *owner);
#endif
