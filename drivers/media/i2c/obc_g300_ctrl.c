/*
 * obc_g300_ctrl.c - Orbbec G300 camera driver
 *
 * Copyright (c) 2023-2025, ORBBEC CORPORATION.  All rights reserved.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
//#define DEBUG
#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/jiffies.h>
#include <linux/list.h>
#include <linux/slab.h>

#include <media/v4l2-ctrls.h>

#include <media/gmsl-link.h>
#include <media/obc_max9296.h>

#include <media/obc_g300_priv.h>

//-------------------------------------------------------------------------------------------
#define ORB_N_CONTROLS			8
#define ORBBEC_DEVICE_INFO_CACHE_TIMEOUT	(3 * HZ)

struct orbbec_device_info_cache {
    struct list_head list;
    struct mutex lock;
    struct device *dser_dev;
    u8 dser_link;
    unsigned int users;
    unsigned long updated_jiffies;
    bool valid;
    struct orbbec_device_info device_info;
};

static LIST_HEAD(orbbec_device_info_caches);
static DEFINE_MUTEX(orbbec_device_info_caches_lock);

//-------------------------------------------------------------------------------------------
#define ORB_CAMERA_CID          0x4000
#define ORB_CAMERA_CID_BASE	    (V4L2_CTRL_CLASS_CAMERA | ORB_CAMERA_CID)

#define ORBBEC_CAMERA_CID_SET_DATA				(ORB_CAMERA_CID_BASE+33)
#define ORBBEC_CAMERA_CID_GET_VERSION_DATA		(ORB_CAMERA_CID_BASE+34)
//#define ORBBEC_CAMERA_CID_GET_IMU_STOCK			(ORB_CAMERA_CID_BASE+35)
#define ORBBEC_CAMERA_CID_GET_IMU_DATA			(ORB_CAMERA_CID_BASE+36)
#define ORBBEC_CAMERA_CID_GET_IMU_FPS			(ORB_CAMERA_CID_BASE+37)
#define ORBBEC_CAMERA_CID_SET_DATA_LEN			(ORB_CAMERA_CID_BASE+38)
#define ORBBEC_CAMERA_CID_GET_DATA          	(ORB_CAMERA_CID_BASE+39)
#define ORBBEC_CAMERA_CID_PPS_TRIGGER		    (ORB_CAMERA_CID_BASE+40)
#define ORBBEC_CAMERA_CID_RESET_DEVICE_LINK		(ORB_CAMERA_CID_BASE+41)
#define ORBBEC_CAMERA_CID_GET_PID_SN			(ORB_CAMERA_CID_BASE+42)
#define ORBBEC_CAMERA_CID_GET_LINK_STATE		(ORB_CAMERA_CID_BASE+43)
#define ORBBEC_CAMERA_CID_RESET_DEVICE		    (ORB_CAMERA_CID_BASE+44)
#define ORBBEC_CAMERA_CID_GET_METADATA_PLACE    (ORB_CAMERA_CID_BASE+45)

#define ORBBEC_CAMERA_CID_GET_GMSL_STATUS       (ORB_CAMERA_CID_BASE+48)

#define G2R_IMU_STOCK_MAX_SIZE   				9

//----------------------------------------------------------
#define G2R_I2C_RESPONSE_HEARD_LEN				8
#define G2R_GET_FIRMWARE_DATA_CMD_LEN			8
#define G2R_GET_IMU_STOCK_CMD_LEN				10
#define G2R_GET_IMU_DATA_CMD_LEN				18
#define G2R_GET_FRAME_PROFILE_LEN_CMD_LEN		10
#define G2R_GET_FRAME_PROFILE_DATA_CMD_LEN		18
#define G2R_STREAM_START_CMD_LEN				10
#define G2R_STREAM_STOP_CMD_LEN					8
#define G2R_SET_PROPERTY_CMD_LEN				14
#define G2R_GET_PROPERTY_CMD_LEN				10
#define G2R_SET_IMU_CMD_LEN						14
#define G2R_GET_PU_CMD_LEN      		8
#define G2R_GET_PU_INIT_LEN     		30 //8+sizeof(ctpu_data)

//I2C command to read data length
#define G2R_GET_DATA_NOMAL_LEN	        10 
#define G2R_GET_RESPONSE_NOMAL_LEN	    8
#define G2R_GET_VERSION_DATA_LEN	    172
#define G2R_RW_DATA_LEN	                256
#define G2R_GET_IMU_DATA_LEN	        24
#define G2R_GET_IMU_STOCK_LEN	        14 
#define G2R_GET_PROPERTY_DATA_LEN	    28
#define G2R_GET_FRAME_PROFILE_LEN_LEN	14 
#define G2R_GET_SN_DATA_LEN				24
#define G2R_GET_CUR_WORK_MODE_LEN       62

//----------------------------------------------------------
//I2C command operation code
#define G2R_SET_PROPERTY_CODE		    2
#define G2R_GET_PROPERTY_CODE		    1
#define G2R_GET_FIRMWARE_DATA_CODE      3
#define G2R_GET_IMU_DATA_CODE	        30
#define G2R_GET_IMU_STOCK_CODE          29 
#define G2R_GET_FRAME_PROFILE_LEN_CORE  29
#define G2R_GET_FRAME_PROFILE_DATA_CORE 30
#define G2R_GET_CTPU_INIT_CODE          200
#define G2R_GET_CTPU_CODE               201
#define G2R_SET_CTPU_CODE               202
#define G2R_GET_CUR_WORK_MODE_CODE      27

#define G2R_GET_VID_PRO_ID  			1083
#define G2R_GET_PID_PRO_ID  			111
#define G2R_GET_SN_PRO_ID  				1035
#define G2R_GET_ASIC_SN_PRO_ID  		1063
#define G2R_GET_CUR_WORK_MODE_PRO_ID    1043

//----------------------------------------------------------
#define CTPU_PROID_LEN					2
#define IR_CONTROL_SELECT               1
#define RGB_CONTROL_SELECT              0
#define CT_CONTROL_SELECT               0x00
#define PU_CONTROL_SELECT               0x80

//----------------------------------------------------------
#define CT_AE_MANUL_MODE				(1 << 0)
#define CT_AE_AUTO_MODE					(1 << 1)
#define CT_AE_SHUTTER_MODE				(1 << 2)
#define CT_AE_APERTURE_MODE				(1 << 3)

//----------------------------------------------------------
/* A.9.4. Camera Terminal Control Selectors */
#define CT_CONTROL_UNDEFINED                       0x00
#define CT_SCANNING_MODE_CONTROL                   0x01
#define CT_AE_MODE_CONTROL                         0x02
#define CT_AE_PRIORITY_CONTROL                     0x03
#define CT_EXPOSURE_TIME_ABSOLUTE_CONTROL          0x04
#define CT_EXPOSURE_TIME_RELATIVE_CONTROL          0x05
#define CT_FOCUS_ABSOLUTE_CONTROL                  0x06
#define CT_FOCUS_RELATIVE_CONTROL                  0x07
#define CT_FOCUS_AUTO_CONTROL                      0x08
#define CT_IRIS_ABSOLUTE_CONTROL                   0x09
#define CT_IRIS_RELATIVE_CONTROL                   0x0A
#define CT_ZOOM_ABSOLUTE_CONTROL                   0x0B
#define CT_ZOOM_RELATIVE_CONTROL                   0x0C
#define CT_PANTILT_ABSOLUTE_CONTROL                0x0D
#define CT_PANTILT_RELATIVE_CONTROL                0x0E
#define CT_ROLL_ABSOLUTE_CONTROL                   0x0F
#define CT_ROLL_RELATIVE_CONTROL                   0x10
#define CT_PRIVACY_CONTROL                         0x11
#define CT_FOCUS_SIMPLE_CONTROL                    0x12
#define CT_WINDOW_CONTROL                          0x13
#define CT_REGION_OF_INTEREST_CONTROL              0x14
#define CT_CONTROL_NUM              			   0x15

//----------------------------------------------------------
/* Processing Unit Control Selectors */
#define PU_CONTROL_UNDEFINED                       0x00
#define PU_BACKLIGHT_COMPENSATION_CONTROL          0x01
#define PU_BRIGHTNESS_CONTROL                      0x02
#define PU_CONTRAST_CONTROL                        0x03
#define PU_GAIN_CONTROL                            0x04
#define PU_POWER_LINE_FREQUENCY_CONTROL            0x05
#define PU_HUE_CONTROL                             0x06
#define PU_SATURATION_CONTROL                      0x07
#define PU_SHARPNESS_CONTROL                       0x08
#define PU_GAMMA_CONTROL                           0x09
#define PU_WHITE_BALANCE_TEMPERATURE_CONTROL       0x0A
#define PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL  0x0B
#define PU_WHITE_BALANCE_COMPONENT_CONTROL         0x0C
#define PU_WHITE_BALANCE_COMPONENT_AUTO_CONTROL    0x0D
#define PU_DIGITAL_MULTIPLIER_CONTROL              0x0E
#define PU_DIGITAL_MULTIPLIER_LIMIT_CONTROL        0x0F
#define PU_HUE_AUTO_CONTROL                        0x10
#define PU_ANALOG_VIDEO_STANDARD_CONTROL           0x11
#define PU_ANALOG_LOCK_STATUS_CONTROL              0x12
#define PU_CONTROL_NUM              			   0x13

//----------------------------------------------------------
#define OPCODE_OPEN_STREAM      100
#define OPCODE_CLOSE_STREAM     101

//-------------------------------------------------------------------------------------------
struct ctpu_data {
    uint8_t len;    // data length, typically 1/2/4
    uint8_t info;
    int32_t cur;
    int32_t max;
    int32_t min;
    int32_t def;
    int32_t step;
}__attribute__((__packed__));

