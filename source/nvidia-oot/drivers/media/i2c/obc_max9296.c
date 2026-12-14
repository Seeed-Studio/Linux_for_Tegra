// SPDX-License-Identifier: GPL-2.0
/*
 * max9296a.c - max9296a IO Expander driver
 *
 * Copyright (c) 2016-2023, NVIDIA CORPORATION & AFFILIATES. All Rights Reserved.
 */

/* #define DEBUG */

#include <nvidia/conftest.h>

#include <linux/seq_file.h>
#include <linux/debugfs.h>
#include <media/camera_common.h>
#include <linux/module.h>
#include <linux/gpio.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/of_device.h>

#include <media/obc_max9296.h>



/*
 Programming Steps - Video Data Path
Configuring the forward video path from the GMSL2 quad deserializer consists of four basic programming steps:
 1. Link Initialization
 2. Video Pipe Selection
 3. Video Pipe to MIPI Controller Mapping
 4. MIPI PHY Settings
*/

/*-----------------------------------------------------------------------------------------------
 * 4. MIPI PHY Settings
 *----------------------------------------------------------------------------------------------*/
#define MAX9296_DST_CSI_MODE_ADDR 0x330 //MIPI PHY Mode Select Register: 2x4 mode, 1x4 mode, 4x2 mode

#define MAX9296_PWDN_PHYS_ADDR   0x332  //MIPI PHY Enable Register: MIPI PHY 0~3, 0 = PHY in standby, 1 = PHY enabled
#define ALLPHYS_NOSTDBY          0xF0 

#define MAX9296_LANE_MAP1_ADDR   0x333 //MIPI PHY 0&1 Lane Mapping Register
#define MAX9296_LANE_MAP2_ADDR   0x334 //MIPI PHY 3&2 Lane Mapping Register
#define MAX9296_LANE_POLA1_ADDR  0x335 //MIPI PHY 0&1 Lane Polarity Register
#define MAX9296_LANE_POLA2_ADDR  0x336 //MIPI PHY 3&2 Lane Polarity Register

#define MAX9296_LANE_CTRL0_ADDR  0x40A //MIPI PHY 0 Lane Count / C-PHY enable Register
#define MAX9296_LANE_CTRL1_ADDR  0x44A //MIPI PHY 1 Lane Count / C-PHY enable Register
#define MAX9296_LANE_CTRL2_ADDR  0x48A //MIPI PHY 2 Lane Count / C-PHY enable Register
#define MAX9296_LANE_CTRL3_ADDR  0x4CA //MIPI PHY 3 Lane Count / C-PHY enable Register

#define MAX9296_PHY0_CLK_ADDR 	 0x31D //MIPI PHY 0 DPLL Freq Register
#define MAX9296_PHY1_CLK_ADDR 	 0x320 //MIPI PHY 1 DPLL Freq Register
#define MAX9296_PHY2_CLK_ADDR 	 0x323 //MIPI PHY 2 DPLL Freq Register
#define MAX9296_PHY3_CLK_ADDR 	 0x326 //MIPI PHY 2 DPLL Freq Register

// #define MAX9296_CSI_OUT_EN      0x40B //CSI_OUT_EN: CSI output enabled, en:0x2, dis:0x0

#define MAX9296_LANE_CTRL_MAP(num_lanes) \
    (((num_lanes - 1) << 6))

/*-----------------------------------------------------------------------------------------------
 * 3. Video Pipe to MIPI Controller Mapping
 *----------------------------------------------------------------------------------------------*/
#define MAX9296_TX11_PIPE_X_EN_ADDR   0x40B //Mapping Enable Low Byte, 0~7
#define MAX9296_TX11_PIPE_X_EN_H_ADDR 0x40C //Mapping Enable High Byte, 8~15

#define MAX9296_PIPE_X_SRC_0_MAP_ADDR 0x40D //MAP_SRC_0 Register: VC+DT
#define MAX9296_PIPE_X_DST_0_MAP_ADDR 0x40E //MAP_DES_0 Register: VC+DT
#define MAX9296_PIPE_X_SRC_1_MAP_ADDR 0x40F //MAP_SRC_1 Register: VC+DT
#define MAX9296_PIPE_X_DST_1_MAP_ADDR 0x410 //MAP_DES_1 Register: VC+DT
#define MAX9296_PIPE_X_SRC_2_MAP_ADDR 0x411 //MAP_SRC_2 Register: VC+DT
#define MAX9296_PIPE_X_DST_2_MAP_ADDR 0x412 //MAP_DES_2 Register: VC+DT
#define MAX9296_PIPE_X_SRC_3_MAP_ADDR 0x413 //MAP_SRC_3 Register: VC+DT
#define MAX9296_PIPE_X_DST_3_MAP_ADDR 0x414 //MAP_DES_3 Register: VC+DT

#define MAX9296_TX45_PIPE_X_DST_CTRL_ADDR  0x42D //MAP Destination Controller Register: 0~3
#define MAX9296_TX45_PIPE_X_DST_CTRL2_ADDR 0x42E //MAP Destination Controller Register: 4~7

#define MAX9296_BACKTOP1_ADDR 			   0x308 //bit[4:7]CSIPLL_LOCK
#define MAX9296_CSIPLL_LOCK_BIT 		   (3 << 5) //bit[4:7]CSIPLL_LOCK

#define MAX9296_MIPI_PHY9_ADDR 			   0x339 //bit[0] overflow error
#define MAX9296_MIPI_PHY10_ADDR 		   0x33A //bit[0] underflow error
#define MAX9296_MIPI_PHY_STATUS_BIT  	   (1 << 0)

#define MAX9296_DEC_ERR_FLG_ADDR 		   0x1B //bit[0:1] LinkA/B decoder error flag
#define MAX9296_DEC_ERR_FLG_BIT 		   (1 << 0) //bit[0] LinkA decoder error flag
#define MAX9296_DEC_ERR_A_ADDR 		   	   0x22 //bit[0:7] decoder error detect
#define MAX9296_DEC_ERR_B_ADDR 		   	   0x23 //bit[0:7] decoder error detect

#define MAX9296_INTR5_FLG_ADDR 		   	   0x1D //bit[0] interrupt 5 flag
#define MAX9296_LINKA_EOM_ERR_FLG_BIT 	   (1 << 6) //bit[6] EOM error flag
//--------------------------------------------------------------------
// others
#define MAX9296_PIPE_X_ST_SEL_ADDR  0x50 //RX packets with selected stream ID, add b7: RX_CRC_EN

#define MAX9296_REG1_ADDR  0x01   //REG 1
#define MAX9296_CTRL0_ADDR 0x10   //get link status
#define MAX9296_CTRL2_ADDR 0x12
#define CTRL0_RESET_ALL     0x80  //b[7]: 1->RESET_ALL, Chip reset
#define CTRL0_RESET_LINK    0x40  //b[6]: reset link
#define CTRL0_RESET_ONESHOT 0x20  //b[5]: reset oneshot, keep register
#define CTRL0_LINK_SPLITTER_MODE 0x3 //Enable plitter mode
#define CTRL0_REG_ENABLE 	0x4 //Enable VDD LDO regulator

#define MAX9296_CTRL3_ADDR 0x13 	//get link status
#define CTRL3_LINK_LOCKED  0x08 	//b[3], GMSL2 link locked
#define CTRL3_ERRB_ASSERTED  0x04 	//b[2], GMSL2 ERRB pin asserted

#define MAX9296_LINK_RESET_ADDR 0x10
/*-----------------------------------------------------------------------------------------------
 * data defines
 *----------------------------------------------------------------------------------------------*/
/* MIPI PHY Mode Select */
#define MAX9296_CSI_MODE_4X2 0x1  //4x2lanes
#define MAX9296_CSI_MODE_1X4 0x2
#define MAX9296_CSI_MODE_2X4 0x4  //2x4lanes

//----------------------------------------------------------
#define MAX9296_MAX_PIPES	4
#define MAX9296_MAX_LINKS   2

#define MAX9295D_MAX_PIPES	4

#define SER_PIPE_PCLK_DET_BIT  		    (1<<7)
#define SER_PIPE_DRIFT_ERR_BIT  	    (1<<6)
#define SER_PIPE_OVERFLOW_BIT  		    (1<<5)

