// SPDX-License-Identifier: GPL-2.0-only
/* SPDX-FileCopyrightText: Copyright (c) 2016-2026 NVIDIA CORPORATION & AFFILIATES.
 * All rights reserved.
 */
// Tegra Video Input 5 device common APIs.

#include <linux/errno.h>
#include <linux/freezer.h>
#include <linux/fs.h>
#include <linux/kthread.h>
#include <linux/limits.h>
#include <linux/nvhost.h>
#include <linux/pm_runtime.h>
#include <linux/semaphore.h>
#include <linux/syscalls.h>
#include <media/fusa-capture/capture-vi-channel.h>
#include <media/fusa-capture/capture-vi.h>
#include <media/mc_common.h>
#include <media/tegra-v4l2-camera.h>
#include <media/tegra_camera_platform.h>
#include <soc/tegra/camrtc-capture.h>
#include <trace/events/camera_common.h>

#include "vi5_fops.h"
#include "vi5_formats.h"

#define DEFAULT_FRAMERATE	30
#define BPP_MEM			2
#define VI_CSI_CLK_SCALE	110
#define PG_BITRATE		32
#define SLVSEC_STREAM_MAIN	0U

#define VI_CHANNEL_DEV "/dev/capture-vi-channel"
#define VI_CHAN_PATH_MAX 40

#define CAPTURE_TIMEOUT_MS	2500

static const struct vi_capture_setup default_setup = {
	.channel_flags = 0
	| CAPTURE_CHANNEL_FLAG_VIDEO
	| CAPTURE_CHANNEL_FLAG_RAW
	| CAPTURE_CHANNEL_FLAG_EMBDATA
	| CAPTURE_CHANNEL_FLAG_LINETIMER
	,

	.vi_channel_mask = ~0ULL,
	.vi2_channel_mask = ~0ULL,

	.queue_depth = CAPTURE_MIN_BUFFERS,
	.request_size = sizeof(struct capture_descriptor),
	.mem = 0,  /* fill in later */
};

static const struct capture_descriptor capture_template = {
	.sequence = 0,

	.capture_flags = 0
	| CAPTURE_FLAG_STATUS_REPORT_ENABLE
	| CAPTURE_FLAG_ERROR_REPORT_ENABLE
	,

	.ch_cfg = {
		.pixfmt_enable = 0,		/* no output */
		.match = {
			.stream = 0,		/* one-hot bit encoding */
			.stream_mask = 0x3f,
			.vc = (1u << 0),	/* one-hot bit encoding */
			.vc_mask = 0xffff,
		},
	},
};

static void vi5_init_video_formats(struct tegra_channel *chan)
{
	int i;

	chan->num_video_formats = ARRAY_SIZE(vi5_video_formats);
	for (i = 0; i < chan->num_video_formats; i++)
		chan->video_formats[i] = &vi5_video_formats[i];
}

static int tegra_vi5_g_volatile_ctrl(struct v4l2_ctrl *ctrl)
{
	struct tegra_channel *chan = container_of(ctrl->handler,
				struct tegra_channel, ctrl_handler);
	struct v4l2_subdev *sd = chan->subdev_on_csi;
	struct camera_common_data *s_data =
				to_camera_common_data(sd->dev);
	struct tegracam_ctrl_handler *handler;
	struct tegracam_sensor_data *sensor_data;

	if (!s_data)
		return -EINVAL;
	handler = s_data->tegracam_ctrl_hdl;
	if (!handler)
		return -EINVAL;
	sensor_data = &handler->sensor_data;

	/* TODO: Support reading blobs for multiple devices */
	switch (ctrl->id) {
	case TEGRA_CAMERA_CID_SENSOR_CONFIG: {
		struct sensor_cfg *cfg = &s_data->sensor_props.cfg;

		memcpy(ctrl->p_new.p, cfg, sizeof(struct sensor_cfg));
		break;
	}
	case TEGRA_CAMERA_CID_SENSOR_MODE_BLOB: {
		struct sensor_blob *blob = &sensor_data->mode_blob;

		memcpy(ctrl->p_new.p, blob, sizeof(struct sensor_blob));
		break;
	}
	case TEGRA_CAMERA_CID_SENSOR_CONTROL_BLOB: {
		struct sensor_blob *blob = &sensor_data->ctrls_blob;

		memcpy(ctrl->p_new.p, blob, sizeof(struct sensor_blob));
		break;
	}
	default:
		pr_err("%s: unknown ctrl id.\n", __func__);
		return -EINVAL;
	}

	return 0;
}

static int tegra_vi5_s_ctrl(struct v4l2_ctrl *ctrl)
{
	struct tegra_channel *chan = container_of(ctrl->handler,
				struct tegra_channel, ctrl_handler);
	int err = 0;

	switch (ctrl->id) {
	case TEGRA_CAMERA_CID_WRITE_ISPFORMAT:
		chan->write_ispformat = ctrl->val;
		break;
	case TEGRA_CAMERA_CID_VI_CAPTURE_TIMEOUT:
		chan->capture_timeout_ms = ctrl->val;
		break;
	default:
		dev_err(&chan->video->dev, "%s:Not valid ctrl\n", __func__);
		return -EINVAL;
	}

	return err;
}

static const struct v4l2_ctrl_ops vi5_ctrl_ops = {
	.s_ctrl	= tegra_vi5_s_ctrl,
	.g_volatile_ctrl = tegra_vi5_g_volatile_ctrl,
};