struct xu_data {
    int32_t cur_xu;
    int32_t max_xu;
    int32_t min_xu;
    int32_t def_xu;
    int32_t step_xu;
};

//-------------------------------------------------------------------------------------------
uint8_t ct_ctl_len[CT_CONTROL_NUM] = {0};
uint8_t pu_ctl_len[PU_CONTROL_NUM] = {0};

static const u16 orb_imu_framerates[] = {0, 1, 3, 6, 12, 25, 50, 100, 200, 500, 1000, 2000, 
    4000, 8000, 16000, 32000, 400, 800};

static int get_data_len = 10;

int orb_cmd_index = 1;

//-------------------------------------------------------------------------------------------


//-------------------------------------------------------------------------------------------
/* Write data to orbbec camera via I2C (no register address)
 * state: pointer to global orb state struct
 * data: data to write
 * length: write length
 * Return: -EINVAL/-EIO on error, 0 on success
 */
static int sensor_write_data(struct orb *state, void *data, u16 length)
{
    int ret, retry;

    if (!state || !data || length == 0 || !state->deser_ops || !state->deser_ops->write_sensor) {
        pr_err("sensor_write_data: invalid parameters\n");
        return -EINVAL;
    }

    for (retry = 0; retry < ORBBEC_I2C_RETRY_CNT; retry++) {
        ret = state->deser_ops->write_sensor(state->dser_dev, state->dser_link, data, length);
        if (ret == 0) {
            dev_dbg(&state->client->dev, "sensor_write_data success, length=%d\n", length);
            return 0;
        }
        dev_warn(&state->client->dev, "sensor_write_data failed, retry=%d, ret=%d\n", retry, ret);
        msleep(ORBBEC_I2C_RETRY_DELAY);
    }
    dev_err(&state->client->dev, "sensor_write_data all retry fail, ret=%d\n", ret);
    return ret;
}

/* Read data from orbbec camera via I2C (no register address)
 * state: pointer to global orb state struct
 * data: buffer to store read data
 * length: read length
 * Return: -EINVAL/-EIO on error, 0 on success
 */
static int sensor_read_data(struct orb *state, void *data, u16 length)
{
    int ret, retry;

    if (!state || !data || length == 0 || !state->deser_ops || !state->deser_ops->read_sensor) {
        dev_err(&state->client->dev, "sensor_read_data: invalid parameters\n");
        return -EINVAL;
    }

    for (retry = 0; retry < ORBBEC_I2C_RETRY_CNT; retry++) {
        ret = state->deser_ops->read_sensor(state->dser_dev, state->dser_link, data, length);
        if (ret == 0) {
            dev_dbg(&state->client->dev, "sensor_read_data success, length=%d\n", length);
            return 0;
        }
        dev_warn(&state->client->dev, "sensor_read_data failed, retry=%d, ret=%d\n", retry, ret);
        msleep(ORBBEC_I2C_RETRY_DELAY);
    }
    dev_err(&state->client->dev, "sensor_read_data all retry fail, ret=%d\n", ret);
    return ret;
}

static inline u16 orb_get_le16(const u8 *buf)
{
    return (u16)buf[0] | ((u16)buf[1] << 8);
}

static int orbbec_get_current_work_mode_desc(struct orb *state, char *desc, size_t desc_size)
{
    int ret = 0;
    u16 res_code = 0;
    u16 version = 0;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;
    orbbec_work_mode_desc mode;

    if (!state || !desc || desc_size == 0)
        return -EINVAL;

    memset(cmd, 0, sizeof(struct orbbec_cmd));
    memset(&mode, 0, sizeof(mode));

    dev_dbg(&state->client->dev, "start get current work mode desc\n");

    cmd->header.len = G2R_GET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_GET_CUR_WORK_MODE_CODE;
    cmd->header.index = orb_cmd_index++;

    /* dataid = 1043, little endian */
    cmd->_data[0] = (u8)(G2R_GET_CUR_WORK_MODE_PRO_ID & 0xFF);
    cmd->_data[1] = (u8)((G2R_GET_CUR_WORK_MODE_PRO_ID >> 8) & 0xFF);
    cmd->_data[2] = (u8)((G2R_GET_CUR_WORK_MODE_PRO_ID >> 16) & 0xFF);
    cmd->_data[3] = (u8)((G2R_GET_CUR_WORK_MODE_PRO_ID >> 24) & 0xFF);

    dev_dbg(&state->client->dev,
            "send get current work mode cmd: len=%u code=%u index=%u dataid=0x%08x\n",
            cmd->header.len, cmd->header.code, cmd->header.index,
            G2R_GET_CUR_WORK_MODE_PRO_ID);

    ret = sensor_write_data(state, cmd, G2R_GET_PROPERTY_CMD_LEN);
    if (ret < 0) {
        dev_err(&state->client->dev, "i2c write get current work mode cmd err\n");
        return ret;
    }
    
    dev_dbg(&state->client->dev, "write current work mode cmd success\n");

    usleep_range(100, 120);

    ret = sensor_read_data(state, cmd, G2R_GET_CUR_WORK_MODE_LEN);
    if (ret < 0) {
        dev_err(&state->client->dev, "i2c read get current work mode rsp err\n");
        return ret;
    }
    dev_dbg(&state->client->dev,
             "read current work mode rsp success, expect_len=%u\n",
             G2R_GET_CUR_WORK_MODE_LEN);

    res_code = orb_get_le16((u8 *)&cmd->msg_body1.res);
    version = orb_get_le16(&cmd->msg_body1.data[0]);
    dev_dbg(&state->client->dev,
             "current work mode rsp: res=0x%04x version=0x%04x\n",
             res_code, version);

    if (res_code != 0) {
        dev_warn(&state->client->dev,
                "get current work mode failed, res=0x%04x\n",
                res_code);
        // return -EIO;
    }

    if (version != WORK_MODE_DESC_VER) {
        dev_warn(&state->client->dev,
                 "work mode version mismatch: got=0x%04x expect=0x%04x\n",
                 version, WORK_MODE_DESC_VER);
    }


    memcpy(&mode, &cmd->msg_body1.data[2], sizeof(orbbec_work_mode_desc));

    /* Ensure null-termination (firmware may not guarantee it) */
    mode.desc[WORK_MODE_DESC_STR_LEN - 1] = '\0';

    strscpy(desc, mode.desc, desc_size);

    dev_dbg(&state->client->dev,
             "current work mode desc=[%s]\n",
             desc);

    dev_dbg(&state->client->dev,
             "current work mode hash=%*ph\n",
             WORK_MODE_HASH_CODE_LEN, mode.hash);

    dev_dbg(&state->client->dev,
             "current work mode dev_option: upsample_en=%u bypass_ref=%u orig_ir_streams=%u rectify_out_mirror_state=%u interleave_stream_state=%u mipi_channel_status=%u custom_preset_flag=%u\n",
             mode.dev_option.upsample_en,
             mode.dev_option.bypass_ref,
             mode.dev_option.orig_ir_streams,
             mode.dev_option.rectify_out_mirror_state,
             mode.dev_option.interleave_stream_state,
             mode.dev_option.mipi_channel_status,
             mode.dev_option.custom_preset_flag);

    dev_dbg(&state->client->dev, "finish get current work mode desc\n");

    return 0;
}


int orbbec_is_factory_calib_mode(struct orb *state)
{
    int ret = 0;
    char current_mode[WORK_MODE_DESC_STR_LEN] = {0};

    if (!state) {
        pr_err("orbbec_is_factory_calib_mode: state is NULL\n");
        return -EINVAL;
    }

    dev_dbg(&state->client->dev, "start check whether current mode is Factory Calib\n");

    ret = orbbec_get_current_work_mode_desc(state, current_mode, sizeof(current_mode));
    if (ret < 0) {
        dev_err(&state->client->dev,
                "failed to get current work mode desc, ret=%d\n",
                ret);
        return ret;
    }

    dev_dbg(&state->client->dev,
             "compare current mode [%s] with target [Factory Calib]\n",
             current_mode);

    if (!strcmp(current_mode, "Factory Calib")) {
        dev_info(&state->client->dev,
                 "current mode matched Factory Calib\n");
        return 1;
    }

    dev_info(&state->client->dev,
             "current mode is not Factory Calib\n");

    return 0;
}


int sensor_stream_opt(struct orb *state, struct orbbec_set_stream_cmd *strcmd, int on)
{
    int ret;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    if(on) {
        cmd->header.len = G2R_STREAM_START_CMD_LEN;
        cmd->header.code = OPCODE_OPEN_STREAM;
    } else {
        cmd->header.len = G2R_STREAM_STOP_CMD_LEN;
        cmd->header.code = OPCODE_CLOSE_STREAM;
    }
    cmd->header.index = orb_cmd_index++;
    cmd->set_stream_cmd = *strcmd;

    ret = sensor_write_data(state, cmd, cmd->header.len);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write stream cmd err (ret=%d)\n", ret);
    }
    sensor_read_data(state, cmd, G2R_GET_DATA_NOMAL_LEN); //read response

    return ret;
}

/* Read device info from orbbec camera via I2C
 * state: pointer to global orb state struct
 * data: buffer to store read data
 * cmd_len: command length
 * opcode: operation code
 * pro_id: property id
 * data_len: data length to read
 * Return: -1 on error, 0 on success
 */
static int orbbec_get_dev_info(struct orb *state, void * data, uint16_t cmd_len, uint16_t opcode, uint16_t pro_id, uint32_t data_len)
{
    int ret = 0, i = 0;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = cmd_len;
    cmd->header.code = opcode;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = pro_id;
    cmd->_data[1] = pro_id >>8;

    ret = sensor_write_data(state, cmd, cmd_len);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write get_dev_info cmd err (ret=%d)\n", ret);
        goto err_11;
    }