#define DESER_PIPE_VID_LOCK_BIT  		(1<<6)
#define DESER_PIPE_PKT_DET_BIT  	    (1<<5)

#define DESER_PIPE_LINE_CRC_BIT  		(1<<7)

#define MAX9296_DISABLE_SOFTWARE_OVERRIDE	0x20
//----------------------------------------------------------
#define SERI_DEFAULT_I2C_ADDRESS    0x40

//----------------------------------------------------------
#define TO_SERI_ADDR(A)	(priv->seri_start_addr + (A))
#define TO_SNR_ADDR(A)	(priv->snr_proxy_addr + (A))

static const u16 g_ser_pipe_status_addr_tab[MAX9295D_MAX_PIPES] = {0x102, 0x10A, 0x112, 0x11A};
static const u16 g_deser_pipe_status_addr_tab[MAX9296_MAX_PIPES] = {0x108, 0x11A, 0x12C, 0x13E};
static const u16 g_deser_pipe_crc_status_addr_tab[MAX9296_MAX_PIPES] = {0x100, 0x112, 0x124, 0x136};

struct cam_status_bits {
    // SER (transmitter) status bits
    __u64 pclk_undetected;
    __u64 drift_err;
    __u64 overflow;
    // DESER (receiver) status bits
    __u64 vid_unlock;
    __u64 pkt_undetected;
    // CRC status bits
    __u64 line_crc_err;
};

static const struct cam_status_bits g_cam_status_map[ORB_CAM_TYPE_COUNT] = {
    [ORB_CAM_DEPTH] = {
        .pclk_undetected = GMSL_STATUS_SER_DEPTH_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_DEPTH_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_DEPTH_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_DEPTH_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_DEPTH_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_DEPTH_PIPE_LINE_CRC_ERR,
    },
    [ORB_CAM_COLOR] = {
        .pclk_undetected = GMSL_STATUS_SER_COLOR_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_COLOR_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_COLOR_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_COLOR_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_COLOR_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_COLOR_PIPE_LINE_CRC_ERR,
    },
    [ORB_CAM_IR_L] = {
        .pclk_undetected = GMSL_STATUS_SER_IR_L_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_IR_L_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_IR_L_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_IR_L_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_IR_L_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_IR_L_PIPE_LINE_CRC_ERR,
    },
    [ORB_CAM_IR_R] = {
        .pclk_undetected = GMSL_STATUS_SER_IR_R_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_IR_R_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_IR_R_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_IR_R_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_IR_R_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_IR_R_PIPE_LINE_CRC_ERR,
    },
};

//--------------------------------------------------------------------------------------
struct index_reg_8 {
    u8 source;
    u16 addr;
    u8 val;
};

struct max9296a {
    struct mutex lock;
    struct i2c_client *i2c_client;
    struct regmap *regmap;
    u8 csi_mode;
    u8 num_lanes;
    u8 mipi_rate;
    u8 links_map;
    u8 links_init_flag;
    u8 pipes_map;
    u8 index;
    u8 deser_addr; //deser address
    u8 seri_start_addr; //serializer start address
    u8 snr_proxy_addr;  // sensor proxy address
    u8 snr_real_addr;   // sensor real address
    u8 link_mask;   // sensor real address
    int reset_gpio;
    int fsync_mfp_x;
    int pps_mfp_x;
    int vdd_supply_1v2;
    int splitter_enabled;
};

//--------------------------------------------------------------------------------------
static int __max9296a_reg_write(struct max9296a *priv, u16 addr, u8 val)
{
    int err, retry;

    for (retry = 0; retry < ORBBEC_I2C_RETRY_CNT; retry++) {
        err = regmap_write(priv->regmap, addr, val);
        if (err == 0) {
            dev_dbg(&priv->i2c_client->dev, "[dser 0x%02x] i2c wr: 0x%04x = 0x%02x\n", priv->i2c_client->addr, addr, val);
            usleep_range(100, 150);
            return 0;
        }
		dev_err(&priv->i2c_client->dev, "max9296 write reg 0x%04x = %02x fail, err=%d, retry=%d\n", addr, val, err, retry);
        usleep_range(MAX9296A_RETRY_DELAY_US, MAX9296A_RETRY_DELAY_US + 50);
    }
    dev_err(&priv->i2c_client->dev, "max9296 write reg 0x%04x = %02x fail, err=%d\n", addr, val, err);
    return err;
}

static int __max9296a_reg_read(struct max9296a *priv, u16 addr, u8 *val)
{
    unsigned int value;
    int err, retry;

    for (retry = 0; retry < ORBBEC_I2C_RETRY_CNT; retry++) {
        err = regmap_read(priv->regmap, addr, &value);
        if (err == 0) {
            *val = value & 0xff;
            dev_dbg(&priv->i2c_client->dev, "[dser 0x%02x] i2c rd: 0x%04x = 0x%02x\n", priv->i2c_client->addr, addr, *val);
            usleep_range(100, 150);
            return 0;
        }
		dev_err(&priv->i2c_client->dev, "max9296 read reg 0x%04x fail, err=%d, retry=%d\n", addr, err, retry);
        usleep_range(MAX9296A_RETRY_DELAY_US, MAX9296A_RETRY_DELAY_US + 50);
    }
    *val = 0;
    dev_err(&priv->i2c_client->dev, "max9296 read reg 0x%04x fail, err=%d\n", addr, err);
    return err;
}

/**
 * max9296a_write_reg_with_addr - Write single register with I2C address
 * @dev: device handle
 * @i2c_addr: target I2C slave address
 * @addr: register address
 * @val: value to write
 * Return: 0 on success, error code on failure
 */
static int max9296a_write_reg_with_addr(struct device *dev, u8 i2c_addr, u16 addr, u8 val)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int err;

    if (priv == NULL || dev == NULL) {
        dev_err(dev, "%s: invalid parameters (priv=%p dev=%p)\n", __func__, priv, dev);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    priv->i2c_client->addr = i2c_addr;
    err = __max9296a_reg_write(priv, addr, val);
    priv->i2c_client->addr = priv->deser_addr;
    mutex_unlock(&priv->lock);

    return err;
}

/**
 * max9296a_write_tab_with_addr - Write register table with I2C address
 * @dev: device handle
 * @i2c_addr: target I2C slave address
 * @tab: register key-value pair array
 * @size: array length
 * Return: 0 on success, error code on failure (first failed item)
 */
static int max9296a_write_tab_with_addr(struct device *dev, u8 i2c_addr, struct max_reg_pair tab[], u16 size)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int i, err;

    if (priv == NULL || dev == NULL || tab == NULL || size == 0) {
        dev_err(dev, "%s: invalid parameters (priv=%p dev=%p tab=%p size=%d)\n",
                __func__, priv, dev, tab, size);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    priv->i2c_client->addr = i2c_addr;
    for (i = 0; i < size; i++) {
        err = __max9296a_reg_write(priv, tab[i].addr, tab[i].val);
        if (err != 0) {
            dev_err(dev, "%s: write tab reg 0x%04x (addr=0x%02x) failed after %d retries, err=%d\n",
                    __func__, tab[i].addr, i2c_addr, ORBBEC_I2C_RETRY_CNT, err);
            break;
        }
    }
    priv->i2c_client->addr = priv->deser_addr;
    mutex_unlock(&priv->lock);

    return err;
}

/**
 * max9296a_read_reg_with_addr - Read single register with I2C address
 * @dev: device handle
 * @i2c_addr: target I2C slave address
 * @addr: register address
 * @val: output pointer for read result
 * Return: 0 on success, error code on failure
 */
static int max9296a_read_reg_with_addr(struct device *dev, u8 i2c_addr, u16 addr, u8 *val)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int err;

    if (priv == NULL || dev == NULL || val == NULL) {
        dev_err(dev, "%s: invalid parameters (priv=%p dev=%p val=%p)\n",
                __func__, priv, dev, val);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    priv->i2c_client->addr = i2c_addr;
    err = __max9296a_reg_read(priv, addr, val);
    priv->i2c_client->addr = priv->deser_addr;
    mutex_unlock(&priv->lock);

    return err;
}