static const struct v4l2_ctrl_config vi5_custom_ctrls[] = {
	{
		.ops = &vi5_ctrl_ops,
		.id = TEGRA_CAMERA_CID_WRITE_ISPFORMAT,
		.name = "Write ISP format",
		.type = V4L2_CTRL_TYPE_INTEGER,
		.def = 1,
		.min = 1,
		.max = 1,
		.step = 1,
	},
	{
		.ops = &vi5_ctrl_ops,
		.id = TEGRA_CAMERA_CID_SENSOR_CONFIG,
		.name = "Sensor configuration",
		.type = V4L2_CTRL_TYPE_U32,
		.flags = V4L2_CTRL_FLAG_READ_ONLY |
			V4L2_CTRL_FLAG_HAS_PAYLOAD |
			V4L2_CTRL_FLAG_VOLATILE,
		.min = 0,
		.max = 0xFFFFFFFF,
		.def = 0,
		.step = 1,
		.dims = { SENSOR_CONFIG_SIZE },
	},
	{
		.ops = &vi5_ctrl_ops,
		.id = TEGRA_CAMERA_CID_SENSOR_MODE_BLOB,
		.name = "Sensor mode I2C packet",
		.type = V4L2_CTRL_TYPE_U32,
		.flags = V4L2_CTRL_FLAG_READ_ONLY |
			V4L2_CTRL_FLAG_HAS_PAYLOAD |
			V4L2_CTRL_FLAG_VOLATILE,
		.min = 0,
		.max = 0xFFFFFFFF,
		.def = 0,
		.step = 1,
		.dims = { SENSOR_MODE_BLOB_SIZE },
	},
	{
		.ops = &vi5_ctrl_ops,
		.id = TEGRA_CAMERA_CID_SENSOR_CONTROL_BLOB,
		.name = "Sensor control I2C packet",
		.type = V4L2_CTRL_TYPE_U32,
		.flags = V4L2_CTRL_FLAG_READ_ONLY |
			V4L2_CTRL_FLAG_HAS_PAYLOAD |
			V4L2_CTRL_FLAG_VOLATILE,
		.min = 0,
		.max = 0xFFFFFFFF,
		.def = 0,
		.step = 1,
		.dims = { SENSOR_CTRL_BLOB_SIZE },
	},
	{
		.ops = &vi5_ctrl_ops,
		.id = TEGRA_CAMERA_CID_VI_CAPTURE_TIMEOUT,
		.name = "Override capture timeout ms",
		.type = V4L2_CTRL_TYPE_INTEGER,
		.def = CAPTURE_TIMEOUT_MS,
		.min = -1,
		.max = 0x7FFFFFFF,
		.step = 1,
	},
};

static int vi5_add_ctrls(struct tegra_channel *chan)
{
	int i;

	/* Add vi5 custom controls */
	for (i = 0; i < ARRAY_SIZE(vi5_custom_ctrls); i++) {
		v4l2_ctrl_new_custom(&chan->ctrl_handler,
			&vi5_custom_ctrls[i], NULL);
		if (chan->ctrl_handler.error) {
			dev_err(chan->vi->dev,
				"Failed to add %s ctrl\n",
				vi5_custom_ctrls[i].name);
			return chan->ctrl_handler.error;
		}
	}

	return 0;
}

/*
 * Find a free VI channel to open. Synchronize vi capture channel sharing
 * with other clients.
 */
static int vi5_channel_open(struct tegra_channel *chan, u32 vi_port)
{
	bool found = false;
	char chanFilePath[VI_CHAN_PATH_MAX];
	int channel = 0;
	struct file *filp = NULL;
	long err = 0;

	while (!found) {
		sprintf(chanFilePath, "%s%u", VI_CHANNEL_DEV, channel);

		filp = filp_open(chanFilePath, O_RDONLY, 0);

		if (IS_ERR(filp)) {
			err = PTR_ERR(filp);
			/* Retry with the next available channel. Opening
			 * a channel number greater than the ones supported
			 * by the platform will trigger a ENODEV from the
			 * VI capture channel driver
			 */
			if (err == -EBUSY) {
				if (check_add_overflow(channel, 1, &channel)) {
					dev_err(chan->vi->dev, "%s:channel overflow\n", __func__);
					return -ENODEV;
				}
			}
			else {
				dev_err(&chan->video->dev,
					"Error opening VI capture channel node %s with err: %ld\n",
					chanFilePath, err);
				return -ENODEV;
			}
		} else
			found = true;
	}

	err = 0;
	chan->vi_channel_id[vi_port] = channel;

	chan->tegra_vi_channel[vi_port] = filp->private_data;

	return err;
}

static int vi5_channel_setup_queue(struct tegra_channel *chan,
	unsigned int *nbuffers)
{
	int ret = 0;

	*nbuffers = clamp(*nbuffers, CAPTURE_MIN_BUFFERS, CAPTURE_MAX_BUFFERS);

	ret = tegra_channel_alloc_buffer_queue(chan, *nbuffers);
	if (ret < 0)
		goto done;

	chan->capture_reqs_enqueued = 0;

done:
	return ret;
}

static struct tegra_csi_channel *find_linked_csi_channel(
	struct tegra_channel *chan)
{
	struct tegra_csi_channel *csi_it;
	struct tegra_csi_channel *csi_chan = NULL;
	int i;

	struct tegra_csi_device *csi = tegra_get_mc_csi();
	if (csi == NULL)
	{
		dev_err(chan->vi->dev, "csi mc not found");
		return NULL;
	}
	/* Find connected csi_channel */
	list_for_each_entry(csi_it, &csi->csi_chans, list) {
		for (i = 0; i < chan->num_subdevs; i++) {
			if (chan->subdev[i] == &csi_it->subdev) {
				csi_chan = csi_it;
				break;
			}
		}
	}
	return csi_chan;
}

static void vi5_channel_release_requests(struct tegra_channel *chan,
	unsigned int vi_port)
{
	struct tegra_vi_channel *vi_chan = chan->tegra_vi_channel[vi_port];

	if (chan->request[vi_port] == NULL)
		return;

	if (!chan->request_dev[vi_port] || !chan->request_size[vi_port]) {
		if (IS_ERR_OR_NULL(vi_chan)) {
			dev_err(&chan->video->dev,
				"capture request release missing DMA metadata on port %u\n",
				vi_port);
			return;
		}

		chan->request_dev[vi_port] = vi_chan->rtcpu_dev;
		chan->request_size[vi_port] =
			chan->capture_queue_depth * sizeof(struct capture_descriptor);
	}

	if (!IS_ERR_OR_NULL(vi_chan))
		vi_chan->capture_data->requests.va = NULL;

	dma_free_coherent(chan->request_dev[vi_port],
		chan->request_size[vi_port], chan->request[vi_port],
		chan->request_iova[vi_port]);
	chan->request[vi_port] = NULL;
	chan->request_iova[vi_port] = 0;
	chan->request_dev[vi_port] = NULL;
	chan->request_size[vi_port] = 0;
}

static long vi5_channel_release(struct tegra_channel *chan, unsigned int vi_port)
{
	long err;

	if (IS_ERR_OR_NULL(chan->tegra_vi_channel[vi_port]))
		return 0;

	err = vi_capture_release(chan->tegra_vi_channel[vi_port],
		CAPTURE_CHANNEL_RESET_FLAG_IMMEDIATE);
	if (err)
		dev_err(&chan->video->dev, "vi capture release failed\n");

	return err;
}

static void vi5_channel_close(struct tegra_channel *chan, unsigned int vi_port)
{
	if (IS_ERR_OR_NULL(chan->tegra_vi_channel[vi_port])) {
		chan->tegra_vi_channel[vi_port] = NULL;
		return;
	}

	vi_channel_close_ex(chan->vi_channel_id[vi_port],
			    chan->tegra_vi_channel[vi_port]);
	chan->tegra_vi_channel[vi_port] = NULL;
}