retry:
    msleep(2);
    ret = sensor_read_data(state, cmd, data_len);
    if(cmd->header.len == 0 && cmd->header.code == 0 && cmd->header.index == 0 && i < ORBBEC_I2C_RETRY_CNT){
        i++;
        dev_err(&state->client->dev, "get_dev_info data err retry ...\n");
        goto retry;
    }
    if(cmd->header.code != opcode){
        dev_err(&state->client->dev, "get_dev_info data err\n");
        goto err_11;
    }
    memcpy(data, cmd->msg_body1.data, data_len-G2R_I2C_RESPONSE_HEARD_LEN);
err_11:
    return ret;
}

int orbbec_get_deviceinfo(struct orb *state, void *vid, void *pid, void *sn, void *asic_sn)
{
    int ret = 0;

    ret = orbbec_get_dev_info(state, vid, G2R_GET_FIRMWARE_DATA_CMD_LEN, G2R_GET_FIRMWARE_DATA_CODE, G2R_GET_VID_PRO_ID, G2R_GET_DATA_NOMAL_LEN);
    if (ret < 0)
        return ret;

    // Fix VID if it's invalid (0x0000 or 0x6564 appears to be invalid)
    if (*(u16*)vid == 0 || *(u16*)vid == 0x6564)
        *(u16*)vid = 0x2bc5;

    ret = orbbec_get_dev_info(state, pid, G2R_GET_PROPERTY_CMD_LEN, G2R_GET_PROPERTY_CODE, G2R_GET_PID_PRO_ID, G2R_GET_DATA_NOMAL_LEN);
    if (ret < 0)
        return ret;

    ret = orbbec_get_dev_info(state, sn, G2R_GET_FIRMWARE_DATA_CMD_LEN, G2R_GET_FIRMWARE_DATA_CODE, G2R_GET_SN_PRO_ID, G2R_GET_SN_DATA_LEN);
    if (ret < 0)
        return ret;

    ret = orbbec_get_dev_info(state, asic_sn, G2R_GET_FIRMWARE_DATA_CMD_LEN, G2R_GET_FIRMWARE_DATA_CODE, G2R_GET_ASIC_SN_PRO_ID, G2R_GET_SN_DATA_LEN);

    return ret;
}

int orbbec_device_info_cache_get(struct orb *state)
{
    struct orbbec_device_info_cache *cache;

    if (!state || !state->dser_dev)
        return -EINVAL;

    mutex_lock(&orbbec_device_info_caches_lock);
    list_for_each_entry(cache, &orbbec_device_info_caches, list) {
        if (cache->dser_dev == state->dser_dev &&
            cache->dser_link == state->dser_link) {
            cache->users++;
            state->device_info_cache = cache;
            mutex_unlock(&orbbec_device_info_caches_lock);
            return 0;
        }
    }

    cache = kzalloc(sizeof(*cache), GFP_KERNEL);
    if (!cache) {
        mutex_unlock(&orbbec_device_info_caches_lock);
        return -ENOMEM;
    }

    mutex_init(&cache->lock);
    cache->dser_dev = state->dser_dev;
    cache->dser_link = state->dser_link;
    cache->users = 1;
    list_add(&cache->list, &orbbec_device_info_caches);
    state->device_info_cache = cache;
    mutex_unlock(&orbbec_device_info_caches_lock);

    return 0;
}

void orbbec_device_info_cache_put(struct orb *state)
{
    struct orbbec_device_info_cache *cache;

    if (!state || !state->device_info_cache)
        return;

    mutex_lock(&orbbec_device_info_caches_lock);
    cache = state->device_info_cache;
    state->device_info_cache = NULL;
    if (--cache->users == 0) {
        list_del(&cache->list);
        mutex_unlock(&orbbec_device_info_caches_lock);
        mutex_destroy(&cache->lock);
        kfree(cache);
        return;
    }
    mutex_unlock(&orbbec_device_info_caches_lock);
}

void orbbec_device_info_cache_invalidate(struct orb *state)
{
    struct orbbec_device_info_cache *cache;

    if (!state || !state->device_info_cache)
        return;

    cache = state->device_info_cache;
    mutex_lock(&cache->lock);
    cache->valid = false;
    mutex_unlock(&cache->lock);
}

/* Parse and print version info */
void parse_and_print_version_info(struct orb *state, struct orbbec_cmd *cmd)
{
    orbbec_device_version_info *info;

    /* Check if data length is sufficient */
    if (cmd->header.len != G2R_GET_VERSION_DATA_LEN) {
        dev_err(&state->client->dev, "version data too short: %d bytes\n", 
                cmd->header.len);
        return;
    }

    info = (orbbec_device_version_info *)(cmd->msg_body1.data);

    dev_info(&state->client->dev, "========== Orbbec GMSL Camera Info ==========\n");
    dev_info(&state->client->dev, "  Device Name:      %s\n", info->device_name);
    dev_info(&state->client->dev, "  Device Type:      %d\n", info->device_type);
    dev_info(&state->client->dev, "  Firmware Version: %s\n", info->firmware_version);
    dev_info(&state->client->dev, "  Hardware Version: %s\n", info->hardware_version);
    dev_info(&state->client->dev, "  SDK Version:      %s\n", info->sdk_version);
    dev_info(&state->client->dev, "  Depth Chip:       %s\n", info->depth_chip);
    dev_info(&state->client->dev, "  System Chip:      %s\n", info->system_chip);
    dev_info(&state->client->dev, "  Serial Number:    %s\n", info->serial_number);
    dev_info(&state->client->dev, "  SubSystem Version:%s\n", info->sub_system_version);
    dev_info(&state->client->dev, "=============================================\n");
}

/* Read version info from orbbec camera via I2C
 * state: pointer to global orb state struct
 * data: buffer to store read data
 * Return: -1 on error, 0 on success
 */
int orbbec_get_version(struct orb *state, void * data)
{
    int ret = 0;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = G2R_GET_FIRMWARE_DATA_CMD_LEN;
    cmd->header.code = G2R_GET_FIRMWARE_DATA_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xe8;
    cmd->_data[1] = 0x03;

    ret = sensor_write_data(state, cmd, G2R_GET_FIRMWARE_DATA_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write orbbec_get_version cmd err\n");
        goto err_10;
    }
    usleep_range(100,120);
    ret = sensor_read_data(state, cmd, G2R_GET_VERSION_DATA_LEN);
    memcpy(data, cmd, G2R_GET_VERSION_DATA_LEN);
err_10:
    return ret;
}

static int orbbec_get_imu_stock(struct orb *state, int *data)
{
    int ret = 0, i = 0;
    u16 cmd_index;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = G2R_GET_IMU_STOCK_CMD_LEN;
    cmd->header.code = G2R_GET_IMU_STOCK_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xcd;
    cmd->_data[1] = 0x0f;

    cmd_index = cmd->header.index;
    ret = sensor_write_data(state, cmd, G2R_GET_IMU_STOCK_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write get_imu_stock cmd err\n");
        goto err_5;
    }
    for(i = 0; i <= ORBBEC_I2C_RETRY_CNT; i++) {
        usleep_range(100,120);
        ret = sensor_read_data(state, cmd, G2R_GET_IMU_STOCK_LEN);
        if(ret < 0) {
            dev_err(&state->client->dev, "i2c read  imu_stock data err\n");
            goto err_5;
        }
        
        if(cmd->header.len != G2R_GET_IMU_STOCK_LEN || cmd->header.code != G2R_GET_IMU_STOCK_CODE || cmd->header.index != cmd_index) {
            dev_info(&state->client->dev, "retry get_imustock\n");
            continue;
        } else {
            break;
        }
    }
    memcpy(data, cmd->msg_body.data, 4);
    *data = *data/G2R_GET_IMU_DATA_LEN;
err_5:
    return ret;
}

static int orbbec_get_imu_data(struct orb *state, void * data)
{
    int ret = 0, stock_size = 0, get_imu_date_len = 0, i = 0;
    u16 cmd_index;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    ret = orbbec_get_imu_stock(state, &stock_size);
    if(ret < 0) {
        dev_err(&state->client->dev, "orbbec_get_imu_stock err\n");
        goto err_9;
    }

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    get_imu_date_len = G2R_GET_IMU_DATA_LEN*stock_size;
    cmd->header.len = G2R_GET_IMU_DATA_CMD_LEN;
    cmd->header.code = G2R_GET_IMU_DATA_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xcd;
    cmd->_data[1] = 0x0f;
    cmd->_data[2] = 0x0;
    cmd->_data[3] = 0x0;
    cmd->_data[4] = 0x0;
    cmd->_data[5] = 0x0;
    cmd->_data[6] = 0x0;
    cmd->_data[7] = 0x0;
    cmd->_data[8] = get_imu_date_len;
    cmd->_data[9] = get_imu_date_len >> 8;
    cmd->_data[10] = get_imu_date_len >> 16;
    cmd->_data[11] = get_imu_date_len >> 24;

    cmd_index = cmd->header.index;

    if(stock_size == 0 || stock_size < 0 || stock_size > G2R_IMU_STOCK_MAX_SIZE) {
        cmd->header.len = G2R_I2C_RESPONSE_HEARD_LEN;
        cmd->_data[0] = 0;
        cmd->_data[1] = 0;
        get_imu_date_len = 0;
        dev_info(&state->client->dev, " stock_size = %d \n",stock_size);
        dev_err(&state->client->dev, "orbbec stock size err\n");
    } else {
        ret = sensor_write_data(state, cmd, G2R_GET_IMU_DATA_CMD_LEN);
        if(ret < 0) {
            dev_err(&state->client->dev, "i2c write get_imudata_cmd cmd err\n");
            goto err_9;
        }
        for(i = 0; i <= ORBBEC_I2C_RETRY_CNT; i++) {
            usleep_range(100,120);
            ret = sensor_read_data(state, cmd, G2R_I2C_RESPONSE_HEARD_LEN + get_imu_date_len);
            if(ret < 0) {
                dev_err(&state->client->dev, "i2c read imudata err\n");
                goto err_9;
            }
            if(cmd->header.len == 0 && cmd->header.code == 0 && cmd->header.index == 0) {
                dev_warn(&state->client->dev, "retry get_imudata\n");
                continue;
            }
            else if(cmd->header.len != G2R_I2C_RESPONSE_HEARD_LEN + get_imu_date_len || cmd->header.code != G2R_GET_IMU_DATA_CODE || cmd->header.index != cmd_index) {
                cmd->header.len = G2R_I2C_RESPONSE_HEARD_LEN;
                cmd->_data[0] = 0;
                cmd->_data[1] = 0;
                get_imu_date_len = 0;
                dev_err(&state->client->dev, " get_imudata data err\n");
                break;
            } else {
                break;
            }
        }
    }
    
    memcpy(data, cmd, G2R_I2C_RESPONSE_HEARD_LEN + get_imu_date_len);
err_9:
    return ret;
}