int max9296a_write_seri_reg(struct device *dev, u8 link_id, u16 addr, u8 val)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    return max9296a_write_reg_with_addr(dev, TO_SERI_ADDR(link_id), addr, val);
}
EXPORT_SYMBOL(max9296a_write_seri_reg);

int max9296a_write_seri_tab(struct device *dev, u8 link_id, struct max_reg_pair buf[], u16 size)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    return max9296a_write_tab_with_addr(dev, TO_SERI_ADDR(link_id), buf, size);
}
EXPORT_SYMBOL(max9296a_write_seri_tab);

int max9296a_write_sensor(struct device *dev, u8 link_id, void *data, u16 length)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    struct i2c_msg send_msg = {
        .addr = TO_SNR_ADDR(link_id),
        .flags = 0,
        .buf = (uint8_t*)data,
        .len = length,
    };
    int error;

    mutex_lock(&priv->lock);
    error = i2c_transfer(priv->i2c_client->adapter, &send_msg, 1);
    mutex_unlock(&priv->lock);
    if (error != 1) {
        dev_err(dev, "%s: err = %d: Link %d 0x%02x\n", __func__, error, link_id, TO_SNR_ADDR(link_id));
        return -EIO;
    }

    // dev_info(dev, "[snr] i2c wr: %x, %d\n", send_msg.addr, length);

    return 0;
}
EXPORT_SYMBOL(max9296a_write_sensor);

int max9296a_read_sensor(struct device *dev, u8 link_id, void *data, u16 length)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    struct i2c_msg recv_msg = {
        .addr = TO_SNR_ADDR(link_id),
        .flags = I2C_M_RD,
        .buf = data,
        .len = length,
    };
    int error;

    mutex_lock(&priv->lock);
    error = i2c_transfer(priv->i2c_client->adapter, &recv_msg, 1);
    // dev_info(dev, "orb: i2c read: %x, %d\n", client->addr, length);
    mutex_unlock(&priv->lock);
    if (error != 1) {
        dev_err(dev, "%s: err = %d: Link %d 0x%02x\n", __func__, error, link_id, TO_SNR_ADDR(link_id));
        return -EIO;
    }

    return 0;
}
EXPORT_SYMBOL(max9296a_read_sensor);

/**
 * max9296a_write_reg - Write single register
 * @dev: device handle
 * @addr: register address
 * @val: value to write
 * Return: 0 on success, error code on failure
 */
static int max9296a_write_reg(struct device *dev, u16 addr, u8 val)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int err;

    if (!dev || !priv || !priv->regmap) {
        dev_err(dev, "%s: invalid parameters (dev=%p priv=%p regmap=%p)\n",
                __func__, dev, priv, priv ? priv->regmap : NULL);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    err = __max9296a_reg_write(priv, addr, val);
    mutex_unlock(&priv->lock);

    if (addr == MAX9296_CTRL0_ADDR || addr == MAX9296_CTRL2_ADDR || addr == MAX9296_REG1_ADDR)
        msleep(200); /* delay to settle link */

    return err;
}

/**
 * max9296a_read_reg - Read single register
 * @dev: device handle
 * @addr: register address
 * @val: output pointer for read result
 * Return: 0 on success, error code on failure
 */
static int max9296a_read_reg(struct device *dev, u16 addr, u8 *val)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int err;

    if (!dev || !priv || !priv->regmap || !val) {
        dev_err(dev, "%s: invalid parameters (dev=%p priv=%p regmap=%p val=%p)\n",
                __func__, dev, priv, priv ? priv->regmap : NULL, val);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    err = __max9296a_reg_read(priv, addr, val);
    mutex_unlock(&priv->lock);

    return err;
}

static int max9296a_set_registers(struct device *dev, struct max_reg_pair *map, u16 count)
{
    int err = 0;
    u16 i;

    for (i = 0; i < count; i++) {
        err = max9296a_write_reg(dev, map[i].addr, map[i].val);
        if (err != 0)
            break;
    }

    return err;
}

#if 0
static int max9296a_write_table(struct device *dev, const struct index_reg_8 table[], u16 size)
{
    int ret, retry = 5, i = 0;

    for (i = 0; i < size; i++) {
        ret = max9296a_write_reg_with_addr(dev, table[i].source, table[i].addr, table[i].val);
        if (ret) {
            retry--;
            if (retry == 0)
                return -1;
            dev_warn(dev, "max9296a wr tab: retry = %d\n", retry);
            msleep(20);
            continue;
        }
        if (0x0000 == table[i].addr || 0x0010 == table[i].addr)
            msleep(200);
        retry = 5;
    }
    return 0;
}
#endif

static int max9295d_set_src_id(struct device *dev, int index)
{
    u8 tx_src_id[] = {
        0x7B, 0x30, //CFGI INFOFR
        0x83, 0x30, //CFGL SPI
        0x8B, 0x30, //CFGC CC
        0x93, 0x30, //CFGL GPIO
        0x9B, 0x30, 
        0xA3, 0x30, //CFGL IIC_X
        0xAB, 0x30, //CFGL IIC_Y
    };

    int i, err;
    struct max9296a *priv = dev_get_drvdata(dev);

    for (i = 0; i < ARRAY_SIZE(tx_src_id); i += 2) {
        /* update address overrides */
        tx_src_id[i+1] += index + 1;
        err = max9296a_write_reg_with_addr(dev, TO_SERI_ADDR(index), tx_src_id[i], tx_src_id[i+1]);
        if(err)
            break;
    }

    dev_info(dev, "%s: done, err=%d\n", __func__, err);

    return err;
}

u8 max9296a_get_link_map(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    return priv->links_map;
}
EXPORT_SYMBOL(max9296a_get_link_map);

u8 max9296a_get_link_init_flag(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    return priv->links_init_flag;
}
EXPORT_SYMBOL(max9296a_get_link_init_flag);

void max9296a_set_link_init_flag(struct device *dev, u8 link)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    priv->links_init_flag &= ~(1 << link);
}
EXPORT_SYMBOL(max9296a_set_link_init_flag);

int max9296a_reset_oneshot(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int err = 0;

    if (priv->splitter_enabled) {

        /* if splitter enabled, don't reset oneshot */
        return err;

        if(priv->vdd_supply_1v2 == 1) {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, CTRL0_RESET_ONESHOT|CTRL0_LINK_SPLITTER_MODE|CTRL0_REG_ENABLE);
        }else {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, CTRL0_RESET_ONESHOT|CTRL0_LINK_SPLITTER_MODE);
        }
    } else {
        if(priv->vdd_supply_1v2 == 1) {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, 0x31|CTRL0_REG_ENABLE);  //autolink mode
        }else {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, 0x31);  //autolink mode
        }
    }

    return err;
}
EXPORT_SYMBOL(max9296a_reset_oneshot);

#if 1
#if 0
/* Video channel is locked and outputting valid video data */
u8 max9296a_check_video_channel_lock(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    u16 addr_tab[8] = {0x01DC, 0x01FC, 0x021C, 0x023C}; //, 0x025C, 0x027C, 0x029C, 0x02BC}; //pipe 0~7
    int i, ret;
    u8 val = 0, ch_lock = 0;

    for (i = 0; i < MAX9296_MAX_PIPES; i++) {
        val = 0;
        ret = max9296a_read_reg(dev, addr_tab[i], &val); //pipe 0~7
        if(ret)
            break;
        if(val&0x1) //bit0
            ch_lock |= (1<<i);
    }

    if(ret)
        ch_lock = 0;

    dev_info(dev, "check channel lock: 0x%x\n", ch_lock);

    return ch_lock;
}
EXPORT_SYMBOL(max9296a_check_video_channel_lock);
#endif

u8 max9296a_check_pipe_lock(struct device *dev)
{
    int i, ret;
    u16 addr_tb[] = {0x108, 0x11A, 0x12C, 0x13E}; //, 0x150, 0x168, 0x17A, 0x18C}; //pipe 0~3
    u8 val = 0, pipe_lock = 0;

    for (i = 0; i < MAX9296_MAX_PIPES; i++) {
        val = 0;
        ret = max9296a_read_reg(dev, addr_tb[i], &val); //video pipeline locked 0~3
        if(ret)
            break;
        if(val&0x40) //bit6
            pipe_lock |= (1<<i);
    }

    // if(ret)
    //     pipe_lock = -1;

    dev_info(dev, "check pipe lock map: 0x%02x\n", pipe_lock);

    return pipe_lock;
}
EXPORT_SYMBOL(max9296a_check_pipe_lock);
#endif