static int tegra_channel_capture_setup(struct tegra_channel *chan, unsigned int vi_port)
{
	struct vi_capture_setup setup = default_setup;
	long err;

	setup.queue_depth = chan->capture_queue_depth;

	trace_tegra_channel_capture_setup(chan, 0);

	if (chan->request[vi_port] != NULL) {
		dev_warn(chan->vi->dev,
			"stale capture request found before setup, releasing it\n");
		vi5_channel_release_requests(chan, vi_port);
	}

	chan->request[vi_port] = dma_alloc_coherent(chan->tegra_vi_channel[vi_port]->rtcpu_dev,
					setup.queue_depth * setup.request_size,
					&setup.iova, GFP_KERNEL);
	chan->request_iova[vi_port] = setup.iova;
	chan->request_dev[vi_port] = chan->tegra_vi_channel[vi_port]->rtcpu_dev;
	chan->request_size[vi_port] = setup.queue_depth * setup.request_size;

	if (chan->request[vi_port] == NULL) {
		dev_err(chan->vi->dev, "dma_alloc_coherent failed\n");
		chan->request_iova[vi_port] = 0;
		chan->request_dev[vi_port] = NULL;
		chan->request_size[vi_port] = 0;
		return -ENOMEM;
	}

	chan->tegra_vi_channel[vi_port]->capture_data->requests.va = chan->request[vi_port];

	if (chan->is_slvsec) {
		setup.channel_flags |= CAPTURE_CHANNEL_FLAG_SLVSEC;
		setup.slvsec_stream_main = SLVSEC_STREAM_MAIN;
		setup.slvsec_stream_sub = SLVSEC_STREAM_DISABLED;
	}

	/* Set the NVCSI PixelParser index (Stream ID) and VC ID*/
	setup.csi_stream_id = chan->port[vi_port];
	setup.virtual_channel_id = chan->virtual_channel;

	/*print csi_stream_id and virtual_channel_id */
	dev_dbg(chan->vi->dev, "step %d  csi_stream_id = %d, virtual_channel_id = %d\n", vi_port ,setup.csi_stream_id, setup.virtual_channel_id);

	/* Set CSI port info */
	if (chan->pg_mode) {
		setup.csi_port = NVCSI_PORT_UNSPECIFIED;
	} else {
		struct tegra_csi_channel *csi_chan = find_linked_csi_channel(chan);

		if (csi_chan == NULL)
		{
			dev_err(chan->vi->dev, "csi_chan not found");
			vi5_channel_release_requests(chan, vi_port);
			return -EINVAL;
		}

		setup.csi_port = csi_chan->ports[vi_port].csi_port;
	}

	if (chan->fmtinfo->fourcc == V4L2_PIX_FMT_NV16)
		setup.channel_flags |= CAPTURE_CHANNEL_FLAG_SEMI_PLANAR;

	err = vi_capture_setup(chan->tegra_vi_channel[vi_port], &setup);
	if (err) {
		dev_err(chan->vi->dev, "vi capture setup failed\n");
		vi5_channel_release_requests(chan, vi_port);
		return err;
	}

	return 0;
}

static int vi5_setup_surface(struct tegra_channel *chan,
	struct tegra_channel_buffer *buf, unsigned int descr_index, unsigned int vi_port)
{
	dma_addr_t offset = 0;
	u32 height = chan->format.height;
	u32 width = chan->format.width;
	u32 format = chan->fmtinfo->img_fmt;
	u32 bpl = chan->format.bytesperline;
	u32 data_type = chan->fmtinfo->img_dt;
	u32 nvcsi_stream = chan->port[vi_port];
	unsigned int range = 0;
	struct capture_descriptor_memoryinfo *desc_memoryinfo =
		&chan->tegra_vi_channel[vi_port]->
		capture_data->requests_memoryinfo[descr_index];
	struct capture_descriptor *desc = &chan->request[vi_port][descr_index];

	if (check_add_overflow(buf->addr, (dma_addr_t)chan->buffer_offset[vi_port], &offset)) {
		dev_err(chan->vi->dev, "%s:Buf addr overflow\n", __func__);
		return -EOVERFLOW;
	}

	if (chan->valid_ports > NVCSI_STREAM_1) {
		height = chan->gang_height;
		width = chan->gang_width;

		if (vi_port > 1) {
			dev_err(chan->vi->dev, "%s: Invalid VI port number\n", __func__);
			return -EINVAL;
		}

		if (check_add_overflow(buf->addr, (dma_addr_t)chan->buffer_offset[1 - vi_port],
							   &offset)) {
			dev_err(chan->vi->dev, "%s: Buf addr overflow\n", __func__);
			return -EOVERFLOW;
		}
	}

	memcpy(desc, &capture_template, sizeof(capture_template));
	memset(desc_memoryinfo, 0, sizeof(*desc_memoryinfo));

	desc->sequence = chan->capture_descr_sequence;
	desc->ch_cfg.match.stream = (1u << nvcsi_stream); /* one-hot bit encoding */
	desc->ch_cfg.match.vc = (1u << chan->virtual_channel); /* one-hot bit encoding */
	desc->ch_cfg.frame.frame_x = width;
	desc->ch_cfg.frame.frame_y = height;
	desc->ch_cfg.match.datatype = data_type;
	desc->ch_cfg.match.datatype_mask = 0x3f;
	desc->ch_cfg.pixfmt_enable = 1;
	desc->ch_cfg.pixfmt.format = format;

	desc_memoryinfo->surface[0].base_address = offset;
	desc_memoryinfo->surface[0].size = chan->format.bytesperline * height;
	desc->ch_cfg.atomp.surface_stride[0] = bpl;
	if (chan->fmtinfo->fourcc == V4L2_PIX_FMT_NV16) {
		desc_memoryinfo->surface[1].base_address = offset + chan->format.sizeimage / 2;
		desc_memoryinfo->surface[1].size = chan->format.bytesperline * height;
		desc->ch_cfg.atomp.surface_stride[1] = bpl;
	}