int orbbec_get_frame_profile_len(struct orb *state, void * data)
{
    int ret = 0, i = 0;
    u16 cmd_index;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = G2R_GET_FRAME_PROFILE_LEN_CMD_LEN;
    cmd->header.code = G2R_GET_FRAME_PROFILE_LEN_CORE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xc3;
    cmd->_data[1] = 0x0f;
    cmd->_data[2] = 0x00;
    cmd->_data[3] = 0x00;

    ret = sensor_write_data(state, cmd, G2R_GET_FRAME_PROFILE_LEN_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write get_frame_profile_len cmd err\n");
        return ret;
    }
    cmd_index = cmd->header.index;

    usleep_range(500, 800);
    for(i = 0; i <= ORBBEC_I2C_RETRY_CNT; i++) {
        usleep_range(100,120);
        ret = sensor_read_data(state, cmd, G2R_GET_FRAME_PROFILE_LEN_LEN);
        if(ret < 0) {
            dev_err(&state->client->dev, "i2c write get_frame_profile_len data err\n");
            goto err;
        }
        if(cmd->header.len == 0 && cmd->header.code == 0 && cmd->header.index == 0) {
            dev_warn(&state->client->dev, "retry get_frame_profile_len\n");
            continue;
        }
        else if(cmd->header.len != G2R_GET_FRAME_PROFILE_LEN_LEN || cmd->header.code != G2R_GET_FRAME_PROFILE_LEN_CORE || cmd->header.index != cmd_index) {
            cmd->header.len = G2R_GET_FRAME_PROFILE_LEN_LEN;
            cmd->_data[0] = 0;
            cmd->_data[1] = 0;
            dev_err(&state->client->dev, " get_frame_profile_len data err\n");
            break;
        } else {
            break;
        }
    }
err:
    memcpy(data, cmd->msg_body.data, 4);
    return ret;
}

int orbbec_get_frame_profile_data(struct orb *state, void * data, int offset, int length)
{
    int ret = 0;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = G2R_GET_FRAME_PROFILE_DATA_CMD_LEN;
    cmd->header.code = G2R_GET_FRAME_PROFILE_DATA_CORE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xc3;
    cmd->_data[1] = 0x0f;
    cmd->_data[2] = 0x00;
    cmd->_data[3] = 0x00;
    cmd->_data[4] = offset;
    cmd->_data[5] = offset >> 8;
    cmd->_data[6] = offset >> 16;
    cmd->_data[7] = offset >> 24;
    cmd->_data[8] = length;
    cmd->_data[9] = length >> 8;
    cmd->_data[10] = length >> 16;
    cmd->_data[11] = length >> 24;

    ret = sensor_write_data(state, cmd, G2R_GET_FRAME_PROFILE_DATA_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        return ret;
    }

    usleep_range(100, 120);
    ret = sensor_read_data(state, cmd, G2R_GET_DATA_NOMAL_LEN+length);
    if(cmd->header.code != G2R_GET_FRAME_PROFILE_DATA_CORE) {
        ret = -EREMOTEIO;
        dev_err(&state->client->dev, "orbbec_get_frame_profile_data i2c data err\n");
        return ret;
    }
    memcpy(data, cmd->msg_body1.data, length);
    return ret;
}

static int orbbec_set_exposure(struct orb *state, s32 data)
{
    int ret;
    int prop_id;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    switch(state->cam_type) {
        case ORB_CAM_DEPTH: prop_id = 2017; break;
        case ORB_CAM_COLOR: prop_id = 2001; break;
        case ORB_CAM_IR_L:
        case ORB_CAM_IR_R:  prop_id = 2026; break;
        default: prop_id = 2017; break;
    }
    cmd->header.len = G2R_SET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_SET_PROPERTY_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = prop_id;
    cmd->_data[1] = prop_id >>8;
    cmd->_data[2] = prop_id >>16;
    cmd->_data[3] = prop_id >>24;
    cmd->_data[4] = data;
    cmd->_data[5] = data >>8;
    cmd->_data[6] = data >>16;
    cmd->_data[7] = data >>24;
    
    ret = sensor_write_data(state, cmd, G2R_SET_PROPERTY_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto err_2;
    }
    usleep_range(100,120);
    sensor_read_data(state, cmd, G2R_GET_RESPONSE_NOMAL_LEN); //read response
err_2:
    return ret;
}

static int orbbec_get_exposure(struct orb *state, void * data)
{
    int ret;
    int prop_id;
   struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    switch(state->cam_type) {
        case ORB_CAM_DEPTH: prop_id = 2017; break;
        case ORB_CAM_COLOR: prop_id = 2001; break;
        case ORB_CAM_IR_L:
        case ORB_CAM_IR_R:  prop_id = 2026; break;
        default: prop_id = 2017; break;
    }
    cmd->header.len = G2R_GET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_GET_PROPERTY_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = prop_id;
    cmd->_data[1] = prop_id >>8;
    cmd->_data[2] = prop_id >>16;
    cmd->_data[3] = prop_id >>24;
    
    ret = sensor_write_data(state, cmd, G2R_GET_PROPERTY_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto err_1;
    }
    usleep_range(100,120);
    ret = sensor_read_data(state, cmd, sizeof(struct orbbec_header)+6);
    memcpy(data, cmd->msg_body1.data, 4);
err_1:
    return ret;
}

static int orbbec_get_exposure_init(struct orb *state, void * data)
{
    int ret;
    int prop_id;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    switch(state->cam_type) {
        case ORB_CAM_DEPTH: prop_id = 2017; break;
        case ORB_CAM_COLOR: prop_id = 2001; break;
        case ORB_CAM_IR_L:
        case ORB_CAM_IR_R:  prop_id = 2026; break;
        default: prop_id = 2017; break;
    }
    cmd->header.len = G2R_GET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_GET_PROPERTY_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = prop_id;
    cmd->_data[1] = prop_id>>8;
    cmd->_data[2] = prop_id>>16;
    cmd->_data[3] = prop_id>>24;
    
    ret = sensor_write_data(state, cmd, G2R_GET_PROPERTY_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto err_1;
    }
    usleep_range(100,120);
    ret = sensor_read_data(state, cmd, G2R_GET_PROPERTY_DATA_LEN);
    memcpy(data, cmd->msg_body1.data, 20);
err_1:
    return ret;
}

static int orbbec_get_ctpu_init(struct orb *state, uint8_t ctpu_select, uint8_t irrgb_select, uint8_t ctpu_id, void * data)
{
    int ret;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = G2R_GET_PU_CMD_LEN;
    cmd->header.code = G2R_GET_CTPU_INIT_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = ctpu_select+ctpu_id;
    cmd->_data[1] = irrgb_select;

    ret = sensor_write_data(state, cmd, G2R_GET_PU_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto error;
    }
    usleep_range(100,120);
    ret = sensor_read_data(state, cmd, G2R_GET_PU_INIT_LEN);
    memcpy(data, cmd->msg_body1.data, sizeof(struct ctpu_data));
error:
    return ret;
}

static int orbbec_get_ctpu(struct orb *state, uint8_t ctpu_select, uint8_t irrgb_select, uint8_t ctpu_id, void * data, uint8_t len)
{
    int ret;
   struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = G2R_GET_PU_CMD_LEN;
    cmd->header.code = G2R_GET_CTPU_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = ctpu_select+ctpu_id;
    cmd->_data[1] = irrgb_select;

    ret = sensor_write_data(state, cmd, G2R_GET_PU_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto error;
    }
    usleep_range(100,120);
    ret = sensor_read_data(state, cmd, G2R_I2C_RESPONSE_HEARD_LEN+len);
    memcpy(data, cmd->msg_body1.data, len);
error:
    return ret;
}

static int orbbec_set_autoexposure(struct orb *state, s32 data)
{
    int ret;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));
    cmd->header.len = G2R_SET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_SET_PROPERTY_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xE0;
    cmd->_data[1] = 0x07;
    cmd->_data[2] = 0x00;
    cmd->_data[3] = 0x00;
    if(data == V4L2_EXPOSURE_AUTO) {
        cmd->_data[4] = 1;
        cmd->_data[5] = 0;
    } else if(data == V4L2_EXPOSURE_MANUAL) {
        cmd->_data[4] = 0;
        cmd->_data[5] = 0;
    }

    ret = sensor_write_data(state, cmd, G2R_SET_PROPERTY_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto err_3;
    }
    usleep_range(100,120);
    sensor_read_data(state, cmd, G2R_GET_RESPONSE_NOMAL_LEN);  //read response
err_3:
    return ret;
}