#define MAX9296_CSI_OUT_EN_ADDR  0x313
#define CSI_OUT_EN  0x02
#define CSI_OUT_DIS 0x00

/* transform serializer i2c address */
static int max9296a_seri_i2c_addr_trans(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int i, ret, value;
    u8 links = 0 ;

    for (i = 0; i < MAX9296_MAX_LINKS; i++) { //link A~D

        ret = max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, 1<<i); //select link A / B
        if(ret)
            break;
        ret = max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, (1<<i)|CTRL0_RESET_ONESHOT);
        if(ret)
            break;

        ret = max9296a_get_link_state(dev, i, &value); //select link A / B
        if(ret) {
            dev_info(dev, "max9296a_get_link_state err\n");
            return ret;
        }

        if(value) {
            links |= 1<<i;
            dev_info(dev, "LINK %d LOCKED\n", i);
        } else {
            dev_err(dev, "LINK %d UNLOCKED\n", i);
            continue;
        }

        /*if link no orbbec camera connected,continue the next link*/
        if((~priv->link_mask) & (1<<i))
            continue;

        ret = max9296a_write_reg_with_addr(dev, SERI_DEFAULT_I2C_ADDRESS, 0x00, TO_SERI_ADDR(i)<<1);
        if(ret) {
            ret = max9296a_write_reg_with_addr(dev,  TO_SERI_ADDR(i), 0x00, TO_SERI_ADDR(i)<<1);
            if(ret) {
                dev_info(dev, "LINK %d modify seri addr err\n", i);
                continue;
            }
        }

        max9295d_set_src_id(dev, i);
        dev_info(dev, "transf seri i2c addr, 0x%02x, 0x40 -> 0x%02x\n", i, TO_SERI_ADDR(i));
    }

    /*Configure only the link(s) connected to the Orbbec camera.*/
    priv->links_map = links & priv->link_mask;
    priv->links_init_flag = links & priv->link_mask;

    if(links == 0x3) {
        if(priv->vdd_supply_1v2 == 1) {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, CTRL0_RESET_ONESHOT|CTRL0_LINK_SPLITTER_MODE|CTRL0_REG_ENABLE);
        } else {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, CTRL0_RESET_ONESHOT|CTRL0_LINK_SPLITTER_MODE);
        }
        priv->splitter_enabled = 1;
        dev_info(dev, "spiliter mode enable \n");
    } else {
        if(priv->vdd_supply_1v2 == 1) {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, 0x31|CTRL0_REG_ENABLE);  //autolink mode
        } else {
            max9296a_write_reg(dev, MAX9296_CTRL0_ADDR, 0x31);  //autolink mode
        }
        priv->splitter_enabled = 0;
        dev_info(dev, "autolink mode enable \n");
    }

    if(priv->vdd_supply_1v2 == 1) {
        //Enable regulator manual mode to allow regulator to be forced on or off via REG_ENABLE
        max9296a_write_reg(dev, MAX9296_CTRL2_ADDR, 0x10);
    }

    return 0; //ret;
}


#define ORBBEC_POWER_GPIOA_ADDR 0x2D6
#define ORBBEC_POWER_GPIOB_ADDR 0x2D7
#if 0
static int max9296a_set_sensor_on(struct device *dev, int link_id)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int ret = max9296a_write_reg_with_addr(dev, TO_SERI_ADDR(link_id), ORBBEC_POWER_GPIOA_ADDR, 0x00);
    if (ret)
        dev_err(dev, "%s:set_sensor_on fail\n", __func__);

    return ret;
}

static int max9296a_set_all_links_sensor_on(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int i, err = 0;

    if(priv->links_map == 0)
        return err;

    /* power on */
    for (i = 0; i < MAX9296_MAX_LINKS; i++) { //link A~B
        if(priv->links_map & (1<<i)) {
            err = max9296a_set_sensor_on(dev, i);
            if(err) {
                dev_err(dev, "max9296a power on MX6800 :link %d failed \n", i);
                continue;
                //break;
            }
            dev_info(dev, "%s power on MX6800 :link %d success\n", __func__, i);
        }
    }

    dev_info(dev, "%s : sleep 3(s) after power on MX6800\n", __func__);
    msleep(3000);
    return err;
}
#endif

static int max9296a_set_sensor_off(struct device *dev, int link_id)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int ret = max9296a_write_reg_with_addr(dev, TO_SERI_ADDR(link_id), ORBBEC_POWER_GPIOA_ADDR, 0x10);
    if (ret)
        dev_err(dev, "%s:set_sensor_off fail\n", __func__);

    return ret;
}

static int max9296a_set_all_links_sensor_off(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int i, err = 0;

    if(priv->links_map == 0)
        return err;

    for (i = 0; i < MAX9296_MAX_LINKS; i++) { //link A~B
        if(priv->links_map & (1<<i)) {
            err = max9296a_set_sensor_off(dev, i); //power off
            if(err) {
                dev_err(dev, "max9296a power off MX6800 : link %d failed \n", i);
                continue;
                //break;
            }
            dev_info(dev, "%s power off MX6800 : link %d success\n", __func__, i);
            msleep(800); //At least 800 milliseconds
        }
    }

    msleep(200);
    return err;
}

/* set sensor proxy address */
static int max9296a_set_snr_proxy_addr(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int i, err = 0;

    if(priv->links_map == 0)
        return err;

    for (i = 0; i < MAX9296_MAX_LINKS; i++) { //link A~D
        int ret = 0;
        if(priv->links_map & (1<<i)) {
            ret  = max9296a_write_reg_with_addr(dev, TO_SERI_ADDR(i), 0x0042, (priv->snr_proxy_addr + i)<<1);
            ret += max9296a_write_reg_with_addr(dev, TO_SERI_ADDR(i), 0x0043, priv->snr_real_addr<<1);
            if(ret) {
                dev_err(dev, "max9296a set_snr_proxy_addr failed %d\n", ret);
                err = ret;
                continue;
            }
        }
    }
    return err;
}

static int __max9296a_set_pipe(struct device *dev, u8 link_id, u8 pipe_id, 
                u8 data_type1_src, u8 data_type1_dst, u8 data_type2, u8 src_vc_id, u8 dst_vc_id)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int i, err;
    u8 mapping2csi = 0x55, mappings_en = 0x0F;

    struct max_reg_pair map_pipe_control[] = {
        /* Enable 4 mappings for Pipe X */
        {MAX9296_TX11_PIPE_X_EN_ADDR,   0x0F}, //0x40B
        /* Map data_type1 on vc_id */
        {MAX9296_PIPE_X_SRC_0_MAP_ADDR, 0x1E}, //0x40D
        {MAX9296_PIPE_X_DST_0_MAP_ADDR, 0x1E},
        /* Map frame_start on vc_id */
        {MAX9296_PIPE_X_SRC_1_MAP_ADDR, 0x00}, //0x40F
        {MAX9296_PIPE_X_DST_1_MAP_ADDR, 0x00},
        /* Map frame end on vc_id */
        {MAX9296_PIPE_X_SRC_2_MAP_ADDR, 0x01}, //0x411
        {MAX9296_PIPE_X_DST_2_MAP_ADDR, 0x01},
        /* Map data_type2 on vc_id */
        {MAX9296_PIPE_X_SRC_3_MAP_ADDR, 0x12}, //0x413
        {MAX9296_PIPE_X_DST_3_MAP_ADDR, 0x12},
        /* All mappings to PHY1 (master for port A) */
        {MAX9296_TX45_PIPE_X_DST_CTRL_ADDR, 0x55}, //0x42D
        /* Disable “Heartbeat” Mode, I's use for DSI */
        {0x0100, 0x23}, //0x23, SEQ_MISS_EN=0, LINE_CRC_EN=0, DIS_PKT_DET=1
    };

    for (i = 0; i < 10; i++)
        map_pipe_control[i].addr += 0x40 * pipe_id;
    map_pipe_control[10].addr += 0x12 * pipe_id;

    if(priv->csi_mode == MAX9296_CSI_MODE_2X4)
        mapping2csi = (link_id > 1) ? 0xAA : 0x55;
    else
        mapping2csi = 0x55*link_id;

    if(data_type2 == 0) {
        mapping2csi &= 0x3f;
        mappings_en = 0x07;
    }

    map_pipe_control[0].val = mappings_en;
    map_pipe_control[1].val = (src_vc_id << 6) | data_type1_src;
    map_pipe_control[2].val = (dst_vc_id << 6) | data_type1_dst;
    map_pipe_control[3].val = (src_vc_id << 6) | 0x00;
    map_pipe_control[4].val = (dst_vc_id << 6) | 0x00;
    map_pipe_control[5].val = (src_vc_id << 6) | 0x01;
    map_pipe_control[6].val = (dst_vc_id << 6) | 0x01;
    map_pipe_control[7].val = (src_vc_id << 6) | data_type2;
    map_pipe_control[8].val = (dst_vc_id << 6) | data_type2;
    map_pipe_control[9].val = mapping2csi;
    map_pipe_control[10].val = 0x23;

    dev_dbg(dev, "set pipe start\n");

    err = max9296a_set_registers(dev, map_pipe_control, ARRAY_SIZE(map_pipe_control));

    dev_dbg(dev, "set pipe %s!\n", err ? "failed" : "success");

    return err;
}