	if (chan->embedded_data_height > 0) {
		void *emb_buf_addr = NULL;
		dma_addr_t emb_buf = 0;

		desc->ch_cfg.embdata_enable = 1;
		desc->ch_cfg.frame.embed_x = chan->embedded_data_width * BPP_MEM;
		desc->ch_cfg.frame.embed_y = chan->embedded_data_height;

		if (chan->emb_buf_addr && chan->emb_buf_stride &&
		    descr_index < chan->capture_queue_depth) {
			emb_buf_addr = (u8 *)chan->emb_buf_addr +
				(descr_index * chan->emb_buf_stride);
			emb_buf = chan->emb_buf +
				(descr_index * chan->emb_buf_stride);

			if (vi_port == 0)
				memset(emb_buf_addr, 0, chan->emb_buf_stride);
		} else {
			dev_err_ratelimited(chan->vi->dev,
				"invalid embedded data buffer: addr=%p iova=%pad stride=%u index=%u depth=%u\n",
				chan->emb_buf_addr, &chan->emb_buf,
				chan->emb_buf_stride, descr_index,
				chan->capture_queue_depth);
			desc->ch_cfg.embdata_enable = 0;
		}

		if (desc->ch_cfg.embdata_enable) {
			desc_memoryinfo->surface[VI_ATOMP_SURFACE_EMBEDDED].base_address
				= emb_buf;
			desc_memoryinfo->surface[VI_ATOMP_SURFACE_EMBEDDED].size
				= desc->ch_cfg.frame.embed_x * desc->ch_cfg.frame.embed_y;

			desc->ch_cfg.atomp.surface_stride[VI_ATOMP_SURFACE_EMBEDDED]
				= chan->embedded_data_width * BPP_MEM;
		}
	}
	//capture sequence should increment for each vi channel
	if (check_sub_overflow(chan->valid_ports, vi_port, &range)) {
		dev_err(chan->vi->dev, "%s:Chan valid ports overflow\n", __func__);
		return -EOVERFLOW;
	}
	if (range == 1)
		chan->capture_descr_sequence += 1;

	return 0;
}

static void vi5_release_metadata_buffer(struct tegra_channel *chan,
	struct vb2_v4l2_buffer *vbuf, unsigned int descr_index)
{
	struct vb2_buffer *evb = NULL;
	struct vb2_v4l2_buffer *evbuf;
	void* frm_buffer;
	void *emb_buf_addr;
	u32 copy_size;
	u32 payload_size;

	spin_lock(&chan->embedded.spin_lock);
	if (0 < chan->embedded.num_buffers) {
		evb = chan->embedded.buffers[chan->embedded.tail];
		chan->embedded.buffers[chan->embedded.tail] = NULL;
		chan->embedded.tail++;
		if (chan->embedded.tail > 15)
			chan->embedded.tail = chan->embedded.tail - 16;
		chan->embedded.num_buffers--;
	}
	spin_unlock(&chan->embedded.spin_lock);

	if (!evb)
		return;

	frm_buffer = vb2_plane_vaddr(evb, 0);
	if (!frm_buffer) {
		vb2_buffer_done(evb, VB2_BUF_STATE_ERROR);
		return;
	}

	if (chan->embedded.dataformat == V4L2_META_FMT_D4XX) {
		copy_size = TEGRA_METADATA_D4XX_BUFFER_SIZE;
		payload_size = TEGRA_METADATA_D4XX_PAYLOAD_SIZE;
	} else {
		copy_size = TEGRA_METADATA_G300_BUFFER_SIZE;
		payload_size = TEGRA_METADATA_G300_BUFFER_SIZE;
	}

	if (!chan->emb_buf_addr || chan->emb_buf_stride < copy_size ||
	    descr_index >= chan->capture_queue_depth) {
		vb2_buffer_done(evb, VB2_BUF_STATE_ERROR);
		return;
	}

	emb_buf_addr = (u8 *)chan->emb_buf_addr +
		(descr_index * chan->emb_buf_stride);

	memcpy(frm_buffer, emb_buf_addr, copy_size);
	evbuf = to_vb2_v4l2_buffer(evb);
	evbuf->sequence = vbuf->sequence;
	vb2_set_plane_payload(evb, 0, payload_size);
	evb->timestamp = vbuf->vb2_buf.timestamp;
	vb2_buffer_done(evb, VB2_BUF_STATE_DONE);
}

static void vi5_release_buffer(struct tegra_channel *chan,
	struct tegra_channel_buffer *buf)
{
	struct vb2_v4l2_buffer *vbuf = &buf->buf;

	if (check_add_overflow(chan->sequence, 1U, &chan->sequence)) {
		dev_err(chan->vi->dev, "%s:chan sequence overflow\n", __func__);
		return;
	}

	vbuf->sequence = chan->sequence;
	vbuf->field = V4L2_FIELD_NONE;
	vb2_set_plane_payload(&vbuf->vb2_buf, 0, chan->format.sizeimage);

	if (chan->embedded_data_height == 1 && buf->vb2_state == VB2_BUF_STATE_DONE)
		vi5_release_metadata_buffer(chan, vbuf,
			buf->capture_descr_index[0]);

	vb2_buffer_done(&vbuf->vb2_buf, buf->vb2_state);
}

static void vi5_requeue_capture_buffer(struct tegra_channel *chan,
	struct tegra_channel_buffer *buf)
{
	spin_lock(&chan->start_lock);
	list_add_tail(&buf->queue, &chan->capture);
	spin_unlock(&chan->start_lock);
}

static void vi5_capture_enqueue(struct tegra_channel *chan,
	struct tegra_channel_buffer *buf)
{
	int err = 0;
	unsigned int vi_port;
	unsigned long flags;
	unsigned int requests_sent = 0;
	struct tegra_mc_vi *vi = chan->vi;
	struct vi_capture_req request[2] = {{
		.buffer_index = 0,
	}, {
		.buffer_index = 0,
	}};

	for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
		if (IS_ERR_OR_NULL(chan->tegra_vi_channel[vi_port]) ||
		    !chan->request[vi_port]) {
			dev_err(vi->dev,
				"uncorr_err: capture enqueue on closed VI channel %u\n",
				vi_port);
			err = -ENODEV;
			goto uncorr_err;
		}

		if (chan->capture_descr_index >= chan->capture_queue_depth) {
			dev_err(vi->dev,
				"uncorr_err: invalid capture descriptor index %u depth %u\n",
				chan->capture_descr_index, chan->capture_queue_depth);
			err = -EINVAL;
			goto uncorr_err;
		}

		err = vi5_setup_surface(chan, buf, chan->capture_descr_index, vi_port);
		if (err)
			goto uncorr_err;

		request[vi_port].buffer_index = chan->capture_descr_index;

		err = vi_capture_request(chan->tegra_vi_channel[vi_port], &request[vi_port]);

		if (err) {
			dev_err(vi->dev, "uncorr_err: request dispatch err %d\n", err);
			goto uncorr_err;
		}