static int orbbec_get_autoexposure(struct orb *state, void * data)
{
    int ret;
   struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));

    cmd->header.len = G2R_GET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_GET_PROPERTY_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xE0;
    cmd->_data[1] = 0x07;
    cmd->_data[2] = 0x00;
    cmd->_data[3] = 0x00;


    ret = sensor_write_data(state, cmd, G2R_GET_PROPERTY_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto error;
    }
    usleep_range(100,120);
    ret = sensor_read_data(state, cmd, G2R_GET_PROPERTY_DATA_LEN);
    memcpy(data, cmd->msg_body1.data, 2);
error:
    return ret;
}

int orbbec_set_metadata_place(struct orb *state, u8 data)
{
    int ret;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));
    cmd->header.len = G2R_SET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_SET_PROPERTY_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xE9;
    cmd->_data[1] = 0x00;
    cmd->_data[2] = 0x00;
    cmd->_data[3] = 0x00;
    cmd->_data[4] = data;

    ret = sensor_write_data(state, cmd, G2R_SET_PROPERTY_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto err_3;
    }
    usleep_range(100,120);
    sensor_read_data(state, cmd, G2R_GET_RESPONSE_NOMAL_LEN); //read response
err_3:
    return ret;
}

int orbbec_get_metadata_place(struct orb *state, u8 *data)
{
    int ret;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));
    cmd->header.len = G2R_GET_PROPERTY_CMD_LEN;
    cmd->header.code = G2R_GET_PROPERTY_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = 0xE9;
    cmd->_data[1] = 0x00;
    cmd->_data[2] = 0x00;
    cmd->_data[3] = 0x00;


    ret = sensor_write_data(state, cmd, G2R_GET_PROPERTY_CMD_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
        goto error;
    }
    usleep_range(100,120);
    ret = sensor_read_data(state, cmd, G2R_GET_DATA_NOMAL_LEN);
    memcpy(data, cmd->msg_body1.data, 1);
error:
    return ret;
}

static int orbbec_set_ctpu(struct orb *state,uint8_t ctpu_select, uint8_t irrgb_select, uint8_t ctpu_id, int value, uint8_t len)
{
    int ret;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;

    /* Clear the buffer before use */
    memset(cmd, 0, sizeof(struct orbbec_cmd));
    cmd->header.len = sizeof(struct orbbec_header)+CTPU_PROID_LEN+len;
    cmd->header.code = G2R_SET_CTPU_CODE;
    cmd->header.index = orb_cmd_index++;
    cmd->_data[0] = ctpu_select+ctpu_id;
    cmd->_data[1] = irrgb_select;
    cmd->_data[2] = value;
    cmd->_data[3] = value >> 8;
    cmd->_data[4] = value >> 16;
    cmd->_data[5] = value >> 24;

    ret = sensor_write_data(state, cmd, sizeof(struct orbbec_header)+CTPU_PROID_LEN+len);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c write cmd err\n");
    }
    return ret;
}

static void orbbec_get_gmsl_status(struct orb *state, void* status)
{
    int ret;
    struct v4l2_gmsl_status *v4l_gmsl_status = status;
    u16 pid;

    ret = orbbec_get_dev_info(state, &pid, G2R_GET_PROPERTY_CMD_LEN, G2R_GET_PROPERTY_CODE, G2R_GET_PID_PRO_ID,G2R_GET_DATA_NOMAL_LEN);
    if(ret < 0) {
        dev_err(&state->client->dev, "i2c read pid err\n");
        v4l_gmsl_status->gmsl_status |= GMSL_STATUS_CAMERA_I2C_STATUS_ERR;
    }
    ret = state->deser_ops->get_gmsl_status(state->dser_dev, state->cam_type, state->dser_link, ((state->dser_link / 2) * 4) + state->dst_vc, &v4l_gmsl_status->gmsl_status);
}

static int orb_s_ctrl(struct v4l2_ctrl *ctrl)
{
    struct orb *state = container_of(ctrl->handler, struct orb, ctrls.handler);
    struct v4l2_subdev *sd = &state->sensor.sd.subdev;
    struct orbbec_cmd *cmd = &state->orbbec_cmd_buffer;
    int ret = 0;

    /* If the driver returns directly during the probe process. */
    if (orbbec_probing)
        return ret;

    mutex_lock(&state->lock);

    dev_dbg(&state->client->dev, "%s(): ctrl: %s \n", __func__, ctrl->name);

    v4l2_dbg(3, 1, sd, "ctrl: %s, value: %d\n", ctrl->name, ctrl->val);

    switch (ctrl->id) {
    case V4L2_CID_GAIN:
        if (state->cam_type != ORB_CAM_COLOR) {
            orbbec_set_ctpu(state, PU_CONTROL_SELECT, IR_CONTROL_SELECT, PU_GAIN_CONTROL, ctrl->val, pu_ctl_len[PU_GAIN_CONTROL]);
        } else {
            orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_GAIN_CONTROL, ctrl->val, pu_ctl_len[PU_GAIN_CONTROL]);
        }
        break;
    case V4L2_CID_BACKLIGHT_COMPENSATION:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_BACKLIGHT_COMPENSATION_CONTROL, ctrl->val, pu_ctl_len[PU_GAIN_CONTROL]);
        break;

    case V4L2_CID_BRIGHTNESS:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_BRIGHTNESS_CONTROL, ctrl->val, pu_ctl_len[PU_BRIGHTNESS_CONTROL]);
        break;	
    
    case V4L2_CID_CONTRAST:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_CONTRAST_CONTROL, ctrl->val, pu_ctl_len[PU_CONTRAST_CONTROL]);
        break;
        
    case V4L2_CID_EXPOSURE_AUTO:
        if (state->cam_type == ORB_CAM_COLOR) {
            if(ctrl->val == V4L2_EXPOSURE_AUTO) {
                orbbec_set_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_AE_MODE_CONTROL, CT_AE_AUTO_MODE, ct_ctl_len[CT_AE_MODE_CONTROL]);
            } else if(ctrl->val == V4L2_EXPOSURE_MANUAL) {
                orbbec_set_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_AE_MODE_CONTROL, CT_AE_MANUL_MODE, ct_ctl_len[CT_AE_MODE_CONTROL]);
            }
        }
        if (state->cam_type == ORB_CAM_IR_L || state->cam_type == ORB_CAM_IR_R) {
            if(ctrl->val == V4L2_EXPOSURE_AUTO) {
                orbbec_set_ctpu(state, CT_CONTROL_SELECT, IR_CONTROL_SELECT, CT_AE_MODE_CONTROL, CT_AE_AUTO_MODE, ct_ctl_len[CT_AE_MODE_CONTROL]);
            } else if(ctrl->val == V4L2_EXPOSURE_MANUAL) {
                orbbec_set_ctpu(state, CT_CONTROL_SELECT, IR_CONTROL_SELECT, CT_AE_MODE_CONTROL, CT_AE_MANUL_MODE, ct_ctl_len[CT_AE_MODE_CONTROL]);
            }
        }
        if (state->cam_type == ORB_CAM_DEPTH) {
            ret = orbbec_set_autoexposure(state, ctrl->val);
        }
        break;

    case V4L2_CID_EXPOSURE_ABSOLUTE:
        if (state->cam_type != ORB_CAM_COLOR) {
            ret = orbbec_set_exposure(state, ctrl->val);
        } else {
            orbbec_set_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_EXPOSURE_TIME_ABSOLUTE_CONTROL, ctrl->val, ct_ctl_len[CT_EXPOSURE_TIME_ABSOLUTE_CONTROL]);	
        }
        break;

    case V4L2_CID_GAMMA:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_GAMMA_CONTROL, ctrl->val, pu_ctl_len[PU_GAMMA_CONTROL]);	
        break;

    case V4L2_CID_HUE:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_HUE_CONTROL, ctrl->val, pu_ctl_len[PU_HUE_CONTROL]);	
        break;

    case V4L2_CID_SATURATION:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_SATURATION_CONTROL, ctrl->val, pu_ctl_len[PU_SATURATION_CONTROL]);	
        break;

    case V4L2_CID_SHARPNESS:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_SHARPNESS_CONTROL, ctrl->val, pu_ctl_len[PU_SHARPNESS_CONTROL]);	
        break;

    case V4L2_CID_WHITE_BALANCE_TEMPERATURE:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_WHITE_BALANCE_TEMPERATURE_CONTROL, ctrl->val, pu_ctl_len[PU_WHITE_BALANCE_TEMPERATURE_CONTROL]);	
        break;

    case V4L2_CID_AUTO_WHITE_BALANCE:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL, ctrl->val, pu_ctl_len[PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL]);	
        break;

    case V4L2_CID_POWER_LINE_FREQUENCY:
        orbbec_set_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_POWER_LINE_FREQUENCY_CONTROL, ctrl->val, pu_ctl_len[PU_POWER_LINE_FREQUENCY_CONTROL]);	
        break;
    
    case V4L2_CID_EXPOSURE_AUTO_PRIORITY:
        orbbec_set_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_AE_PRIORITY_CONTROL, ctrl->val, ct_ctl_len[CT_AE_PRIORITY_CONTROL]);	
        break;

    case V4L2_CID_FOCUS_ABSOLUTE:
        orbbec_set_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_FOCUS_ABSOLUTE_CONTROL, ctrl->val, ct_ctl_len[CT_FOCUS_ABSOLUTE_CONTROL]);	
        break;

    case ORBBEC_CAMERA_CID_SET_DATA:
        dev_dbg(&state->client->dev,"%s(): G2R set size \n",__func__);
        if (ctrl->p_new.p_u8) {
            memcpy(cmd, ctrl->p_new.p_u8, sizeof(struct orbbec_header)+8);
            if (cmd->header.len < sizeof(struct orbbec_header) ||
                cmd->header.len > G2R_RW_DATA_LEN) {
                dev_err(&state->client->dev, "%s(): invalid G2R set len=%u\n",
                        __func__, cmd->header.len);
                ret = -EINVAL;
                break;
            }
            dev_dbg(&state->client->dev, "%s(): G2R set opcode=%d, proid=%d\n",
                    __func__, cmd->header.code, cmd->set_imu_cmd.prop_code0);
            //save imu_fps
            if(cmd->header.code == 2 && cmd->set_imu_cmd.prop_code0 == 2021) {
                if (cmd->set_imu_cmd.value0 < ARRAY_SIZE(orb_imu_framerates)) {
                    state->imu_fps = orb_imu_framerates[cmd->set_imu_cmd.value0];
                    dev_dbg(&state->client->dev,"%s(): imu_fps=%d \n", __func__, state->imu_fps);
                } else {
                    dev_warn(&state->client->dev, "%s(): invalid imu fps index=%u\n",
                             __func__, cmd->set_imu_cmd.value0);
                }
            }  
            ret = sensor_write_data(state, (u8*)ctrl->p_new.p_u8, cmd->header.len);
        }
        break;

    case ORBBEC_CAMERA_CID_SET_DATA_LEN:
        if (ctrl->val) {
            get_data_len = ctrl->val;
            dev_dbg(&state->client->dev, "%s(): G2R set get data len= %d\n", __func__, get_data_len);
        }
        break;
    
    case ORBBEC_CAMERA_CID_RESET_DEVICE_LINK:
        orbbec_device_info_cache_invalidate(state);
        ret = orbbec_reset_device_link(state, 1);
        break;

    case ORBBEC_CAMERA_CID_PPS_TRIGGER:
        dev_dbg(&state->client->dev,"%s(): G2R set pps trigger\n", __func__);
        gpio_set_value(state->pps_gpios, 1);
        msleep (1);
        gpio_set_value(state->pps_gpios, 0);
        break;

    case ORBBEC_CAMERA_CID_RESET_DEVICE:
        dev_dbg(&state->client->dev,"%s(): G2R reset device\n", __func__);
        orbbec_device_info_cache_invalidate(state);
        ret = max9295d_set_orbbec_off(state, state->dser_link);
        msleep (3000);
        ret = max9295d_set_orbbec_on(state, state->dser_link);
        msleep (3000);
        dev_dbg(&state->client->dev,"%s(): G2R reset device finish\n", __func__);
        break;

    }

    mutex_unlock(&state->lock);

    return ret;
}