int max9296a_set_pipe(struct device *dev, u8 link_id, u8 pipe_id,
             u8 data_type1_src, u8 data_type1_dst, u8 data_type2, u8 src_vc_id, u8 dst_vc_id)
{
    int err = 0;
    // u8 pipe_lock = 0;

    if (pipe_id > (MAX9296_MAX_PIPES - 1)) {
        dev_err(dev, "%s, input pipe_id: %d exceed max9296a max pipes\n", __func__, pipe_id);
        return -EINVAL;
    }

    dev_info(dev, "%s pipe_id:%d, dt1_src:0x%x, dt1_dst:0x%x, dt2:0x%x, src_vc:0x%x, dst_vc:0x%x\n",
        __func__, pipe_id, data_type1_src, data_type1_dst, data_type2, src_vc_id, dst_vc_id);

    err = __max9296a_set_pipe(dev, link_id, pipe_id, data_type1_src, data_type1_dst, data_type2, src_vc_id, dst_vc_id);

    // msleep(10);
    // pipe_lock = max9296a_check_pipe_lock(dev);
    // dev_info(dev, "%s pipe lock: 0x%x\n", __func__, pipe_lock);

    return err;
}
EXPORT_SYMBOL(max9296a_set_pipe);

int max9296a_init_settings(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int err = 0;

    struct max_reg_pair map_phy_opt_2x4[] = //2 x 4 Lane
    {
        /* 4 lanes on port A,  0x40 -> 2 lanes, 0xC0 -> 4 lanes */
        // {MAX9296_LANE_CTRL0_ADDR, 0xC0}, //0x40A, MIPI PHY0
        {MAX9296_LANE_CTRL1_ADDR, MAX9296_LANE_CTRL_MAP(priv->num_lanes > 4 ? 4 : priv->num_lanes)}, //0x44A, MIPI PHY1, as Master controller for A 4lane
        // {MAX9296_LANE_CTRL2_ADDR, 0xC0}, //0x48A, MIPI PHY2, as Master controller for B 4lane
        // {MAX9296_LANE_CTRL3_ADDR, 0xC0}, //0x4CA, MIPI PHY3

        /* 1500Mbps/lane on port A */
        // {MAX9296_PHY0_CLK_ADDR, 0x2F}, //0x31D, MIPI PHY0
        {MAX9296_PHY1_CLK_ADDR, MAX9296_DISABLE_SOFTWARE_OVERRIDE | (priv->mipi_rate & 0x1F)}, //0x320, MIPI PHY1, this
        // {MAX9296_PHY2_CLK_ADDR, 0x2F}, //0x323, MIPI PHY2, this
        // {MAX9296_PHY3_CLK_ADDR, 0x2F}, //0x326, MIPI PHY3

        /* Deskew */
        {0x443, (priv->mipi_rate > 15 ? 0x87 : 0x00)},

        /* Do not un-double 8bpp (Un-double 8bpp data) */
        //{0x031C, 0xF0}, //Pipe0~3, Process BPP = 8 as 16-bit color
        //{0x041F, 0xF0}, //Enable 8-bit write alternate map to RAMs for pipeline X~U
    
        /* 0x02: ALT_MEM_MAP8, 0x10: ALT2_MEM_MAP8 */
        {0x0433, 0x10}, //MIPI TX0
        {0x0473, 0x10}, //0x10, MIPI TX1
        {0x04B3, 0x10}, //0x10, MIPI TX2
        {0x04F3, 0x10}, //MIPI TX3

        {MAX9296_PWDN_PHYS_ADDR, ALLPHYS_NOSTDBY}, //0x8A2, All PHYs not in standby
        {MAX9296_CSI_OUT_EN_ADDR, CSI_OUT_EN},  // (CSI_OUT_EN): CSI output enabled
    };

    if(priv->csi_mode == MAX9296_CSI_MODE_2X4)
        err |= max9296a_set_registers(dev, map_phy_opt_2x4, ARRAY_SIZE(map_phy_opt_2x4));

    if (err == 0)
        dev_info(dev, "%s done\n", __func__);
    else
        dev_err(dev, "%s failed, err %d\n", __func__, err);

    return err;
}
EXPORT_SYMBOL(max9296a_init_settings);

int max9296a_init_tx_gpio(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int err = 0;

    struct max_reg_pair map_disable_uart1[] = {
        {0x0003, 0x40}, // LOCK_CFG[7]: 0->GMSL2 link locked, 1->GMSL2 link locked and MIPI output started; UART_1_EN[4]:0->disable, 1->enable
        {0x0B08, 0x20},
    };
    struct max_reg_pair map_fsync_trigger[] = {
        /* MFP10 SYNC IN, Tx*/
        {0x02CE, 0x83}, // RES_CFG[7]: 0->40K, 1->1M; GPIO_RX_EN[2]; GPIO_TX_EN[1], GPIO_OUT[4]; GPIO_IN[3]; GPIO_OUT_DIS[0]: 1->disable
        {0x02CF, 0xA2}, // PULL_UPDN_SEL[7:6]: 0->no pullup, 1->Pullup, 2->Pulldown; OUT_TYPE[5]: 1->Push-pull, 0->Open-drain; GPIO_TX_ID[4:0]
    };

    struct max_reg_pair map_pps_trigger[] = {
        /* MFP9 pps, TX */
        {0x02CB, 0x83}, // RES_CFG[7]: 0->40K, 1->1M; GPIO_RX_EN[2]; GPIO_TX_EN[1], GPIO_OUT[4]; GPIO_IN[3]; 
        {0x02CC, 0x1D}, // PULL_UPDN_SEL[7:6]: 0->no pullup, 1->Pullup, 2->Pulldown; OUT_TYPE[5]: 1->Push-pull, 0->Open-drain; GPIO_TX_ID[4:0]
    };

    // FSYNC Trigger
    if(priv->fsync_mfp_x == 5 || priv->fsync_mfp_x == 6 || priv->pps_mfp_x == 5 || priv->pps_mfp_x == 6)
        err |= max9296a_set_registers(dev, map_disable_uart1, ARRAY_SIZE(map_disable_uart1));

    map_fsync_trigger[0].addr = 0x2B0 + priv->fsync_mfp_x * 3;
    map_fsync_trigger[1].addr = map_fsync_trigger[0].addr + 1;
    err |= max9296a_set_registers(dev, map_fsync_trigger,
                     ARRAY_SIZE(map_fsync_trigger));
    
    // PPS Trigger
    map_pps_trigger[0].addr = 0x2B0 + priv->pps_mfp_x * 3;
    map_pps_trigger[1].addr = map_pps_trigger[0].addr + 1;
    err |= max9296a_set_registers(dev, map_pps_trigger, ARRAY_SIZE(map_pps_trigger));

    if (err == 0)
        dev_info(dev, "%s done\n", __func__);
    else
        dev_err(dev, "%s failed, err %d\n", __func__, err);

    return err;
}
EXPORT_SYMBOL(max9296a_init_tx_gpio);