		spin_lock_irqsave(&chan->capture_state_lock, flags);
		if (chan->capture_state != CAPTURE_ERROR) {
			chan->capture_state = CAPTURE_GOOD;
			chan->capture_timeout_recover = false;
			chan->capture_reqs_enqueued += 1;
		}
		spin_unlock_irqrestore(&chan->capture_state_lock, flags);
		buf->capture_descr_index[vi_port] = chan->capture_descr_index;
		requests_sent++;
	}
	chan->capture_descr_index = ((chan->capture_descr_index + 1)
					% (chan->capture_queue_depth));

	spin_lock(&chan->dequeue_lock);
	list_add_tail(&buf->queue, &chan->dequeue);
	spin_unlock(&chan->dequeue_lock);

	wake_up_interruptible(&chan->dequeue_wait);

	return;

uncorr_err:
	spin_lock_irqsave(&chan->capture_state_lock, flags);
	chan->capture_state = CAPTURE_ERROR;
	chan->capture_timeout_recover = false;
	spin_unlock_irqrestore(&chan->capture_state_lock, flags);
	buf->vb2_state = VB2_BUF_STATE_ERROR;
	if (requests_sent > 0) {
		spin_lock(&chan->dequeue_lock);
		list_add_tail(&buf->queue, &chan->dequeue);
		spin_unlock(&chan->dequeue_lock);
		wake_up_interruptible(&chan->dequeue_wait);
	} else {
		vi5_release_buffer(chan, buf);
	}
}

static void vi5_capture_dequeue(struct tegra_channel *chan,
	struct tegra_channel_buffer *buf)
{
	int err = 0;
	bool frame_err = false;
	int vi_port = 0;
	int gang_prev_frame_id = 0;
	unsigned long flags;
	struct tegra_mc_vi *vi = chan->vi;
	struct vb2_v4l2_buffer *vb = &buf->buf;
	int timeout_ms = CAPTURE_TIMEOUT_MS;
	struct timespec64 ts;
	struct capture_descriptor *descr = NULL;

	for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
		if (IS_ERR_OR_NULL(chan->tegra_vi_channel[vi_port]) ||
		    !chan->request[vi_port]) {
			dev_err(vi->dev,
				"uncorr_err: capture dequeue on closed VI channel %u\n",
				vi_port);
			goto uncorr_err;
		}

		if (buf->capture_descr_index[vi_port] >= chan->capture_queue_depth) {
			dev_err(vi->dev,
				"uncorr_err: invalid dequeue descriptor index %u depth %u\n",
				buf->capture_descr_index[vi_port],
				chan->capture_queue_depth);
			goto uncorr_err;
		}

		descr = &chan->request[vi_port][buf->capture_descr_index[vi_port]];

		if (buf->vb2_state != VB2_BUF_STATE_ACTIVE)
			goto rel_buf;

		/* Dequeue a frame and check its capture status */
		timeout_ms = chan->capture_timeout_ms;
		err = vi_capture_status(chan->tegra_vi_channel[vi_port], timeout_ms);
		if (err) {
			if (err == -ETIMEDOUT) {
				if (timeout_ms < 0) {
					spin_lock_irqsave(&chan->capture_state_lock, flags);
					chan->capture_state = CAPTURE_ERROR_TIMEOUT;
					chan->capture_timeout_recover = false;
					spin_unlock_irqrestore(&chan->capture_state_lock, flags);
					buf->vb2_state = VB2_BUF_STATE_ERROR;
					goto rel_buf;
				} else {
					dev_err(vi->dev,
						"uncorr_err: request timed out after %d ms\n",
						timeout_ms);
				}
			} else {
				dev_err(vi->dev, "uncorr_err: request err %d\n", err);
			}
			goto uncorr_err;
		} else if (descr->status.status != CAPTURE_STATUS_SUCCESS) {
			if ((descr->status.flags
					& CAPTURE_STATUS_FLAG_CHANNEL_IN_ERROR) != 0) {
				chan->queue_error = true;
				dev_err(vi->dev, "uncorr_err: flags %d, err_data %d\n",
					descr->status.flags, descr->status.err_data);
			} else {
				dev_warn(vi->dev,
					"corr_err: discarding frame %d, flags: %d, "
					"err_data %d, vc: %d\n",
					descr->status.frame_id, descr->status.flags,
					descr->status.err_data, chan->virtual_channel);

				/* G335Lg: err_data 131072 (20000h) | 64 (40h) | 4194400 (400060h) |262144(40000) | 256 (100h)leading to channel
				* timeout. This happens when first frame is corrupted - no md
				* and less lines than requested. Channel reset time is 6ms */
				if (descr->status.err_data & 0x460160) {
					goto uncorr_err;
				}
				frame_err = true;
			}
		} else if (!vi_port) {
			gang_prev_frame_id = descr->status.frame_id;
		} else if (descr->status.frame_id != gang_prev_frame_id) {
			dev_err(vi->dev, "frame_id out of sync: ch2 %d vs ch1 %d\n",
					gang_prev_frame_id, descr->status.frame_id);
			goto uncorr_err;
		}

		spin_lock_irqsave(&chan->capture_state_lock, flags);
		if (chan->capture_state != CAPTURE_ERROR) {
			chan->capture_reqs_enqueued -= 1;
			chan->capture_state = CAPTURE_GOOD;
			chan->capture_timeout_recover = false;
		}
		spin_unlock_irqrestore(&chan->capture_state_lock, flags);
	}

	wake_up_interruptible(&chan->start_wait);
	/* Read SOF from capture descriptor */
	ts = ns_to_timespec64((s64)descr->status.sof_timestamp);
	trace_tegra_channel_capture_frame("sof", &ts);
	vb->vb2_buf.timestamp = descr->status.sof_timestamp;

	if (frame_err)
		buf->vb2_state = VB2_BUF_STATE_ERROR;
	else
		buf->vb2_state = VB2_BUF_STATE_DONE;
	/* Read EOF from capture descriptor */
	ts = ns_to_timespec64((s64)descr->status.eof_timestamp);
	trace_tegra_channel_capture_frame("eof", &ts);

	goto rel_buf;

uncorr_err:
	spin_lock_irqsave(&chan->capture_state_lock, flags);
	chan->capture_state = CAPTURE_ERROR;
	chan->capture_timeout_recover = (err == -ETIMEDOUT);
	if (err == -ETIMEDOUT) {
		spin_unlock_irqrestore(&chan->capture_state_lock, flags);
		vi5_requeue_capture_buffer(chan, buf);
		return;
	} else {
		buf->vb2_state = VB2_BUF_STATE_ERROR;
	}
	spin_unlock_irqrestore(&chan->capture_state_lock, flags);

rel_buf:
	vi5_release_buffer(chan, buf);
}

static void vi5_unit_get_device_handle(struct platform_device *pdev,
			uint32_t csi_stream_id, struct device **dev);