static int orb_g_volatile_ctrl(struct v4l2_ctrl *ctrl)
{
    struct orb *state = container_of(ctrl->handler, struct orb,
            ctrls.handler);
    struct orbbec_device_info_cache *cache;
    int16_t temp;
    int ret = 0;
    u16 reg;

    /* If the driver returns directly during the probe process. */
    if (orbbec_probing)
        return ret;

    dev_dbg(&state->client->dev, "%s(): ctrl: %s \n",
        __func__, ctrl->name);
    mutex_lock(&state->lock);

    switch (ctrl->id) {
    case V4L2_CID_GAIN:
        if (state->cam_type != ORB_CAM_COLOR) {
            orbbec_get_ctpu(state, PU_CONTROL_SELECT, IR_CONTROL_SELECT, PU_GAIN_CONTROL, &ctrl->val, pu_ctl_len[PU_GAIN_CONTROL]);
        } else {
            orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_GAIN_CONTROL, &ctrl->val, pu_ctl_len[PU_GAIN_CONTROL]);
        }	
        break;

    case V4L2_CID_BACKLIGHT_COMPENSATION:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_BACKLIGHT_COMPENSATION_CONTROL, &ctrl->val, pu_ctl_len[PU_BACKLIGHT_COMPENSATION_CONTROL]);
        break;

    case V4L2_CID_BRIGHTNESS:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_BRIGHTNESS_CONTROL, &temp, pu_ctl_len[PU_BRIGHTNESS_CONTROL]);
        ctrl->val = temp;
        break;	
    
    case V4L2_CID_CONTRAST:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_CONTRAST_CONTROL, &ctrl->val, pu_ctl_len[PU_CONTRAST_CONTROL]);
        break;	
    case V4L2_CID_EXPOSURE_AUTO:
        if(state->cam_type == ORB_CAM_DEPTH) {
            orbbec_get_autoexposure(state, &reg);
            if (reg == 1) ctrl->val = V4L2_EXPOSURE_AUTO;
            else if (reg == 0) ctrl->val = V4L2_EXPOSURE_MANUAL;
        } else {
            if(state->cam_type == ORB_CAM_COLOR) {
                orbbec_get_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_AE_MODE_CONTROL, &ctrl->val, ct_ctl_len[CT_AE_MODE_CONTROL]);
            } else {
                orbbec_get_ctpu(state, CT_CONTROL_SELECT, IR_CONTROL_SELECT, CT_AE_MODE_CONTROL, &ctrl->val, ct_ctl_len[CT_AE_MODE_CONTROL]);
            }
            if(ctrl->val == CT_AE_AUTO_MODE || ctrl->val == CT_AE_APERTURE_MODE)
                ctrl->val = V4L2_EXPOSURE_AUTO;
            else if(ctrl->val == CT_AE_MANUL_MODE || ctrl->val == CT_AE_SHUTTER_MODE)
                ctrl->val = V4L2_EXPOSURE_MANUAL;
        }
        break;

    case V4L2_CID_EXPOSURE_ABSOLUTE:
        if (state->cam_type != ORB_CAM_COLOR) {
            ret = orbbec_get_exposure(state, &ctrl->val);
        } else {
            ret = orbbec_get_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_EXPOSURE_TIME_ABSOLUTE_CONTROL, &ctrl->val, ct_ctl_len[CT_EXPOSURE_TIME_ABSOLUTE_CONTROL]);
        }
        break;

    case V4L2_CID_GAMMA:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_GAMMA_CONTROL, &ctrl->val, pu_ctl_len[PU_GAMMA_CONTROL]);	
        break;

    case V4L2_CID_HUE:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_HUE_CONTROL, &temp, pu_ctl_len[PU_HUE_CONTROL]);
        ctrl->val = temp;
        break;

    case V4L2_CID_SATURATION:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_SATURATION_CONTROL, &ctrl->val, pu_ctl_len[PU_SATURATION_CONTROL]);	
        break;

    case V4L2_CID_SHARPNESS:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_SHARPNESS_CONTROL, &ctrl->val, pu_ctl_len[PU_SHARPNESS_CONTROL]);	
        break;

    case V4L2_CID_WHITE_BALANCE_TEMPERATURE:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_WHITE_BALANCE_TEMPERATURE_CONTROL, &ctrl->val, pu_ctl_len[PU_WHITE_BALANCE_TEMPERATURE_CONTROL]);	
        break;

    case V4L2_CID_AUTO_WHITE_BALANCE:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL, &ctrl->val, pu_ctl_len[PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL]);	
        break;

    case V4L2_CID_POWER_LINE_FREQUENCY:
        orbbec_get_ctpu(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_POWER_LINE_FREQUENCY_CONTROL, &ctrl->val, pu_ctl_len[PU_POWER_LINE_FREQUENCY_CONTROL]);	
        break;

    case V4L2_CID_EXPOSURE_AUTO_PRIORITY:
        orbbec_get_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_AE_PRIORITY_CONTROL, &ctrl->val, ct_ctl_len[CT_AE_PRIORITY_CONTROL]);	
        break;

    case V4L2_CID_FOCUS_ABSOLUTE:
        orbbec_get_ctpu(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_FOCUS_ABSOLUTE_CONTROL, &ctrl->val, ct_ctl_len[CT_FOCUS_ABSOLUTE_CONTROL]);	
        break;

    case ORBBEC_CAMERA_CID_GET_VERSION_DATA:
        if (ctrl->p_new.p_u8) {
            ret = orbbec_get_version(state, ctrl->p_new.p_u8);	
        }
        break;

    case ORBBEC_CAMERA_CID_GET_IMU_FPS:
        if (ctrl->p_new.p_u32) {
            *ctrl->p_new.p_u32 = state->imu_fps;
        }
        break;

    case ORBBEC_CAMERA_CID_GET_IMU_DATA:
        if (ctrl->p_new.p_u8) {
            ret = orbbec_get_imu_data(state, ctrl->p_new.p_u8);		
        }
        break;
        
    case ORBBEC_CAMERA_CID_GET_DATA:
        dev_dbg(&state->client->dev,"%s(): G2R getdata\n",__func__);
        if (ctrl->p_new.p_u8) {
            ret = sensor_read_data(state, (u8*)ctrl->p_new.p_u8 , get_data_len);
        }
        break;

    case ORBBEC_CAMERA_CID_GET_PID_SN:
        dev_dbg(&state->client->dev,"%s(): G2R getpidsn\n",__func__);
        cache = state->device_info_cache;
        if (!cache) {
            ret = -ENODEV;
            goto error;
        }

        mutex_lock(&cache->lock);
        if (!cache->valid ||
            time_after_eq(jiffies, cache->updated_jiffies +
                          ORBBEC_DEVICE_INFO_CACHE_TIMEOUT)) {
            ret = orbbec_get_deviceinfo(state, &cache->device_info.vid,
                                        &cache->device_info.pid,
                                        &cache->device_info.sn,
                                        &cache->device_info.asic_sn);
            if (ret) {
                dev_err(&state->client->dev, "orbbec_get_deviceinfo err\n");
                mutex_unlock(&cache->lock);
                goto error;
            }

            cache->updated_jiffies = jiffies;
            cache->valid = true;
        }
        state->device_info.vid = cache->device_info.vid;
        state->device_info.pid = cache->device_info.pid;
        memcpy(state->device_info.sn, cache->device_info.sn,
               sizeof(state->device_info.sn));
        memcpy(state->device_info.asic_sn, cache->device_info.asic_sn,
               sizeof(state->device_info.asic_sn));
        if (ctrl->p_new.p_u8) {
            memcpy(ctrl->p_new.p_u8, &state->device_info,
                   sizeof(state->device_info));
        }
        mutex_unlock(&cache->lock);
        break;

    case ORBBEC_CAMERA_CID_GET_LINK_STATE:
        ret = state->deser_ops->get_link_state(state->dser_dev, state->dser_link, &ctrl->val);
        break;

    case ORBBEC_CAMERA_CID_GET_METADATA_PLACE:
        ctrl->val = state->embedded_metadata_height==1 ? 0 : 1;
        break;
    case ORBBEC_CAMERA_CID_GET_GMSL_STATUS:
        if (ctrl->p_new.p_u8) {
            orbbec_get_gmsl_status(state, ctrl->p_new.p_u8);
        }
        break;
    }
