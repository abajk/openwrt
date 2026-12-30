// SPDX-License-Identifier: GPL-2.0-only
/* FRITZ!Box 5490 SFF EEPROM access over the DECT PCM mail channel. */
#include <linux/bitmap.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include "tdm_sff.h"

#define SFF_CTL_SLOT 9
#define SFF_RX_MAX 264
#define SFF_TIMEOUT_MS 2500

struct tdm_sff {
	struct i2c_adapter adap;
	void *owner;
	struct mutex transfer_lock;
	struct mutex register_lock;
	spinlock_t lock;
	struct completion response;
	struct completion transmitted;
	bool active;
	bool registered;
	bool contacted;
	unsigned long last_contact;
	unsigned long quarantine_until;
	u16 seq;
	u8 tx[32];
	unsigned int tx_len, tx_pos;
	u8 rx[SFF_RX_MAX];
	unsigned int rx_len;
	u8 addr, offset, length;
	u8 data[128];
	DECLARE_BITMAP(received, 128);
};

/* The transport places each pair of mail bytes low-byte first on PCM. */
void tdm_sff_tx(struct tdm_sff *s, u8 *frame, unsigned int slots)
{
	unsigned long flags;

	if (!s || slots <= SFF_CTL_SLOT || !READ_ONCE(s->active))
		return;
	spin_lock_irqsave(&s->lock, flags);
	if (s->tx_pos < s->tx_len) {
		frame[SFF_CTL_SLOT * 2] = s->tx[s->tx_pos + 1];
		frame[SFF_CTL_SLOT * 2 + 1] = s->tx[s->tx_pos];
		s->tx_pos += 2;
		if (s->tx_pos == s->tx_len)
			complete(&s->transmitted);
	}
	spin_unlock_irqrestore(&s->lock, flags);
}

static void tdm_sff_parse(struct tdm_sff *s)
{
	unsigned int len, total, sum, expected, i, offset, size;
	u8 *p = s->rx;

	while (s->rx_len) {
		if (p[0] != 0xaa) {
			memmove(p, p + 1, --s->rx_len);
			continue;
		}
		if (s->rx_len < 8)
			return;
		len = p[2] | p[3] << 8;
		if (len < 2 || len > 251) {
			memmove(p, p + 1, --s->rx_len);
			continue;
		}
		total = len + 8;
		if (s->rx_len < total)
			return;
		sum = 0;
		for (i = 2; i < total - 2; i++)
			sum += p[i];
		expected = p[total - 2] | p[total - 1] << 8;
		if ((sum & 0xffff) != expected) {
			memmove(p, p + 1, --s->rx_len);
			continue;
		}
		if (p[4] == 0x23 && p[5] == 0x22 && p[6] == 0x02 &&
		    p[7] == 0xff && len >= 5 && p[8] == s->addr) {
			offset = p[9];
			size = p[10];
			if (size == len - 5 && offset >= s->offset &&
			    offset + size <= s->offset + s->length) {
				offset -= s->offset;
				memcpy(s->data + offset, p + 11, size);
				bitmap_set(s->received, offset, size);
				if (bitmap_full(s->received, s->length))
					complete(&s->response);
			}
		}
		s->rx_len -= total;
		memmove(p, p + total, s->rx_len);
	}
}

void tdm_sff_rx(struct tdm_sff *s, const u8 *frame, unsigned int slots)
{
	unsigned long flags;

	if (!s || slots <= SFF_CTL_SLOT || !READ_ONCE(s->active))
		return;
	spin_lock_irqsave(&s->lock, flags);
	if (s->rx_len + 2 <= sizeof(s->rx)) {
		s->rx[s->rx_len++] = frame[SFF_CTL_SLOT * 2 + 1];
		s->rx[s->rx_len++] = frame[SFF_CTL_SLOT * 2];
		tdm_sff_parse(s);
	} else {
		s->rx_len = 0;
	}
	spin_unlock_irqrestore(&s->lock, flags);
}

static int tdm_sff_mail(struct tdm_sff *s, u8 dst, u16 prim,
			const u8 *param, unsigned int param_len)
{
	unsigned int n = 6 + param_len, len = 4 + n + 2, i, sum = 0;
	unsigned long flags;
	u8 *p = s->tx;
	unsigned long ret;

	len = ALIGN(len, 2);
	if (len > sizeof(s->tx))
		return -EINVAL;
	reinit_completion(&s->transmitted);
	spin_lock_irqsave(&s->lock, flags);
	p[0] = (n + 5) / 2; p[1] = 0;
	p[2] = s->seq; p[3] = s->seq >> 8; s->seq++;
	p[4] = 2 + param_len; p[5] = 0;
	p[6] = 0x22; p[7] = dst;
	p[8] = prim; p[9] = prim >> 8;
	if (param_len)
		memcpy(p + 10, param, param_len);
	for (i = 4; i < 4 + n; i++)
		sum += p[i];
	p[4 + n] = sum; p[5 + n] = sum >> 8;
	if ((4 + n + 2) & 1)
		p[6 + n] = 0xff;
	s->tx_pos = 0;
	s->tx_len = len;
	spin_unlock_irqrestore(&s->lock, flags);
	ret = wait_for_completion_timeout(&s->transmitted,
					  msecs_to_jiffies(SFF_TIMEOUT_MS));
	return ret ? 0 : -ETIMEDOUT;
}