static int vi5_channel_error_recover(struct tegra_channel *chan,
	bool queue_error)
{
	int err = 0;
	int first_err = 0;
	unsigned int vi_port = 0;
	unsigned long flags = 0;
	bool timeout_recover;
	struct tegra_channel_buffer *buf;
	struct tegra_mc_vi *vi = chan->vi;
	struct v4l2_subdev *csi_subdev;

	spin_lock_irqsave(&chan->capture_state_lock, flags);
	timeout_recover = chan->capture_timeout_recover;
	spin_unlock_irqrestore(&chan->capture_state_lock, flags);

	down_write(&chan->reset_lock);

	/* stop vi channel */
	for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
		err = vi5_channel_release(chan, vi_port);
		if (err && !first_err)
			first_err = err;

		vi5_channel_release_requests(chan, vi_port);

		/* Release emd data buffers */
		/*
		if (chan->emb_buf_size > 0) {
			struct device *vi_unit_dev;

			vi5_unit_get_device_handle(chan->vi->ndev, chan->port[0], &vi_unit_dev);
			dma_free_coherent(vi_unit_dev, chan->emb_buf_size,
				chan->emb_buf_addr, chan->emb_buf);
				chan->emb_buf_size = 0;
		}
		*/
		vi5_channel_close(chan, vi_port);
	}
	if (first_err) {
		err = first_err;
		goto done;
	}

	/* keep timeout recovery buffers queued for capture after VI reset */
	if (!timeout_recover) {
		while (!list_empty(&chan->capture)) {
			buf = dequeue_buffer(chan, false);
			if (!buf)
				break;
			vb2_buffer_done(&buf->buf.vb2_buf, VB2_BUF_STATE_ERROR);
		}
	}
	while (!list_empty(&chan->dequeue)) {
		buf = dequeue_dequeue_buffer(chan);
		if (!buf)
			break;
		if (timeout_recover) {
			vi5_requeue_capture_buffer(chan, buf);
			continue;
		}
		buf->vb2_state = VB2_BUF_STATE_ERROR;
		vi5_release_buffer(chan, buf);
	}

	/* report queue error to application */
	if (queue_error)
		vb2_queue_error(&chan->queue);

	if (first_err) {
		err = first_err;
		goto done;
	}

	/* reset nvcsi stream */
	csi_subdev = tegra_channel_find_linked_csi_subdev(chan);
	if (!csi_subdev) {
		dev_err(vi->dev, "unable to find linked csi subdev\n");
		err = -1;
		goto done;
	}

#if 0 /* disable for Canonical kernel */
	v4l2_subdev_call(csi_subdev, core, sync,
		V4L2_SYNC_EVENT_SUBDEV_ERROR_RECOVER);
#endif

	/* restart vi channel */
	for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
		err = vi5_channel_open(chan, vi_port);
		if (IS_ERR(chan->tegra_vi_channel[vi_port])) {
			err = PTR_ERR(chan->tegra_vi_channel[vi_port]);
			goto restart_failed;
		}
		err = tegra_channel_capture_setup(chan, vi_port);
		if (err < 0)
			goto restart_failed;
	}

	chan->sequence = 0;
	tegra_channel_init_ring_buffer(chan);

	chan->capture_reqs_enqueued = 0;

	/* clear capture channel error state */
	spin_lock_irqsave(&chan->capture_state_lock, flags);
	chan->capture_state = CAPTURE_IDLE;
	chan->capture_timeout_recover = false;
	spin_unlock_irqrestore(&chan->capture_state_lock, flags);
	wake_up_interruptible(&chan->start_wait);

done:
	if (err && timeout_recover) {
		tegra_channel_queued_buf_done(chan, VB2_BUF_STATE_ERROR, false);

		spin_lock_irqsave(&chan->capture_state_lock, flags);
		chan->capture_timeout_recover = false;
		spin_unlock_irqrestore(&chan->capture_state_lock, flags);

		vb2_queue_error(&chan->queue);
	}

	up_write(&chan->reset_lock);
	return err;

restart_failed:
	for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
		vi5_channel_release(chan, vi_port);
		vi5_channel_release_requests(chan, vi_port);
		vi5_channel_close(chan, vi_port);
	}
	goto done;
}

static bool vi5_capture_enqueue_ready(struct tegra_channel *chan)
{
	unsigned long flags;
	bool ready;

	spin_lock_irqsave(&chan->capture_state_lock, flags);
	ready = (chan->capture_state != CAPTURE_ERROR) &&
		(chan->capture_reqs_enqueued <
			(chan->capture_queue_depth * chan->valid_ports));
	spin_unlock_irqrestore(&chan->capture_state_lock, flags);

	return ready;
}

static int tegra_channel_kthread_capture_enqueue(void *data)
{
	struct tegra_channel *chan = data;
	struct tegra_channel_buffer *buf;

	set_freezable();

	while (1) {
		try_to_freeze();

		wait_event_interruptible(chan->start_wait,
			(kthread_should_stop() ||
			 (!list_empty(&chan->capture) &&
			  vi5_capture_enqueue_ready(chan))));

		while (!(kthread_should_stop() || list_empty(&chan->capture))) {
			if (!vi5_capture_enqueue_ready(chan))
				break;

			buf = dequeue_buffer(chan, false);
			if (!buf)
				break;

			buf->vb2_state = VB2_BUF_STATE_ACTIVE;

			vi5_capture_enqueue(chan, buf);
		}

		if (kthread_should_stop())
			break;
	}

	return 0;
}

static enum channel_capture_state get_capture_state(
		struct tegra_channel *chan)
{
	enum channel_capture_state capture_state;
	unsigned long flags;

	spin_lock_irqsave(&chan->capture_state_lock, flags);
	capture_state = chan->capture_state;
	spin_unlock_irqrestore(&chan->capture_state_lock, flags);
	return capture_state;
}

static int tegra_channel_kthread_capture_dequeue(void *data)
{
	int err = 0;
	unsigned long flags;
	struct tegra_channel *chan = data;
	struct tegra_channel_buffer *buf;

	set_freezable();
	allow_signal(SIGINT);

	while (1) {
		try_to_freeze();

		wait_event_interruptible(chan->dequeue_wait,
			(kthread_should_stop()
				|| !list_empty(&chan->dequeue)
				|| (get_capture_state(chan) == CAPTURE_ERROR)));

		while (!(kthread_should_stop() || list_empty(&chan->dequeue)
				|| (get_capture_state(chan) == CAPTURE_ERROR))) {

			buf = dequeue_dequeue_buffer(chan);
			if (!buf)
				break;

			vi5_capture_dequeue(chan, buf);
		}

		spin_lock_irqsave(&chan->capture_state_lock, flags);
		if (chan->capture_state == CAPTURE_ERROR_TIMEOUT) {
			spin_unlock_irqrestore(&chan->capture_state_lock,
				flags);
			vb2_queue_error(&chan->queue);
			wait_event(chan->dequeue_wait, kthread_should_stop());
			break;
		}

		if (chan->capture_state == CAPTURE_ERROR) {
			spin_unlock_irqrestore(&chan->capture_state_lock,
				flags);
			err = tegra_channel_error_recover(chan, false);
			if (err) {
				dev_err(chan->vi->dev,
					"fatal: error recovery failed\n");
				vb2_queue_error(&chan->queue);
				wait_event(chan->dequeue_wait, kthread_should_stop());
				break;
			}
		} else
			spin_unlock_irqrestore(&chan->capture_state_lock,
				flags);
		if (kthread_should_stop())
			break;
	}

	return 0;
}