error:
    mutex_unlock(&state->lock);

    return ret;
}

static const struct v4l2_ctrl_ops orb_ctrl_ops = {
    .s_ctrl	= orb_s_ctrl,
    .g_volatile_ctrl = orb_g_volatile_ctrl,
};

static const struct v4l2_ctrl_config g2r_ctrl_get_imu_fps = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_IMU_FPS,
    .name = "GET_IMU_FPS",
    .type = V4L2_CTRL_TYPE_U32,
    .dims = {1},
    .elem_size = sizeof(u32),
    .min = 0,
    .max = 0xFFFFFFFF,
    .def = 0,
    .step = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_READ_ONLY,
};	
    
static const struct v4l2_ctrl_config g2r_ctrl_set_data = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_SET_DATA,
    .name = "G2R_W",
    .type = V4L2_CTRL_TYPE_U8,
    .dims = {G2R_RW_DATA_LEN},
    .elem_size = sizeof(u8),
    .min = 0,
    .max = 0xFFFFFFFF,
    .def = 240,
    .step = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE,
};	

static const struct v4l2_ctrl_config g2r_ctrl_set_datalen = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_SET_DATA_LEN,
    .name = "SET G2R_R LEN",
    .type = V4L2_CTRL_TYPE_INTEGER,
    .min = 0,
    .max = 256,
    .step = 1,
    .def = 256,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE,
};	

static const struct v4l2_ctrl_config g2r_ctrl_reset_device_link = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_RESET_DEVICE_LINK,
    .name = "G2R_RESET_DEVICE_LINK",
    .type = V4L2_CTRL_TYPE_BOOLEAN,
    .min = 0,
    .max = 1,
    .step = 1,
    .def = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE,
};

static const struct v4l2_ctrl_config g2r_ctrl_reset_device = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_RESET_DEVICE,
    .name = "G2R_RESET_DEVICE",
    .type = V4L2_CTRL_TYPE_BOOLEAN,
    .min = 0,
    .max = 1,
    .step = 1,
    .def = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE,
};

static const struct v4l2_ctrl_config g2r_ctrl_get_version_data = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_VERSION_DATA,
    .name = "G2R_GET_VERSION",
    .type = V4L2_CTRL_TYPE_U8,
    .dims = {G2R_GET_VERSION_DATA_LEN},
    .elem_size = sizeof(u8),
    .min = 0,
    .max = 0xFFFFFFFF,
    .def = 240,
    .step = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_READ_ONLY,
};

static const struct v4l2_ctrl_config g2r_ctrl_get_data = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_DATA,
    .name = "G2R_R",
    .type = V4L2_CTRL_TYPE_U8,
    .dims = {G2R_RW_DATA_LEN},
    .elem_size = sizeof(u8),
    .min = 0,
    .max = 0xFFFFFFFF,
    .def = 1,
    .step = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_READ_ONLY,
};
static const struct v4l2_ctrl_config g2r_ctrl_get_pid_sn = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_PID_SN,
    .name = "G2R_R_PID_SN",
    .type = V4L2_CTRL_TYPE_U8,
    .dims = {sizeof(struct orbbec_device_info)},
    .elem_size = sizeof(u8),
    .min = 0,
    .max = 0xFFFFFFFF,
    .def = 1,
    .step = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE |V4L2_CTRL_FLAG_READ_ONLY,
};

static const struct v4l2_ctrl_config g2r_ctrl_get_imu_data = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_IMU_DATA,
    .name = "G2R_GET_IMU_DATA",
    .type = V4L2_CTRL_TYPE_U8,
    .dims = {G2R_I2C_RESPONSE_HEARD_LEN + G2R_GET_IMU_DATA_LEN * G2R_IMU_STOCK_MAX_SIZE},
    .elem_size = sizeof(u8),
    .min = 0,
    .max = 0xFFFFFFFF,
    .def = 240,
    .step = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_READ_ONLY,
};

static const struct v4l2_ctrl_config g2r_ctrl_pps_trigger = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_PPS_TRIGGER,
    .name = "G2R_PPS_TRIGGER",
    .type = V4L2_CTRL_TYPE_BOOLEAN,
    .min = 0,
    .max = 1,
    .step = 1,
    .def = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE,
};

static const struct v4l2_ctrl_config g2r_ctrl_get_link_state = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_LINK_STATE,
    .name = "GET_LINK_STATE",
    .type = V4L2_CTRL_TYPE_INTEGER,
    .min = 0,
    .max = 1,
    .step = 1,
    .def = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_READ_ONLY,
};

static const struct v4l2_ctrl_config g2r_ctrl_get_metadata_place = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_METADATA_PLACE,
    .name = "GET_METADATA_PLACE",
    .type = V4L2_CTRL_TYPE_INTEGER,
    .min = 0,
    .max = 1,
    .step = 1,
    .def = 0,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_READ_ONLY,
};

static const struct v4l2_ctrl_config g2r_ctrl_get_gmsl_status = {
    .ops = &orb_ctrl_ops,
    .id = ORBBEC_CAMERA_CID_GET_GMSL_STATUS,
    .name = "GET_GMSL_STATUS",
    .type = V4L2_CTRL_TYPE_U8,
    .dims = {sizeof(struct v4l2_gmsl_status)},
    .elem_size = sizeof(u8),
    .min = 0,
    .max = 0xFFFFFFFF,
    .def = 0,
    .step = 1,
    .flags = V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_READ_ONLY,
};

static int orb_set_flags(uint8_t info)
{
    switch (info) {
    case 3:
        return V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE;
    case 2:
        return V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE | V4L2_CTRL_FLAG_WRITE_ONLY;
    case 1:
        return V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE | V4L2_CTRL_FLAG_READ_ONLY;
    default:
        return V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE;
    }
}

static int __orbbec_ctrl_data_validate(void *data,
                                       const char *ctrl_name,
                                       const char *module_tag,
                                       uint8_t *len_ptr,
                                       int *min_ptr,
                                       int *max_ptr,
                                       int *step_ptr,
                                       int *def_ptr)
{

    if (!data || !ctrl_name || !module_tag || !len_ptr || !min_ptr || !max_ptr || !step_ptr || !def_ptr) {
        pr_err("[ORBBEC %s] Invalid input: data=%p, ctrl_name=%s\n",
               module_tag, data, ctrl_name ? ctrl_name : "NULL");
        return -EINVAL;
    }

    if (*len_ptr == 0) {
        pr_warn("[ORBBEC %s] %s: invalid len=%u, reset to default 4\n",
                module_tag, ctrl_name, *len_ptr);
        *len_ptr = 4;
    }

    if (*min_ptr > *max_ptr) {
        pr_err("[ORBBEC %s] %s: invalid range (min=%d > max=%d), reset to min=0, max=100\n",
               module_tag, ctrl_name, *min_ptr, *max_ptr);
        *min_ptr = 0;
        *max_ptr = 100;
    }

    if (*step_ptr == 0 || *step_ptr > (*max_ptr - *min_ptr)) {
        pr_warn("[ORBBEC %s] %s: invalid step=%d (max-min=%d), reset to 1\n",
                module_tag, ctrl_name, *step_ptr, *max_ptr - *min_ptr);
        *step_ptr = 1;
    }

    if (*def_ptr < *min_ptr || *def_ptr > *max_ptr) {
        pr_warn("[ORBBEC %s] %s: invalid def=%d (out of [%d, %d]), reset to min=%d\n",
                module_tag, ctrl_name, *def_ptr, *min_ptr, *max_ptr, *min_ptr);
        *def_ptr = *min_ptr;
    }

    pr_debug("[ORBBEC %s] %s: validate success, final params - len=%u, min=%d, max=%d, step=%d, def=%d\n",
             module_tag, ctrl_name, *len_ptr, *min_ptr, *max_ptr, *step_ptr, *def_ptr);
    return 0;
}

static int orbbec_ctpu_data_validate(struct ctpu_data *data, const char *ctrl_name)
{
    if (!data) return -EINVAL;
    return __orbbec_ctrl_data_validate(data, ctrl_name, "CTPU",
                                       &data->len, &data->min, &data->max,
                                       &data->step, &data->def);
}

static int orbbec_xu_data_validate(struct xu_data *xu_data, const char *ctrl_name)
{
    uint8_t len = 4;
    if (!xu_data) return -EINVAL;
    return __orbbec_ctrl_data_validate(xu_data, ctrl_name, "XU",
                                       &len, &xu_data->min_xu, &xu_data->max_xu,
                                       &xu_data->step_xu, &xu_data->def_xu);
}