int max9296a_reset_dev(struct device *dev, u8 link_id)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int ret = 0;

    // if links init no finish, can't reset
    if (priv->links_init_flag) {
        dev_err(dev, "links init no finish, can't reset max9296a\n");
        return 0;
    }
    else if ( priv->links_map && (link_id == ORB_LINKB) && ((priv->links_map & (1<<link_id)) == 0)) {
        dev_err(dev, "link0 is init, link%d can't reset max9296a\n", link_id);
        return 0;
    }

    max9296a_power_off(dev);
    msleep_range(600);
    ret = max9296a_power_on(dev);
    if (ret) {
        dev_err(dev, "power on failed, %d\n", ret);
        return ret;
    }
    msleep_range(200);

    if (of_get_property(dev->of_node, "is-fg96-2ch", NULL)) {
        //Enable POC
        max9296a_write_reg(dev, 0x0005, 0x80);
        max9296a_write_reg(dev, 0x02BC, 0x80); //Enable MFP4 Output low
        max9296a_write_reg(dev, 0x02BD, 0x84); //Enable MFP4 Output Pulldown
    }

    if (of_get_property(dev->of_node, "is-fg96-8ch-v2.1", NULL)) {
        //Enable POC
        max9296a_write_reg(dev, 0x0005, 0x80);
        max9296a_write_reg(dev, 0x02BC, 0x90); //Enable MFP4 Output hight
    }

    /* Serializer i2c address trans */
    ret = max9296a_seri_i2c_addr_trans(dev);
    if(ret) {
        dev_err(dev, "Serializer i2c address change failed, %d\n", ret);
        return ret;
    }

    ret = max9296a_init_settings(dev);
    if(ret) {
        dev_err(dev, "max9296a init settings failed, %d\n", ret);
        return ret;
    }
    ret = max9296a_set_snr_proxy_addr(dev);
    if(ret) {
        dev_err(dev, "max9296a set_snr_proxy_addr failed, %d\n", ret);
        return ret;
    }
    ret = max9296a_set_all_links_sensor_off(dev);
    if(ret) {
        dev_err(dev, "max9296a_set_all_links_sensor_off failed, %d\n", ret);
        return ret;
    }
    /*set daymode by fault*/
    dev_info(dev, "%s: success\n", __func__);

    return ret;
}
EXPORT_SYMBOL(max9296a_reset_dev);

int max9296a_get_link_state(struct device *dev, u8 link_id, int *value)
{
    int ret;
    u8 val = 0;

    ret = max9296a_read_reg(dev, MAX9296_CTRL3_ADDR, &val);
    if (ret)
        dev_err(dev, "%s:failed\n", __func__);
    *value = (val & CTRL3_LINK_LOCKED) ? 1 : 0; //b[3]: gmsl2  link locked, for linkA & B

    dev_info(dev, "max9296a register 0x%04x= 0x%02x\n", MAX9296_CTRL3_ADDR, val);

    return ret;
}
EXPORT_SYMBOL(max9296a_get_link_state);

#define UPDATE_GMSL_STATUS(_status, _cond, _flag, _set) \
    do { \
        if ((_cond) == (_set)) { \
            *(_status) |= (_flag); \
        } else { \
            *(_status) &= ~(_flag); \
        } \
    } while (0)

// Link A-D decode error register address table
static const u16 g_dec_err_reg_tab[] = {
    [ORB_LINKA] = MAX9296_DEC_ERR_A_ADDR,
    [ORB_LINKB] = MAX9296_DEC_ERR_B_ADDR,
};
/**
 * max9296a_get_gmsl_status - Get MAX9296 deserializer GMSL status
 * @dev: deserializer device (orb->dser_dev)
 * @cam_type: camera type (orb_cam_type_e)
 * @link_id: GMSL link ID (A/B/C/D, orb->dser_link)
 * @pipe_id: PIPE ID (GMSL data channel)
 * @status: output param, all GMSL status bits (64-bit)
 *
 * Implements orb_deser_ops->get_gmsl_status
 */