static int tdm_sff_xfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num)
{
	struct tdm_sff *s = i2c_get_adapdata(adap);
	u8 req[5];
	unsigned long flags;
	unsigned long wait;
	unsigned long now;
	int ret;

	if (num != 2 || (msgs[0].flags & ~I2C_M_DMA_SAFE) ||
	    msgs[0].len != 1 ||
	    (msgs[1].flags & ~I2C_M_DMA_SAFE) != I2C_M_RD ||
	    msgs[0].addr != msgs[1].addr ||
	    (msgs[0].addr != 0x50 && msgs[0].addr != 0x51) ||
	    !msgs[1].len || msgs[1].len > sizeof(s->data) ||
	    (unsigned int)msgs[0].buf[0] + msgs[1].len > 256)
		return -EOPNOTSUPP;
	ret = mutex_lock_interruptible(&s->transfer_lock);
	if (ret)
		return ret;
	ret = tdm_sff_claim(s->owner);
	if (ret)
		goto unlock;
	/* Replies have no request ID. Drain late replies after a timeout before
	 * accepting another transaction with the same address and offset.
	 */
	now = jiffies;
	if (s->quarantine_until && time_before(now, s->quarantine_until))
		msleep(jiffies_to_msecs(s->quarantine_until - now) + 1);
	s->quarantine_until = 0;
	spin_lock_irqsave(&s->lock, flags);
	s->addr = msgs[0].addr << 1;
	s->offset = msgs[0].buf[0];
	s->length = msgs[1].len;
	s->rx_len = 0;
	s->tx_len = s->tx_pos = 0;
	bitmap_zero(s->received, 128);
	reinit_completion(&s->response);
	WRITE_ONCE(s->active, true);
	spin_unlock_irqrestore(&s->lock, flags);
	if (!s->contacted || time_after(jiffies, s->last_contact + 20 * HZ)) {
		ret = tdm_sff_mail(s, 0x02, 0xf600, NULL, 0);
		if (ret)
			goto finish;
		msleep(100);
		s->contacted = true;
		s->last_contact = jiffies;
	}
	req[0] = 1; req[1] = s->addr; req[2] = s->offset;
	req[3] = s->length; req[4] = 0;
	ret = tdm_sff_mail(s, 0x23, 0xff02, req, sizeof(req));
	if (ret)
		goto finish;
	wait = wait_for_completion_timeout(&s->response,
					   msecs_to_jiffies(SFF_TIMEOUT_MS));
	if (!wait)
		ret = -ETIMEDOUT;
	else {
		spin_lock_irqsave(&s->lock, flags);
		memcpy(msgs[1].buf, s->data, s->length);
		spin_unlock_irqrestore(&s->lock, flags);
		ret = num;
	}
finish:
	spin_lock_irqsave(&s->lock, flags);
	WRITE_ONCE(s->active, false);
	s->tx_len = s->tx_pos = 0;
	spin_unlock_irqrestore(&s->lock, flags);
	if (ret < 0) {
		s->contacted = false;
		s->quarantine_until = jiffies + msecs_to_jiffies(SFF_TIMEOUT_MS);
	}
	tdm_sff_release(s->owner);
unlock:
	mutex_unlock(&s->transfer_lock);
	return ret;
}

static u32 tdm_sff_functionality(struct i2c_adapter *adap)
{
	return I2C_FUNC_I2C;
}
static const struct i2c_algorithm tdm_sff_algo = {
	.master_xfer = tdm_sff_xfer,
	.functionality = tdm_sff_functionality,
};

struct tdm_sff *tdm_sff_create(struct device *dev, void *owner)
{
	struct device_node *np;
	struct tdm_sff *s;

	if (!of_machine_is_compatible("avm,fritz5490") &&
	    !of_machine_is_compatible("avm,fritz5490-micron"))
		return NULL;
	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return ERR_PTR(-ENOMEM);
	s->owner = owner;
	mutex_init(&s->transfer_lock);
	mutex_init(&s->register_lock);
	spin_lock_init(&s->lock);
	init_completion(&s->response);
	init_completion(&s->transmitted);
	strscpy(s->adap.name, "FRITZ!Box 5490 SFF over PCM", sizeof(s->adap.name));
	s->adap.owner = THIS_MODULE;
	s->adap.algo = &tdm_sff_algo;
	s->adap.dev.parent = dev;
	np = of_find_compatible_node(NULL, NULL, "avm,fritz5490-sff-i2c");
	s->adap.dev.of_node = np;
	i2c_set_adapdata(&s->adap, s);
	return s;
}

/* Register only once PCM is running; otherwise SFF probe can exhaust its
 * retries before the DECT firmware and FPGA clocks have been started.
 */
int tdm_sff_enable(struct tdm_sff *s)
{
	int ret = 0;

	if (!s)
		return 0;
	mutex_lock(&s->register_lock);
	if (!s->registered) {
		ret = i2c_add_adapter(&s->adap);
		if (!ret) {
			s->registered = true;
			dev_info(s->adap.dev.parent, "SFF adapter registered as i2c-%d\n",
				 s->adap.nr);
		}
	}
	mutex_unlock(&s->register_lock);
	return ret;
}

void tdm_sff_destroy(struct tdm_sff *s)
{
	if (!s)
		return;
	if (s->registered)
		i2c_del_adapter(&s->adap);
	of_node_put(s->adap.dev.of_node);
}