int orb_ctrl_init(struct orb *state)
{
    const struct v4l2_ctrl_ops *ops = &orb_ctrl_ops;
    struct orb_ctrls *ctrls = &state->ctrls;
    struct v4l2_ctrl_handler *hdl = &ctrls->handler;
    struct v4l2_subdev *sd = &state->sensor.sd.subdev;
    struct ctpu_data *ctpu_data_t = devm_kzalloc(&state->client->dev, sizeof(struct ctpu_data), GFP_KERNEL);
    struct xu_data *xu_data_t = devm_kzalloc(&state->client->dev, sizeof(struct xu_data), GFP_KERNEL);
    int ret, sel;

    ret = v4l2_ctrl_handler_init(hdl, ORB_N_CONTROLS);
    if (ret < 0) {
        v4l2_err(sd, "cannot init ctrl handler (%d)\n", ret);
        goto err_ctl;
    }

    if(state->device_info.pid == ORBBEC_BOOT_PID){
        dev_info(&state->client->dev, "Camera PID 0x%04x is bootloader PID, skip to custom_ctl init\n", state->device_info.pid);
        goto custom_ctl;
    }

    /* Total gain */
    if (state->cam_type == ORB_CAM_COLOR)
        sel = RGB_CONTROL_SELECT;
    else
        sel = IR_CONTROL_SELECT;
    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, sel, PU_GAIN_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_CONTROL_SELECT");
    pu_ctl_len[PU_GAIN_CONTROL] = ctpu_data_t->len;
    ctrls->gain = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_GAIN,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->gain)
        ctrls->gain->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_BACKLIGHT_COMPENSATION_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_BACKLIGHT_COMPENSATION_CONTROL");
    pu_ctl_len[PU_BACKLIGHT_COMPENSATION_CONTROL] = ctpu_data_t->len;
    ctrls->backlight = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_BACKLIGHT_COMPENSATION,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->backlight)
        ctrls->backlight->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_BRIGHTNESS_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_BRIGHTNESS_CONTROL");
    pu_ctl_len[PU_BRIGHTNESS_CONTROL] = ctpu_data_t->len;
    ctrls->brightness = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_BRIGHTNESS,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->brightness)
        ctrls->brightness->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_CONTRAST_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_CONTRAST_CONTROL");
    pu_ctl_len[PU_CONTRAST_CONTROL] = ctpu_data_t->len;
    ctrls->contrast = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_CONTRAST,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->contrast)
        ctrls->contrast->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_AE_MODE_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "CT_AE_MODE_CONTROL");
    ct_ctl_len[CT_AE_MODE_CONTROL] = ctpu_data_t->len;
    ctrls->auto_exp = v4l2_ctrl_new_std_menu(hdl, ops, V4L2_CID_EXPOSURE_AUTO,
            V4L2_EXPOSURE_MANUAL, ~((1 << V4L2_EXPOSURE_AUTO) | (1 << V4L2_EXPOSURE_MANUAL)), V4L2_EXPOSURE_AUTO);
    if (ctrls->auto_exp)
        ctrls->auto_exp->flags |= V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE;

    /* Exposure time: V4L2_CID_EXPOSURE_ABSOLUTE default unit: 100 us. */
    if (state->cam_type != ORB_CAM_COLOR) {
        orbbec_get_exposure_init(state,xu_data_t);
        orbbec_xu_data_validate(xu_data_t, "XU_EXPOSURE_TIME_ABSOLUTE_CONTROL");
        ctrls->exposure = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_EXPOSURE_ABSOLUTE,
                    xu_data_t->min_xu, xu_data_t->max_xu, xu_data_t->step_xu, xu_data_t->def_xu);
    } else {
        orbbec_get_ctpu_init(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_EXPOSURE_TIME_ABSOLUTE_CONTROL, ctpu_data_t);
        orbbec_ctpu_data_validate(ctpu_data_t, "CT_EXPOSURE_TIME_ABSOLUTE_CONTROL");
        ct_ctl_len[CT_EXPOSURE_TIME_ABSOLUTE_CONTROL] = ctpu_data_t->len;
        ctrls->exposure = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_EXPOSURE_ABSOLUTE,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    }
    if (ctrls->exposure) {
        ctrls->exposure->flags |= V4L2_CTRL_FLAG_VOLATILE | V4L2_CTRL_FLAG_EXECUTE_ON_WRITE;
        /* override default int type to u32 to match SKU & UVC */
        //ctrls->exposure->type = V4L2_CTRL_TYPE_U32;
    }

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_GAMMA_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_GAMMA_CONTROL");
    pu_ctl_len[PU_GAMMA_CONTROL] = ctpu_data_t->len;
    ctrls->gamma = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_GAMMA,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->gamma)
        ctrls->gamma->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_HUE_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_HUE_CONTROL");
    pu_ctl_len[PU_HUE_CONTROL] = ctpu_data_t->len;
    ctrls->hue = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_HUE,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->hue)
        ctrls->hue->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_SATURATION_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_SATURATION_CONTROL");
    pu_ctl_len[PU_SATURATION_CONTROL] = ctpu_data_t->len;
    ctrls->saturation = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_SATURATION,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->saturation)
        ctrls->saturation->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_SHARPNESS_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_SHARPNESS_CONTROL");
    pu_ctl_len[PU_SHARPNESS_CONTROL] = ctpu_data_t->len;
    ctrls->sharpness = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_SHARPNESS,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->sharpness)
        ctrls->sharpness->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_WHITE_BALANCE_TEMPERATURE_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_WHITE_BALANCE_TEMPERATURE_CONTROL");
    pu_ctl_len[PU_WHITE_BALANCE_TEMPERATURE_CONTROL] = ctpu_data_t->len;
    ctrls->whitebalance = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_WHITE_BALANCE_TEMPERATURE,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->whitebalance)
        ctrls->whitebalance->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL");
    pu_ctl_len[PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL] = ctpu_data_t->len;
    ctrls->autowhitebalance = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_AUTO_WHITE_BALANCE,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->autowhitebalance)
        ctrls->autowhitebalance->flags = orb_set_flags(ctpu_data_t->info);

    orbbec_get_ctpu_init(state, PU_CONTROL_SELECT, RGB_CONTROL_SELECT, PU_POWER_LINE_FREQUENCY_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "PU_POWER_LINE_FREQUENCY_CONTROL");
    pu_ctl_len[PU_POWER_LINE_FREQUENCY_CONTROL] = ctpu_data_t->len;
    ctrls->powerlinefreq = v4l2_ctrl_new_std_menu(hdl, ops, V4L2_CID_POWER_LINE_FREQUENCY,
                    ctpu_data_t->max, ~((1 << V4L2_CID_POWER_LINE_FREQUENCY_AUTO) |
                    (1 << V4L2_CID_POWER_LINE_FREQUENCY_60HZ) | (1 << V4L2_CID_POWER_LINE_FREQUENCY_50HZ) | 
                    (1 << V4L2_CID_POWER_LINE_FREQUENCY_DISABLED)), ctpu_data_t->def);
    if (ctrls->powerlinefreq)
        ctrls->powerlinefreq->flags = orb_set_flags(ctpu_data_t->info);
    
    orbbec_get_ctpu_init(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_AE_PRIORITY_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "CT_AE_PRIORITY_CONTROL");
    ct_ctl_len[CT_AE_PRIORITY_CONTROL] = ctpu_data_t->len;
    ctrls->aepriority = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_EXPOSURE_AUTO_PRIORITY,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->aepriority)
        ctrls->aepriority->flags = orb_set_flags(ctpu_data_t->info);

    /*
    orbbec_get_ctpu_init(state, CT_CONTROL_SELECT, RGB_CONTROL_SELECT, CT_FOCUS_ABSOLUTE_CONTROL, ctpu_data_t);
    orbbec_ctpu_data_validate(ctpu_data_t, "CT_FOCUS_ABSOLUTE_CONTROL");
    ct_ctl_len[CT_FOCUS_ABSOLUTE_CONTROL] = ctpu_data_t->len;
    ctrls->focus_absolute = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_FOCUS_ABSOLUTE,
                    ctpu_data_t->min, ctpu_data_t->max, ctpu_data_t->step, ctpu_data_t->def);
    if (ctrls->focus_absolute)
        ctrls->focus_absolute->flags = orb_set_flags(ctpu_data_t->info);
    */

    if (hdl->error) {
        v4l2_err(sd, "error creating controls (%d)\n", hdl->error);
        ret = hdl->error;
        v4l2_ctrl_handler_free(hdl);
        goto err_ctl;
    }
    /*
    //During the initialization of the V4L2 device, the setup control will be set to the default values of the current control parameters.
    ret = v4l2_ctrl_handler_setup(hdl);
    if (ret < 0) {
        dev_err(&state->client->dev,
            "failed to set default values for controls\n");
        v4l2_ctrl_handler_free(hdl);
        return ret;
    }
    */
custom_ctl:
    ctrls->set_date = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_set_data, NULL);
    ctrls->set_datelen = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_set_datalen, NULL);
    ctrls->reset_device_link = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_reset_device_link, NULL);
    ctrls->reset_device = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_reset_device, NULL);
    ctrls->pps_trigger = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_pps_trigger, NULL);
    ctrls->get_link_state = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_link_state, NULL);
    ctrls->get_date = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_data, NULL);
    ctrls->get_pid_sn = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_pid_sn, NULL);
    ctrls->get_imu_fps = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_imu_fps, NULL);
    ctrls->get_version = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_version_data , NULL);
    ctrls->get_imu_data = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_imu_data, NULL);
    ctrls->get_metadata_place = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_metadata_place, NULL);
    ctrls->get_gmsl_status = v4l2_ctrl_new_custom(hdl,&g2r_ctrl_get_gmsl_status, NULL);

    state->sensor.sd.subdev.ctrl_handler = hdl;

err_ctl:
    devm_kfree(&state->client->dev, xu_data_t);
    devm_kfree(&state->client->dev, ctpu_data_t);

    return 0;
}