static int vi5_channel_start_kthreads(struct tegra_channel *chan)
{
	int err = 0;

	/* Start the kthread for capture enqueue */
	if (chan->kthread_capture_start) {
		dev_err(chan->vi->dev, "enqueue kthread already initialized\n");
		err = -1;
		goto done;
	}
	chan->kthread_capture_start = kthread_run(
		tegra_channel_kthread_capture_enqueue, chan, chan->video->name);
	if (IS_ERR(chan->kthread_capture_start)) {
		dev_err(&chan->video->dev,
			"failed to run kthread for capture enqueue\n");
		err = PTR_ERR(chan->kthread_capture_start);
		chan->kthread_capture_start = NULL;
		goto done;
	}

	/* Start the kthread for capture dequeue */
	if (chan->kthread_capture_dequeue) {
		dev_err(chan->vi->dev, "dequeue kthread already initialized\n");
		err = -1;
		goto done;
	}
	chan->kthread_capture_dequeue = kthread_run(
		tegra_channel_kthread_capture_dequeue, chan, chan->video->name);
	if (IS_ERR(chan->kthread_capture_dequeue)) {
		dev_err(&chan->video->dev,
			"failed to run kthread for capture dequeue\n");
		err = PTR_ERR(chan->kthread_capture_dequeue);
		chan->kthread_capture_dequeue = NULL;
		kthread_stop(chan->kthread_capture_start);
		chan->kthread_capture_start = NULL;
		goto done;
	}

done:
	return err;
}

static void vi5_channel_stop_kthreads(struct tegra_channel *chan)
{
	struct task_struct *task;

	mutex_lock(&chan->stop_kthread_lock);

	/* Stop the kthread for capture enqueue */
	task = chan->kthread_capture_start;
	if (!IS_ERR_OR_NULL(task) && task != current)
		kthread_stop(task);
	chan->kthread_capture_start = NULL;

	/* Stop the kthread for capture dequeue */
	task = chan->kthread_capture_dequeue;
	if (!IS_ERR_OR_NULL(task) && task != current)
		kthread_stop(task);
	chan->kthread_capture_dequeue = NULL;

	mutex_unlock(&chan->stop_kthread_lock);
}

static void vi5_unit_get_device_handle(struct platform_device *pdev,
		uint32_t csi_stream_id, struct device **dev)
{
	if (dev)
		*dev = vi_csi_stream_to_nvhost_device(pdev, csi_stream_id);
	else
		dev_err(&pdev->dev, "dev pointer is NULL\n");
}

static int vi5_channel_start_streaming(struct vb2_queue *vq, u32 count)
{
	struct tegra_channel *chan = vb2_get_drv_priv(vq);
	/* WAR: With newer version pipe init has some race condition */
	/* TODO: resolve this issue to block userspace not to cleanup media */
	int ret = 0;
	int vi_port = 0;
	unsigned long flags;
	struct v4l2_subdev *sd;
	struct device_node *node;
	struct sensor_mode_properties *sensor_mode;
	struct camera_common_data *s_data;
	unsigned int emb_buf_size = 0;
	unsigned int emb_buf_stride = 0;
	unsigned int emb_frame_size = 0;

	/* Skip in bypass mode */
	if (!chan->bypass) {
		for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
			int err = vi5_channel_open(chan, vi_port);

			if (err)
				goto err_open_ex;

			spin_lock_irqsave(&chan->capture_state_lock, flags);
			chan->capture_state = CAPTURE_IDLE;
			chan->capture_timeout_recover = false;
			spin_unlock_irqrestore(&chan->capture_state_lock, flags);

			if (!chan->pg_mode) {
				sd = chan->subdev_on_csi;
				node = sd->dev->of_node;
				s_data = to_camera_common_data(sd->dev);

				/* get sensor properties from DT */
				if (s_data != NULL && node != NULL) {
					int idx = s_data->mode_prop_idx;

					emb_buf_size = 0;
					emb_buf_stride = 0;
					emb_frame_size = 0;
					if (idx < s_data->sensor_props.\
								num_modes) {
						sensor_mode =
							&s_data->sensor_props.\
							sensor_modes[idx];

						chan->embedded_data_width =
							sensor_mode->\
							image_properties.width;
						chan->embedded_data_height =
							sensor_mode->\
							 image_properties.\
						      embedded_metadata_height;
						/* Use one embedded metadata slot per capture descriptor. */
						if (check_mul_overflow(chan->embedded_data_width,
						    chan->embedded_data_height, &emb_frame_size) ||
						    check_mul_overflow(emb_frame_size, BPP_MEM,
						    &emb_frame_size) ||
						    emb_frame_size > UINT_MAX - (PAGE_SIZE - 1)) {
							ret = -EOVERFLOW;
							goto err_setup;
						}
						emb_buf_stride = round_up(emb_frame_size, PAGE_SIZE);
						if (emb_buf_stride) {
							if (!chan->capture_queue_depth) {
								ret = -EINVAL;
								goto err_setup;
							}
							if (emb_buf_stride >
							    UINT_MAX / chan->capture_queue_depth) {
								ret = -EOVERFLOW;
								goto err_setup;
							}
						}
						emb_buf_size = emb_buf_stride *
							chan->capture_queue_depth;
					}
				}
				/* Allocate buffer for Embedded Data if need to*/
				if (emb_buf_size > chan->emb_buf_size ||
					(emb_buf_size &&
					 emb_buf_stride != chan->emb_buf_stride)) {
					struct device *vi_unit_dev;

					vi5_unit_get_device_handle(\
						chan->vi->ndev, chan->port[0],\
						&vi_unit_dev);
				/*
				 * if old buffer is smaller than what we need,
				 * release the old buffer and re-allocate a
				 * bigger one below.
				 */
					if (chan->emb_buf_size > 0) {
						dma_free_coherent(vi_unit_dev,
							chan->emb_buf_size,
							chan->emb_buf_addr,
							chan->emb_buf);
						chan->emb_buf_size = 0;
						chan->emb_buf_stride = 0;
						chan->emb_buf_addr = NULL;
						chan->emb_buf = 0;
					}

					chan->emb_buf_addr =
						dma_alloc_coherent(vi_unit_dev,
							emb_buf_size,
						&chan->emb_buf, GFP_KERNEL);
					if (!chan->emb_buf_addr) {
						dev_err(&chan->video->dev,
							"Can't allocate memory"
							"for embedded data\n");
						goto err_setup;
					}
					chan->emb_buf_size = emb_buf_size;
					chan->emb_buf_stride = emb_buf_stride;
				}
			}
			ret = tegra_channel_capture_setup(chan, vi_port);
			if (ret < 0)
				goto err_setup;
		}
		chan->sequence = 0;
		tegra_channel_init_ring_buffer(chan);

		ret = vi5_channel_start_kthreads(chan);
		if (ret != 0)
			goto err_start_kthreads;
	}

	/* csi stream/sensor devices should be streamon post vi channel setup */
	ret = tegra_channel_set_stream(chan, true);
	if (ret < 0)
		goto err_set_stream;

	ret = tegra_channel_write_blobs(chan);
	if (ret < 0)
		goto err_write_blobs;

	return 0;