int max9296a_get_gmsl_status(struct device *dev, orb_cam_type_e cam_type,
                             u8 link_id, u8 pipe_id, __u64 *status)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    const struct cam_status_bits *status_bits;
    int ret = 0;
    int link_state;
    u8 val;

    if (!dev || !status || link_id >= MAX9296_MAX_LINKS ||
        pipe_id >= MAX9296_MAX_PIPES || cam_type >= ORB_CAM_TYPE_COUNT) {
        dev_err(dev, "invalid param: dev=%p cam_type=%d link_id=%d pipe_id=%d\n",
                dev, cam_type, link_id, pipe_id);
        return -EINVAL;
    }
    status_bits = &g_cam_status_map[cam_type];

    ret = max9296a_get_link_state(dev, link_id, &link_state);
    if (ret) {
        dev_err(dev, "get link %d state failed,(ret=%d)\n", link_id, ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    } else {
        if (link_state) {
            UPDATE_GMSL_STATUS(status, link_state, GMSL_STATUS_LINK_UNLOCKED, 0);
            dev_dbg(dev, "LINK %d LOCKED\n", link_id);
        } else {
            UPDATE_GMSL_STATUS(status, link_state, GMSL_STATUS_LINK_UNLOCKED, 1);
            dev_warn(dev, "LINK %d UNLOCKED\n", link_id);
        }
    }

    // Read SER PIPE status
    ret = max9296a_read_reg_with_addr(dev, TO_SERI_ADDR(link_id), g_ser_pipe_status_addr_tab[pipe_id], &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d SER pipe status:0x%04x = 0x%02x\n", link_id, cam_type, g_ser_pipe_status_addr_tab[pipe_id], val);
        UPDATE_GMSL_STATUS(status, (val & SER_PIPE_PCLK_DET_BIT), status_bits->pclk_undetected, 0);
        UPDATE_GMSL_STATUS(status, (val & SER_PIPE_DRIFT_ERR_BIT), status_bits->drift_err, 1);
        UPDATE_GMSL_STATUS(status, (val & SER_PIPE_OVERFLOW_BIT), status_bits->overflow, 1);
    } else {
        *status |= GMSL_STATUS_SER_I2C_STATUS_ERR;
    }

    // Read DESER PIPE status
    ret = max9296a_read_reg(dev, g_deser_pipe_status_addr_tab[pipe_id], &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d DESER pipe status:0x%04x = 0x%02x\n", link_id, cam_type, g_deser_pipe_status_addr_tab[pipe_id], val);
        UPDATE_GMSL_STATUS(status, (val & DESER_PIPE_VID_LOCK_BIT), status_bits->vid_unlock, 0);
        UPDATE_GMSL_STATUS(status, (val & DESER_PIPE_PKT_DET_BIT), status_bits->pkt_undetected, 0);
    } else {
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read DESER PIPE CRC status
    ret = max9296a_read_reg(dev, g_deser_pipe_crc_status_addr_tab[pipe_id], &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d DESER CRC status:0x%04x = 0x%02x\n", link_id, cam_type, g_deser_pipe_crc_status_addr_tab[pipe_id], val);
        UPDATE_GMSL_STATUS(status, (val & DESER_PIPE_LINE_CRC_BIT), status_bits->line_crc_err, 1);
    } else {
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read BACKTOP1 - CSI PLL lock status
    ret = max9296a_read_reg(dev, MAX9296_BACKTOP1_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d BACKTOP1:0x%04x = 0x%02x\n", link_id, cam_type, MAX9296_BACKTOP1_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & MAX9296_CSIPLL_LOCK_BIT), GMSL_STATUS_MIPI_PLL_UNLOCKED, 0);
    } else {
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read MIPI_PHY9 - FIFO overflow status
    ret = max9296a_read_reg(dev, MAX9296_MIPI_PHY9_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d MIPI_PHY9:0x%04x = 0x%02x\n", link_id, cam_type, MAX9296_MIPI_PHY9_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & MAX9296_MIPI_PHY_STATUS_BIT), GMSL_STATUS_MIPI_FIFO_OVERFLOW, 1);
    } else {
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read MIPI_PHY10 - FIFO underflow status
    ret = max9296a_read_reg(dev, MAX9296_MIPI_PHY10_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d MIPI_PHY10:0x%04x = 0x%02x\n", link_id, cam_type, MAX9296_MIPI_PHY10_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & MAX9296_MIPI_PHY_STATUS_BIT), GMSL_STATUS_MIPI_FIFO_UNDERFLOW, 1);
    } else {
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    ret = max9296a_read_reg(dev, MAX9296_DEC_ERR_FLG_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d DEC_ERR_FLG:0x%04x = 0x%02x\n", link_id, cam_type, MAX9296_DEC_ERR_FLG_ADDR, val);
        if (val & (MAX9296_DEC_ERR_FLG_BIT << link_id)) {
            ret = max9296a_read_reg(dev, g_dec_err_reg_tab[link_id], &val);
            if (!ret) {
                dev_info(dev, "link%d cam%d DEC_ERR:0x%04x = 0x%02x\n", link_id, cam_type, g_dec_err_reg_tab[link_id], val);
                UPDATE_GMSL_STATUS(status, (val > 0), GMSL_STATUS_LINK_DEC_ERR, 1);
            } else {
                *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
            }
        } else {
            UPDATE_GMSL_STATUS(status, 0, GMSL_STATUS_LINK_DEC_ERR, 1);
        }
    }

    // Read INTR5_FLG - EOM error status
    ret = max9296a_read_reg(dev, MAX9296_INTR5_FLG_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d INTR5_FLG:0x%04x = 0x%02x\n", link_id, cam_type, MAX9296_INTR5_FLG_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & (MAX9296_LINKA_EOM_ERR_FLG_BIT << link_id)), GMSL_STATUS_LINK_EOM_ERR_FLAG, 1);
    } else {
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read CTRL3 - ERRB status
    ret = max9296a_read_reg(dev, MAX9296_CTRL3_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d CTRL3:0x%04x = 0x%02x\n", link_id, cam_type, MAX9296_CTRL3_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & CTRL3_ERRB_ASSERTED), GMSL_STATUS_DESER_ERRB_ASSERTED, 1);
    } else {
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    return ret;
}
EXPORT_SYMBOL(max9296a_get_gmsl_status);

int max9296a_get_available_pipe_id(struct device *dev, int dst_vc_id)
{
    struct max9296a *priv = dev_get_drvdata(dev);
    int pipe_id = -1;

    mutex_lock(&priv->lock);

#if 0
    for (int i = 0; i < MAX9296_MAX_PIPES; i++) {
        if(!(priv->pipes_map & (1<<i))) {
            priv->pipes_map |= (1<<i);
            pipe_id = i;
            break;
        }
    }
#else
    if(!(priv->pipes_map & (1<<dst_vc_id))) {
        priv->pipes_map |= (1<<dst_vc_id);
        pipe_id = dst_vc_id;
    }
#endif

    mutex_unlock(&priv->lock);

    dev_info(dev, "request pipe id: map=0x%02x, id=%d\n", priv->pipes_map, pipe_id);

    return pipe_id;
}
EXPORT_SYMBOL(max9296a_get_available_pipe_id);

int max9296a_release_pipe(struct device *dev, u8 link_id, u8 pipe_id)
{
    struct max9296a *priv = dev_get_drvdata(dev);

    if (link_id >= MAX9296_MAX_LINKS || pipe_id < 0 || pipe_id >= MAX9296_MAX_PIPES) {
        dev_err(dev, "max9296a_release_pipe: invalid link_id=%d or pipe_id=%d\n", link_id, pipe_id);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    priv->pipes_map &= ~(1<<pipe_id);
    mutex_unlock(&priv->lock);
    dev_info(dev, "release pipe id, 0x%02x\n", priv->pipes_map);

    return 0;
}
EXPORT_SYMBOL(max9296a_release_pipe);

static int max9296a_stats_show(struct seq_file *s, void *data)
{
    return 0;
}

static int max9296a_debugfs_open(struct inode *inode, struct file *file)
{
    return single_open(file, max9296a_stats_show, inode->i_private);
}

static ssize_t max9296a_debugfs_write(struct file *s,
                const char __user *user_buf,
                size_t count, loff_t *ppos)
{
    struct max9296a *priv = ((struct seq_file *)s->private_data)->private;
    struct i2c_client *i2c_client = priv->i2c_client;

    char buf[255];
    int buf_size;
    // u8 val = 0;

    if (!user_buf || count <= 1)
        return -EFAULT;

    memset(buf, 0, sizeof(buf));
    buf_size = min(count, sizeof(buf) - 1);
    if (copy_from_user(buf, user_buf, buf_size))
        return -EFAULT;

    if (buf[0] == 'd') {
        dev_info(&i2c_client->dev, "%s, set daymode\n", __func__);
        // max9296a_read_reg(&i2c_client->dev, 0x0010, &val);
        return count;
    }

    if (buf[0] == 'n') {
        dev_info(&i2c_client->dev, "%s, set nightmode\n", __func__);
        return count;
    }

    return count;
}


static const struct file_operations max9296a_debugfs_fops = {
    .open = max9296a_debugfs_open,
    .read = seq_read,
    .write = max9296a_debugfs_write,
    .llseek = seq_lseek,
    .release = single_release,
};

int max9296a_power_on(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);

    if (priv->reset_gpio > 0) {

        gpio_direction_output(priv->reset_gpio, 1);
        /*
        if(gpio_cansleep(priv->reset_gpio))
            gpio_set_value_cansleep(priv->reset_gpio, 0);
        else
        */
            gpio_set_value(priv->reset_gpio, 0);
    
        usleep_range(30, 50);
        /*
        if(gpio_cansleep(priv->reset_gpio))
            gpio_set_value_cansleep(priv->reset_gpio, 1);
        else
        */
            gpio_set_value(priv->reset_gpio, 1);

        msleep(100);
        dev_info(dev, "%s\n", __func__);
    }

    return 0;
}
EXPORT_SYMBOL(max9296a_power_on);

void max9296a_power_off(struct device *dev)
{
    struct max9296a *priv = dev_get_drvdata(dev);

    if (priv->reset_gpio > 0) {
        /*
        if(gpio_cansleep(priv->reset_gpio))
            gpio_set_value_cansleep(priv->reset_gpio, 0);
        else
        */
            gpio_set_value(priv->reset_gpio, 0);
        dev_info(dev, "%s\n", __func__);
    }
}
EXPORT_SYMBOL(max9296a_power_off);

static int max9296a_debugfs_init(const char *dir_name,
                struct dentry **d_entry,
                struct dentry **f_entry,
                struct max9296a *priv)
{
    struct dentry  *dp, *fp;
    char dev_name[20];
    struct i2c_client *i2c_client = priv->i2c_client;
    int err = 0;

    err = snprintf(dev_name, sizeof(dev_name), "max9296a_%d", priv->index);
    if (err < 0)
        return -EINVAL;

    dp = debugfs_create_dir(dev_name, NULL);
    if (dp == NULL) {
        dev_err(&i2c_client->dev, "%s: debugfs create dir failed\n", __func__);
        return -ENOMEM;
    }

    fp = debugfs_create_file("max9296a", 0644, dp, priv, &max9296a_debugfs_fops);
    if (!fp) {
        dev_err(&i2c_client->dev, "%s: debugfs create file failed\n", __func__);
        debugfs_remove_recursive(dp);
        return -ENOMEM;
    }

    if (d_entry)
        *d_entry = dp;
    if (f_entry)
        *f_entry = fp;

    return 0;
}

static const struct of_device_id max9296a_of_match[] = {
    { .compatible = "maxim,obc_max9296", },
    { },
};
MODULE_DEVICE_TABLE(of, max9296a_of_match);

static int max9296a_parse_dt(struct max9296a *priv, struct i2c_client *client)
{
    struct device_node *node = client->dev.of_node;
    const struct of_device_id *match;
    const char *str_value;
    int value, err = 0;

    if (!node)
        return -EINVAL;

    match = of_match_device(max9296a_of_match, &client->dev);
    if (!match) {
        dev_err(&client->dev, "Failed to find matching dt id\n");
        return -EFAULT;
    }

    err = of_property_read_u32(node, "index", &value);
    if (err) {
        dev_err(&client->dev, "index not found\n");
        value = 0;
    }

    if(value >= 0 && value < 4)
        priv->index = value;
    else
        priv->index = 0;

    dev_dbg(&client->dev, "%s: index %d\n", __func__, priv->index);

    err = of_property_read_string(node, "num_lanes", &str_value);
    if (err < 0) {
        dev_err(&client->dev, "num_lanes property not found\n");
        priv->num_lanes = 4;
    }else {
        priv->num_lanes = str_value[0] - '0';
    }

    dev_info(&client->dev, "%s: num_lanes %d\n", __func__, priv->num_lanes);

    err = of_property_read_u32(node, "mipi_rate", &value);
    if (err) {
        priv->mipi_rate = 0x0F;
        dev_err(&client->dev, "mipi_rate not found, use default 1.5G\n");
    } else {
        if (value > 0 && value <= 25)
            priv->mipi_rate = value;
        else {
            priv->mipi_rate = 0x0F;
            dev_err(&client->dev, "mipi_rate %d is invalid, use default 1.5G\n", value);
        }
    }

    err = of_property_read_string(node, "csi-mode", &str_value);
    if (err < 0) {
        dev_err(&client->dev, "csi-mode property not found\n");
        priv->csi_mode = MAX9296_CSI_MODE_2X4;
    }

    if (!strcmp(str_value, "2x4")) {
        priv->csi_mode = MAX9296_CSI_MODE_2X4;
    } else if (!strcmp(str_value, "4x2")) {
        dev_info(&client->dev, "Max9296 only supports csi-mode: 2x4\n");
        priv->csi_mode = MAX9296_CSI_MODE_2X4;
    } else {
        priv->csi_mode = MAX9296_CSI_MODE_2X4;
        dev_err(&client->dev, "invalid csi mode\n");
    }

    err = of_property_read_u32(node, "seri-addr", &value);
    if (err) {
        priv->seri_start_addr = 0x50;
        dev_err(&client->dev, "seri-addr not found\n");
    } else {
        priv->seri_start_addr = value;
    }

    err = of_property_read_u32(node, "proxy-addr", &value);
    if (err) {
        priv->snr_proxy_addr = 0x1a;
        dev_err(&client->dev, "proxy-addr not found\n");
    } else {
        priv->snr_proxy_addr = value;
    }

    err = of_property_read_u32(node, "real-addr", &value);
    if (err) {
        priv->snr_real_addr = 0x66;
        dev_err(&client->dev, "real-addr not found\n");
    } else {
        priv->snr_real_addr = value;
    }

    err = of_property_read_u32(node, "link_mask", &value);
    if (err) {
        priv->link_mask = 0x03;
        dev_err(&client->dev, "link_mask not found\n");
    } else {
        priv->link_mask = value;
    }

    dev_info(&client->dev, "link_mask: 0x%02x\n", priv->link_mask);

    err = of_property_read_u32(node, "fsync_mfp_index", &value);
    if (err < 0) {
        priv->fsync_mfp_x = 10;
        dev_err(&client->dev, "No fsync_mfp_index info\n");
    } else {
        priv->fsync_mfp_x = value;
    }

    err = of_property_read_u32(node, "pps_mfp_index", &value);
    if (err < 0) {
        priv->pps_mfp_x = 9;
        dev_err(&client->dev, "No pps_mfp_index info\n");
    } else {
        priv->pps_mfp_x = value;
    }

    priv->reset_gpio = of_get_named_gpio(node, "reset-gpios", 0);
    if (priv->reset_gpio < 0)
        dev_err(&client->dev, "reset-gpios not found %d\n", err);

    if (of_get_property(node, "vdd_supply_1v2", NULL)) {
        priv->vdd_supply_1v2 = 1;
    } else {
        priv->vdd_supply_1v2 = 0;
    }

    priv->deser_addr = client->addr;

    return 0;
}

static struct regmap_config max9296a_regmap_config = {
    .reg_bits = 16,
    .val_bits = 8,
    .cache_type = REGCACHE_NONE, // REGCACHE_RBTREE,
};

#if defined(NV_I2C_DRIVER_STRUCT_PROBE_WITHOUT_I2C_DEVICE_ID_ARG) /* Linux 6.3 */
static int max9296a_probe(struct i2c_client *client)
#else
static int max9296a_probe(struct i2c_client *client, const struct i2c_device_id *id)
#endif
{
    struct max9296a *priv;
    struct device_node *node = client->dev.of_node;
    int err = 0;

    priv = devm_kzalloc(&client->dev, sizeof(*priv), GFP_KERNEL);
    priv->i2c_client = client;
    priv->regmap = devm_regmap_init_i2c(priv->i2c_client, &max9296a_regmap_config);
    if (IS_ERR(priv->regmap)) {
        dev_err(&client->dev, "regmap init failed: %ld\n", PTR_ERR(priv->regmap));
        return -ENODEV;
    }
    dev_set_drvdata(&client->dev, priv);

    err = max9296a_parse_dt(priv, client);   // parse device tree
    if (err) {
        dev_err(&client->dev, "parse devicetree error, %d\n", err);
        return -EFAULT;
    }

    mutex_init(&priv->lock);

    max9296a_power_off(&client->dev);
    msleep_range(100);
    err = max9296a_power_on(&client->dev);
    if (err) {
        dev_err(&client->dev, "power on failed, %d\n", err);
        return err;
    }
    msleep_range(200);

    if (of_get_property(node, "is-fg96-2ch", NULL)) {
        //Enable POC
        max9296a_write_reg(&client->dev, 0x0005, 0x80);
        max9296a_write_reg(&client->dev, 0x02BC, 0x80); //Enable MFP4 Output low
        max9296a_write_reg(&client->dev, 0x02BD, 0x84); //Enable MFP4 Output Pulldown 
        
    }

    if (of_get_property(node, "is-fg96-8ch-v2.1", NULL)) {
        //Enable POC
        max9296a_write_reg(&client->dev, 0x0005, 0x80);
        max9296a_write_reg(&client->dev, 0x02BC, 0x90); //Enable MFP4 Output hight
    }
    
    err = max9296a_debugfs_init(NULL, NULL, NULL, priv);
    if (err)
        return err;

    /* Serializer i2c address trans */
    err = max9296a_seri_i2c_addr_trans(&client->dev);
    if(err) {
        dev_err(&client->dev, "Serializer i2c address change failed, %d\n", err);
        return 0; //err;
    }

    err = max9296a_init_settings(&client->dev);
    if(err) {
        dev_err(&client->dev, "max9296a init settings failed, %d\n", err);
        return 0; //err;
    }

    err = max9296a_set_snr_proxy_addr(&client->dev);
    if(err) {
        dev_err(&client->dev, "max9296a set_snr_proxy_addr failed, %d\n", err);
        return 0; //err;
    }

    err = max9296a_set_all_links_sensor_off(&client->dev);
    if(err) {
        dev_err(&client->dev, "max9296a_set_all_links_sensor_off failed, %d\n", err);
        return 0; //err;
    }
    /*set daymode by fault*/
    dev_info(&client->dev, "%s: success\n", __func__);

    return 0; //err;
}

#if defined(NV_I2C_DRIVER_STRUCT_REMOVE_RETURN_TYPE_INT) /* Linux 6.1 */
static int max9296a_remove(struct i2c_client *client)
#else
static void max9296a_remove(struct i2c_client *client)
#endif
{
    struct max9296a *priv;

    if (client != NULL) {
        priv = dev_get_drvdata(&client->dev);
        mutex_destroy(&priv->lock);
        //i2c_unregister_device(client);
        client = NULL;
    }
#if defined(NV_I2C_DRIVER_STRUCT_REMOVE_RETURN_TYPE_INT) /* Linux 6.1 */
    return 0;
#endif
}

static const struct i2c_device_id max9296a_id[] = {
    { "obc_max9296", 0 },
    { },
};
MODULE_DEVICE_TABLE(i2c, max9296a_id);

static struct i2c_driver max9296a_i2c_driver = {
    .driver = {
        .owner = THIS_MODULE,
        .name = "obc_max9296",
        .of_match_table = of_match_ptr(max9296a_of_match),
    },
    .probe = max9296a_probe,
    .remove = max9296a_remove,
    .id_table = max9296a_id,
};

module_i2c_driver(max9296a_i2c_driver);

MODULE_DESCRIPTION("IO Expander driver max9296a");
MODULE_AUTHOR("NVIDIA Corporation");
MODULE_LICENSE("GPL v2");