err_write_blobs:
	tegra_channel_set_stream(chan, false);

err_set_stream:
	if (!chan->bypass)
		vi5_channel_stop_kthreads(chan);

err_start_kthreads:
	if (!chan->bypass)
		for (vi_port = 0; vi_port < chan->valid_ports; vi_port++)
			vi5_channel_release(chan, vi_port);

err_setup:
	if (!chan->bypass && chan->emb_buf_size > 0) {
		struct device *vi_unit_dev;

		vi5_unit_get_device_handle(chan->vi->ndev, chan->port[0],
					&vi_unit_dev);
		dma_free_coherent(vi_unit_dev, chan->emb_buf_size,
				chan->emb_buf_addr, chan->emb_buf);
		chan->emb_buf_size = 0;
		chan->emb_buf_stride = 0;
		chan->emb_buf_addr = NULL;
		chan->emb_buf = 0;
	}

	if (!chan->bypass)
		for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
			vi5_channel_release_requests(chan, vi_port);
			vi5_channel_close(chan, vi_port);
		}

err_open_ex:
	vq->start_streaming_called = 0;
	tegra_channel_queued_buf_done(chan, VB2_BUF_STATE_QUEUED, false);

	return ret;
}

static int vi5_channel_stop_streaming(struct vb2_queue *vq)
{
	struct tegra_channel *chan = vb2_get_drv_priv(vq);
	int vi_port = 0;

	if (!chan->bypass)
		vi5_channel_stop_kthreads(chan);

	/* csi stream/sensor(s) devices to be closed before vi channel */
	tegra_channel_set_stream(chan, false);

	if (!chan->bypass) {
		down_write(&chan->reset_lock);
		for (vi_port = 0; vi_port < chan->valid_ports; vi_port++) {
			vi5_channel_release(chan, vi_port);

			/* Release capture requests */
			vi5_channel_release_requests(chan, vi_port);

			/* Release emd data buffers */
			if (chan->emb_buf_size > 0) {
				struct device *vi_unit_dev;
				vi5_unit_get_device_handle(chan->vi->ndev, chan->port[0],\
										&vi_unit_dev);
				dma_free_coherent(vi_unit_dev, chan->emb_buf_size,
								chan->emb_buf_addr, chan->emb_buf);
				chan->emb_buf_size = 0;
				chan->emb_buf_stride = 0;
				chan->emb_buf_addr = NULL;
				chan->emb_buf = 0;
			}

			vi5_channel_close(chan, vi_port);
		}

		/* release all remaining buffers to v4l2 */
		tegra_channel_queued_buf_done(chan, VB2_BUF_STATE_ERROR, false);

		up_write(&chan->reset_lock);
	}

	return 0;
}

int tegra_vi5_enable(struct tegra_mc_vi *vi)
{
	int ret;

	ret = tegra_camera_emc_clk_enable();
	if (ret)
		goto err_emc_enable;

	return 0;

err_emc_enable:
	return ret;
}

void tegra_vi5_disable(struct tegra_mc_vi *vi)
{
	tegra_channel_ec_close(vi);
	tegra_camera_emc_clk_disable();
}

static int vi5_power_on(struct tegra_channel *chan)
{
	int ret = 0;
	struct device *dev;
	struct tegra_mc_vi *vi;
	struct tegra_csi_device *csi;

	vi = chan->vi;
	csi = vi->csi;
	vi5_unit_get_device_handle(vi->ndev, chan->port[0], &dev);

	/* Resume VI5 to set ICC bandwidth with maximum value */
	if (pm_runtime_enabled(dev)) {
		ret = pm_runtime_resume_and_get(dev);
		if (ret < 0) {
			return ret;
		}
	}

	ret = tegra_vi5_enable(vi);
	if (ret < 0)
		return ret;

	ret = tegra_channel_set_power(chan, 1);
	if (ret < 0) {
		dev_err(vi->dev, "Failed to power on subdevices\n");
		return ret;
	}

	return 0;
}

static void vi5_power_off(struct tegra_channel *chan)
{
	int ret = 0;
	struct device *dev;
	struct tegra_mc_vi *vi;
	struct tegra_csi_device *csi;

	vi = chan->vi;
	csi = vi->csi;
	vi5_unit_get_device_handle(vi->ndev, chan->port[0], &dev);

	ret = tegra_channel_set_power(chan, 0);
	if (ret < 0)
		dev_err(vi->dev, "Failed to power off subdevices\n");

	tegra_vi5_disable(vi);

	/* Suspend VI5 to reset ICC bandwidth request */
	if (pm_runtime_enabled(dev)) {
		pm_runtime_mark_last_busy(dev);
		pm_runtime_put_autosuspend(dev);
	}
}

struct tegra_vi_fops vi5_fops = {
	.vi_power_on = vi5_power_on,
	.vi_power_off = vi5_power_off,
	.vi_start_streaming = vi5_channel_start_streaming,
	.vi_stop_streaming = vi5_channel_stop_streaming,
	.vi_setup_queue = vi5_channel_setup_queue,
	.vi_error_recover = vi5_channel_error_recover,
	.vi_add_ctrls = vi5_add_ctrls,
	.vi_init_video_formats = vi5_init_video_formats,
	.vi_unit_get_device_handle = vi5_unit_get_device_handle,
};
EXPORT_SYMBOL(vi5_fops);
