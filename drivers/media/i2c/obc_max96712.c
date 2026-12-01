// SPDX-License-Identifier: GPL-2.0
/*
 * max96712.c - max96712 IO Expander driver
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

#include <media/obc_max96712.h>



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
#define MAX96712_DST_CSI_MODE_ADDR 0x8A0 //MIPI PHY Mode Select Register: 2x4 mode, 1x4 mode, 4x2 mode

#define MAX96712_PWDN_PHYS_ADDR  0x8A2  //MIPI PHY Enable Register: MIPI PHY 0~3, 0 = PHY in standby, 1 = PHY enabled

#define MAX96712_LANE_MAP1_ADDR  0x8A3 //MIPI PHY 0&1 Lane Mapping Register
#define MAX96712_LANE_MAP2_ADDR  0x8A4 //MIPI PHY 3&2 Lane Mapping Register
#define MAX96712_LANE_POLA1_ADDR 0x8A5 //MIPI PHY 0&1 Lane Polarity Register
#define MAX96712_LANE_POLA2_ADDR 0x8A6 //MIPI PHY 3&2 Lane Polarity Register

#define MAX96712_LANE_CTRL0_ADDR 0x90A //MIPI PHY 0 Lane Count / C-PHY enable Register
#define MAX96712_LANE_CTRL1_ADDR 0x94A //MIPI PHY 1 Lane Count / C-PHY enable Register
#define MAX96712_LANE_CTRL2_ADDR 0x98A //MIPI PHY 2 Lane Count / C-PHY enable Register
#define MAX96712_LANE_CTRL3_ADDR 0x9CA //MIPI PHY 3 Lane Count / C-PHY enable Register

#define MAX96712_PHY0_CLK_ADDR 	 0x415 //MIPI PHY 0 DPLL Freq Register
#define MAX96712_PHY1_CLK_ADDR 	 0x418 //MIPI PHY 1 DPLL Freq Register
#define MAX96712_PHY2_CLK_ADDR 	 0x41B //MIPI PHY 2 DPLL Freq Register
#define MAX96712_PHY3_CLK_ADDR 	 0x41E //MIPI PHY 3 DPLL Freq Register

#define MAX96712_CSI_OUT_EN      0x40B //CSI_OUT_EN: CSI output enabled, en:0x2, dis:0x0

/*-----------------------------------------------------------------------------------------------
 * 3. Video Pipe to MIPI Controller Mapping
 *----------------------------------------------------------------------------------------------*/
#define MAX96712_TX11_PIPE_X_EN_ADDR   0x90B //Mapping Enable Low Byte, 0~7
#define MAX96712_TX11_PIPE_X_EN_H_ADDR 0x90C //Mapping Enable High Byte, 8~15

#define MAX96712_PIPE_X_SRC_0_MAP_ADDR 0x90D //MAP_SRC_0 Register: VC+DT
#define MAX96712_PIPE_X_DST_0_MAP_ADDR 0x90E //MAP_DES_0 Register: VC+DT
#define MAX96712_PIPE_X_SRC_1_MAP_ADDR 0x90F //MAP_SRC_1 Register: VC+DT
#define MAX96712_PIPE_X_DST_1_MAP_ADDR 0x910 //MAP_DES_1 Register: VC+DT
#define MAX96712_PIPE_X_SRC_2_MAP_ADDR 0x911 //MAP_SRC_2 Register: VC+DT
#define MAX96712_PIPE_X_DST_2_MAP_ADDR 0x912 //MAP_DES_2 Register: VC+DT
#define MAX96712_PIPE_X_SRC_3_MAP_ADDR 0x913 //MAP_SRC_3 Register: VC+DT
#define MAX96712_PIPE_X_DST_3_MAP_ADDR 0x914 //MAP_DES_3 Register: VC+DT

#define MAX96712_TX45_PIPE_X_DST_CTRL_ADDR  0x92D //MAP Destination Controller Register: 0~3
#define MAX96712_TX45_PIPE_X_DST_CTRL2_ADDR 0x92E //MAP Destination Controller Register: 4~7

//--------------------------------------------------------------------
// others
#define MAX96712_PIPE_X_ST_SEL_ADDR 0x50 //RX packets with selected stream ID, add b7: RX_CRC_EN

#define MAX96712_PWR1_RESET_ALL_ADDR 0x13  //b6: 1->RESET_ALL, Chip reset

#define MAX96712_CTRL0_ADDR 0x17 //bit2 REG_ENABLE: VDD LDO Regulator Enable: 1 -> enable,0 -> disable
#define MAX96712_CTRL2_ADDR 0x19 //bit4 REG_MNL: VDD LDO Regulator Enable: 1 -> enable,0 -> disable
#define MAX96712_CTRL3_ADDR 0x1A

#define MAX96712_LOCKED_MASK     0x08 //bit3, GMSL2 link locked
#define MAX96712_ERRB_ASSERTED   0x04 //bit2, GMSL2 ERRB Asserted

/*-----------------------------------------------------------------------------------------------
 * 2. Video Pipe Selection
 *----------------------------------------------------------------------------------------------*/
#define MAX96712_PIPE_SEL_01_ADDR  0xF0 //Video Pipe Select & Stream ID Select Register: PHY A~D Stream 0~3 for Pipe 0&1
#define MAX96712_PIPE_SEL_23_ADDR  0xF1 //Video Pipe Select & Stream ID Select Register: PHY A~D Stream 0~3 for Pipe 2&3
#define MAX96712_PIPE_SEL_45_ADDR  0xF2 //Video Pipe Select & Stream ID Select Register: PHY A~D Stream 0~3 for Pipe 4&5
#define MAX96712_PIPE_SEL_67_ADDR  0xF3 //Video Pipe Select & Stream ID Select Register: PHY A~D Stream 0~3 for Pipe 6&7

#define MAX96712_PIPE_EN_ADDR  	  0xF4 //Video Pipe Enable Register: bits[7:0] for Pipe [7:0]

/*-----------------------------------------------------------------------------------------------
 * 1. Link Initialization
 *----------------------------------------------------------------------------------------------*/
#define MAX96712_LINK_MASK_ADDR     0x03 //Disable GMSL2 remote control channel link
#define MAX96712_LINK_EN_MODE_ADDR  0x06 //GMSL Link/PHY Enable b[3:0]A~D, Mode b[7:4] (0:GMSL1,1:GMSL2) Select Register

#define MAX96712_LINK_AB_RATE_ADDR  0x10 //GMSL Link/PHY A&B Rate Select Register
#define MAX96712_LINK_CD_RATE_ADDR  0x11 //GMSL Link/PHY C&D Rate Select Register

#define MAX96712_LINK_RESET_ADDR    0x18 //GMSL Link Reset Register: Bits [7:4]: Link reset for link D/C/B/A,  Bits [3:0]: One-shot link reset for link D/C/B/A

#define CTRL0_REG_ENABLE 	0x4 //Enable VDD LDO regulator
#define CTRL0_REG_MNL 	0x10 //Enable VDD LDO regulator
/*-----------------------------------------------------------------------------------------------
 * data defines
 *----------------------------------------------------------------------------------------------*/
/* MIPI PHY Mode Select */
#define MAX96712_CSI_MODE_4X2 0x1
#define MAX96712_CSI_MODE_1X4 0x2
#define MAX96712_CSI_MODE_2X4 0x4
#define MAX96712_CSI_MODE_1X4A_2X2 0x8
#define MAX96712_CSI_MODE_1X4B_2X2 0x10

/* MIPI PHY Lane Mapping */
#define MAX96712_LANE_MAP1_4X2 0x44 
#define MAX96712_LANE_MAP2_4X2 0x44
#define MAX96712_LANE_MAP1_2X4 0x4E
#define MAX96712_LANE_MAP2_2X4 0xE4

#define MAX96712_LANE_CTRL_MAP(num_lanes) \
    ((num_lanes - 1) << 6)

#define MAX96712_MAX_PIPES 8
#define MAX96712_MAX_LINKS 4
#define CSI_VC_MAX_NUMS 4

#define MAX9295D_MAX_PIPES	4

#define MAX96712_BACKTOP1_ADDR 			   0x400 //bit[4:7]CSIPLL_LOCK
#define MAX96712_CSIPLL_LOCK_BIT 		   (1 << 4) //bit[4:7]CSIPLL_LOCK

#define MAX96712_BACKTOP25_ADDR 		   0x438 //bit[0:7] pipe 0~7 line memory error
#define MAX96712_LINE_MEM_ERR_BIT 		   (1 << 0) //pipe0 line memory error

#define MAX96712_MIPI_PHY11_ADDR 		   0x8AB //bit[0] overflow error
#define MAX96712_MIPI_PHY_COPY0_OVERFLOW_STATUS_BIT  	   (1 << 4) //bit[4] overflow error
#define MAX96712_MIPI_PHY_COPY0_UNDERFLOW_STATUS_BIT  	   (1 << 5) //bit[5] underflow error
#define MAX96712_MIPI_PHY_COPY1_OVERFLOW_STATUS_BIT  	   (1 << 6) //bit[6] overflow error
#define MAX96712_MIPI_PHY_COPY1_UNDERFLOW_STATUS_BIT  	   (1 << 7) //bit[7] underflow error


#define MAX96712_DEC_ERR_FLG_ADDR 		   0x26 //bit[0] decoder error flag
#define MAX96712_DEC_ERR_FLG_BIT 		   (1 << 0) //bit[0] decoder error flag
#define MAX96712_DEC_ERR_A_ADDR 		   0x35 //bit[0:7] decoder error detect
#define MAX96712_DEC_ERR_B_ADDR 		   0x36 //bit[0:7] decoder error detect
#define MAX96712_DEC_ERR_C_ADDR 		   0x37 //bit[0:7] decoder error detect
#define MAX96712_DEC_ERR_D_ADDR 		   0x38 //bit[0:7] decoder error detect

#define MAX96712_INTR5_FLG_ADDR 		   0x28 //interrupt 5 flag
#define MAX96712_LINKA_EOM_ERR_FLG_BIT 	  (1 << 4) //bit[4] EOM error flag

#define SER_PIPE_PCLK_DET_BIT  		(1<<7)
#define SER_PIPE_DRIFT_ERR_BIT  	(1<<6)
#define SER_PIPE_OVERFLOW_BIT  		(1<<5)

#define DESER_PIPE_VID_LOCK_BIT  		(1<<6)
#define DESER_PIPE_PKT_DET_BIT  	    (1<<5)

#define DESER_PIPE_LINE_CRC_BIT  		(1<<7)

#define MAX96712_DISABLE_SOFTWARE_OVERRIDE 0x20

#define SERI_DEFAULT_ADDR 0x40 // >>1 = 0x40

#define TO_SERI_ADDR(A)	(priv->seri_start_addr + (A))
#define TO_SNR_ADDR(A)	(priv->snr_proxy_addr + (A))

//--------------------------------------------------------------------------------------
struct index_reg_8 {
    u8 source;
    u16 addr;
    u8 val;
};

struct max96712 {
    struct mutex lock;
    struct i2c_client *i2c_client;
    struct regmap *regmap;
    u8 csi_mode;
    u8 num_lanes;
    u8 mipi_rate;
    u8 port_a_clk;
    u8 is_port_b_connected;
    u8 links_map;
    u8 links_init_flag;
    u8 pipes_map;
    u8 index;
    u8 deser_addr; 		// deser address
    u8 seri_start_addr; // serializer start address
    u8 snr_proxy_addr;  // sensor proxy address
    u8 snr_real_addr;   // sensor real address
    u8 link_mask;
    int reset_gpio;
    int fsync_mfp_x;
    int pps_mfp_x;
    int vdd_supply_1v2;
};

enum max96712_clk {
    CKA_P_N = 1,
    CKB_P_N,
    CKC_P_N,
    CKD_P_N,
    CKE_P_N,
    CKF_P_N,
};

static const u16 g_ser_pipe_status_addr_tab[MAX9295D_MAX_PIPES] = {0x102, 0x10A, 0x112, 0x11A};
static const u16 g_deser_pipe_status_addr_tab[MAX96712_MAX_PIPES] = {0x108, 0x11A, 0x12C, 0x13E, 0x150, 0x168, 0x17A, 0x18C};
static const u16 g_deser_pipe_crc_status_addr_tab[MAX96712_MAX_PIPES] = {0x100, 0x112, 0x124, 0x136, 0x148, 0x160, 0x172, 0x184};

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
    __u64 line_mem_err;
};

static const struct cam_status_bits g_cam_status_map[ORB_CAM_TYPE_COUNT] = {
    [ORB_CAM_DEPTH] = {
        .pclk_undetected = GMSL_STATUS_SER_DEPTH_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_DEPTH_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_DEPTH_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_DEPTH_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_DEPTH_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_DEPTH_PIPE_LINE_CRC_ERR,
        .line_mem_err    = GMSL_STATUS_DESER_DEPTH_PIPE_LINE_MEM_ERR,
    },
    [ORB_CAM_COLOR] = {
        .pclk_undetected = GMSL_STATUS_SER_COLOR_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_COLOR_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_COLOR_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_COLOR_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_COLOR_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_COLOR_PIPE_LINE_CRC_ERR,
        .line_mem_err    = GMSL_STATUS_DESER_COLOR_PIPE_LINE_MEM_ERR,
    },
    [ORB_CAM_IR_L] = {
        .pclk_undetected = GMSL_STATUS_SER_IR_L_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_IR_L_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_IR_L_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_IR_L_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_IR_L_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_IR_L_PIPE_LINE_CRC_ERR,
        .line_mem_err    = GMSL_STATUS_DESER_IR_L_PIPE_LINE_MEM_ERR,
    },
    [ORB_CAM_IR_R] = {
        .pclk_undetected = GMSL_STATUS_SER_IR_R_PIPE_PCLK_UNDETECTED,
        .drift_err       = GMSL_STATUS_SER_IR_R_PIPE_DRIFT_ERR,
        .overflow        = GMSL_STATUS_SER_IR_R_PIPE_OVERFLOW,
        .vid_unlock      = GMSL_STATUS_DESER_IR_R_PIPE_VID_UNLOCK,
        .pkt_undetected  = GMSL_STATUS_DESER_IR_R_PIPE_PKT_UNDETECTED,
        .line_crc_err    = GMSL_STATUS_DESER_IR_R_PIPE_LINE_CRC_ERR,
        .line_mem_err    = GMSL_STATUS_DESER_IR_R_PIPE_LINE_MEM_ERR,
    },
};

//--------------------------------------------------------------------------------------
/* Internal I2C helper with retry, caller must hold priv->lock and set i2c_client->addr */
static int __max96712_reg_write(struct max96712 *priv, u16 addr, u8 val)
{
    int err, retry;

    for (retry = 0; retry < ORBBEC_I2C_RETRY_CNT; retry++) {
        err = regmap_write(priv->regmap, addr, val);
        if (err == 0) {
            dev_dbg(&priv->i2c_client->dev, "[dser 0x%02x] i2c wr: 0x%04x = 0x%02x\n", priv->i2c_client->addr, addr, val);
            usleep_range(100, 150);
            return 0;
        }
        dev_warn(&priv->i2c_client->dev, "max96712 write reg 0x%04x = %02x fail, err=%d, retry=%d\n", addr, val, err, retry);
        usleep_range(MAX96712_RETRY_DELAY_US, MAX96712_RETRY_DELAY_US + 50);
    }
    dev_err(&priv->i2c_client->dev, "max96712 write reg 0x%04x = %02x fail, err=%d\n", addr, val, err);
    return err;
}

static int __max96712_reg_read(struct max96712 *priv, u16 addr, u8 *val)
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
        dev_warn(&priv->i2c_client->dev, "max96712 read reg 0x%04x fail, err=%d, retry=%d\n", addr, err, retry);
        usleep_range(MAX96712_RETRY_DELAY_US, MAX96712_RETRY_DELAY_US + 50);
    }
    *val = 0;
    dev_err(&priv->i2c_client->dev, "max96712 read reg 0x%04x fail, err=%d\n", addr, err);
    return err;
}

/**
 * max96712_write_reg_with_addr - Write single register with I2C address
 * @dev: device handle
 * @i2c_addr: target I2C slave address
 * @addr: register address
 * @val: value to write
 * Return: 0 on success, error code on failure
 */
static int max96712_write_reg_with_addr(struct device *dev, u8 i2c_addr, u16 addr, u8 val)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err;

    if (priv == NULL || dev == NULL) {
        dev_err(dev, "%s: invalid parameters (priv=%p dev=%p)\n", __func__, priv, dev);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    priv->i2c_client->addr = i2c_addr;
    err = __max96712_reg_write(priv, addr, val);
    priv->i2c_client->addr = priv->deser_addr;
    mutex_unlock(&priv->lock);

    return err;
}

/**
 * max96712_write_tab_with_addr - Write register table with I2C address
 * @dev: device handle
 * @i2c_addr: target I2C slave address
 * @tab: register key-value pair array
 * @size: array length
 * Return: 0 on success, error code on failure (first failed item)
 */
static int max96712_write_tab_with_addr(struct device *dev, u8 i2c_addr, struct max_reg_pair tab[], u16 size)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int i, err;

    if (priv == NULL || dev == NULL || tab == NULL) {
        dev_err(dev, "%s: invalid parameters (priv=%p dev=%p tab=%p)\n",
                __func__, priv, dev, tab);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    priv->i2c_client->addr = i2c_addr;
    for (i = 0; i < size; i++) {
        err = __max96712_reg_write(priv, tab[i].addr, tab[i].val);
        if (err != 0)
            break;
    }
    priv->i2c_client->addr = priv->deser_addr;
    mutex_unlock(&priv->lock);

    return err;
}

/**
 * max96712_read_reg_with_addr - Read single register with I2C address
 * @dev: device handle
 * @i2c_addr: target I2C slave address
 * @addr: register address
 * @val: output pointer for read result
 * Return: 0 on success, error code on failure
 */
static int max96712_read_reg_with_addr(struct device *dev, u8 i2c_addr, u16 addr, u8 *val)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err;

    // Validate parameters
    if (priv == NULL || dev == NULL || val == NULL) {
        dev_err(dev, "%s: invalid parameters (priv=%p dev=%p val=%p)\n",
                __func__, priv, dev, val);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    priv->i2c_client->addr = i2c_addr;
    err = __max96712_reg_read(priv, addr, val);
    priv->i2c_client->addr = priv->deser_addr;
    mutex_unlock(&priv->lock);

    return err;
}

int max96712_write_seri_reg(struct device *dev, u8 link_id, u16 addr, u8 val)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    return max96712_write_reg_with_addr(dev, TO_SERI_ADDR(link_id), addr, val);
}
EXPORT_SYMBOL(max96712_write_seri_reg);

int max96712_write_seri_tab(struct device *dev, u8 link_id, struct max_reg_pair buf[], u16 size)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    return max96712_write_tab_with_addr(dev, TO_SERI_ADDR(link_id), buf, size);
}
EXPORT_SYMBOL(max96712_write_seri_tab);

int max96712_write_sensor(struct device *dev, u8 link_id, void *data, u16 length)
{
    struct max96712 *priv = dev_get_drvdata(dev);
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
        u16 *header = data;
        dev_err(dev, "link %d sensor i2c tx error=%d, code=%d, len=%d, index=%d\n", link_id, error, header[1], header[0], header[2]);
        return -EIO;
    }

    dev_dbg(dev, "[snr] i2c wr: 0x%02x, %d\n", send_msg.addr, length);

    return 0;
}
EXPORT_SYMBOL(max96712_write_sensor);

int max96712_read_sensor(struct device *dev, u8 link_id, void *data, u16 length)
{
    struct max96712 *priv = dev_get_drvdata(dev);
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
        dev_err(dev, "link %d i2c_read_sensor error=%d\n", link_id, error);
        return -EIO;
    }

    return 0;
}
EXPORT_SYMBOL(max96712_read_sensor);

/**
 * max96712_write_reg - Write single register
 * @dev: device handle
 * @addr: register address
 * @val: value to write
 * Return: 0 on success, error code on failure
 */
static int max96712_write_reg(struct device *dev, u16 addr, u8 val)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err;
    static const u16 link_ctrl_addrs[] = {
        MAX96712_LINK_RESET_ADDR, MAX96712_CTRL0_ADDR, MAX96712_CTRL2_ADDR,
        MAX96712_LINK_EN_MODE_ADDR, MAX96712_LINK_AB_RATE_ADDR, MAX96712_LINK_CD_RATE_ADDR,
        MAX96712_PWR1_RESET_ALL_ADDR,
    };
    u16 i;

    if (!dev || !priv || !priv->regmap) {
        dev_err(dev, "%s: invalid parameters (dev=%p priv=%p regmap=%p)\n",
                __func__, dev, priv, priv ? priv->regmap : NULL);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    err = __max96712_reg_write(priv, addr, val);
    for (i = 0; i < ARRAY_SIZE(link_ctrl_addrs); i++) {
        if (addr == link_ctrl_addrs[i]) {
            msleep(200);
            break;
        }
    }
    mutex_unlock(&priv->lock);

    return err;
}

/**
 * max96712_read_reg - Read single register
 * @dev: device handle
 * @addr: register address
 * @val: output pointer for read result
 * Return: 0 on success, error code on failure
 */
static int max96712_read_reg(struct device *dev, u16 addr, u8 *val)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err;

    if (!dev || !priv || !priv->regmap || !val) {
        dev_err(dev, "%s: invalid parameters (dev=%p priv=%p regmap=%p val=%p)\n",
                __func__, dev, priv, priv ? priv->regmap : NULL, val);
        return -EINVAL;
    }

    mutex_lock(&priv->lock);
    err = __max96712_reg_read(priv, addr, val);
    mutex_unlock(&priv->lock);

    return err;
}

static int max96712_set_registers(struct device *dev, struct max_reg_pair *map, u16 count)
{
    int err = 0;
    u16 i;

    for (i = 0; i < count; i++) {
        err = max96712_write_reg(dev, map[i].addr, map[i].val);
        if (err != 0)
            break;
    }

    return err;
}

//--------------------------------------------------------------------------------------
static int max96712_read_link_lock(struct device *dev, int index)
{
    u16 addr_tab[4] = {0x1A, 0x0A, 0x0B, 0x0C}; // link A, B, C, D
    u8 val = 0;
    int ret = max96712_read_reg(dev, addr_tab[index], &val); // link A, B, C, D
    if(ret) {
        dev_info(dev, "read link reg err, %d\n", ret);
        return -1;
    }
    return (val&0x8) ? 1 : 0; //bit3
}

static int max96712_check_link_lock(struct device *dev)
{
    int i, ret;
    u8 links = 0;

    for (i = 0; i < MAX96712_MAX_LINKS; i++) {
        ret = max96712_read_link_lock(dev, i);// link A, B, C, D
        if(ret < 0)
            return ret;
        else if(ret == 1)
            links |= (1<<i);
    }
    dev_info(dev, "check link status: 0x%02x\n", links);
    return links;
}

u8 max96712_get_link_map(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    return priv->links_map;
}
EXPORT_SYMBOL(max96712_get_link_map);

u8 max96712_get_link_init_flag(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    return priv->links_init_flag;
}
EXPORT_SYMBOL(max96712_get_link_init_flag);

void max96712_set_link_init_flag(struct device *dev, u8 link)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    priv->links_init_flag &= ~(1 << link);
}
EXPORT_SYMBOL(max96712_set_link_init_flag);

#if 1
#if 0
/* Video channel is locked and outputting valid video data */
u8 max96712_check_video_channel_lock(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    u16 addr_tab[8] = {0x01DC, 0x01FC, 0x021C, 0x023C, 0x025C, 0x027C, 0x029C, 0x02BC}; //pipe 0~7
    int i, ret;
    u8 val = 0, ch_lock = 0;

    for (i = 0; i < 8; i++) {
        val = 0;
        ret = max96712_read_reg(dev, addr_tab[i], &val); //pipe 0~7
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
EXPORT_SYMBOL(max96712_check_video_channel_lock);
#endif

u8 max96712_check_pipe_lock(struct device *dev)
{
    int i, ret;
    u16 addr_tb[]={0x108, 0x11A, 0x12C, 0x13E, 0x150, 0x168, 0x17A, 0x18C}; //pipe 0~7
    u8 val = 0, pipe_lock = 0;

    for (i = 0; i < MAX96712_MAX_PIPES; i++) {
        val = 0;
        ret = max96712_read_reg(dev, addr_tb[i], &val); //video pipeline locked 0~7
        if(ret)
            break;
        if(val&0x40) //bit6
            pipe_lock |= (1<<i);
    }

    // if(ret)
    //     pipe_lock = 0;

    dev_info(dev, "check pipe lock: 0x%02x\n", pipe_lock);

    return pipe_lock;
}
EXPORT_SYMBOL(max96712_check_pipe_lock);
#endif

/* transform serializer i2c address */
static int max96712_seri_i2c_addr_trans(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int i, ret, links;
    u16 mask = 0xF0;

    links = max96712_check_link_lock(dev);
    if(links <= 0) {
        dev_err(dev, "max96712_check_link_lock failed %d\n", links);
        ret = links;
        goto err;
    }

    /*Configure only the link(s) connected to the Orbbec camera.*/
    priv->links_map = links & priv->link_mask;
    priv->links_init_flag = priv->links_map;

    ret = max96712_write_reg(dev, 0x40B, 0x00); //CSI_OUT_EN = 0, CSI output disabled
    if (ret)
        goto err;
    ret = max96712_write_reg(dev, MAX96712_LINK_RESET_ADDR, 0x0F); //reset link A~D oneshot
    if (ret)
        goto err;

    for (i = 0; i < MAX96712_MAX_LINKS; i++) { //link A~D
        if(priv->links_map & (1<<i)) {
            mask |= (1<<i);
            /* max96712 */
            ret = max96712_write_reg(dev, MAX96712_LINK_EN_MODE_ADDR, mask); //enable link A~D
            if (ret)
                goto err;
            /* max9295d */
            ret = max96712_write_reg_with_addr(dev, SERI_DEFAULT_ADDR, 0x0002, 0); //disable all pipe out
            ret = max96712_write_reg_with_addr(dev, SERI_DEFAULT_ADDR, 0x0000, TO_SERI_ADDR(i)<<1); //transform serializer i2c address

            dev_info(dev, "transf seri i2c addr, 0x%02x, 0x40 -> 0x%02x\n", mask, TO_SERI_ADDR(i));
        }
    }

    ret = max96712_write_reg(dev, 0x40B, 0x02); //CSI_OUT_EN = 1, CSI output enabled
    if (ret)
        goto err;

    ret = max96712_write_reg(dev, MAX96712_LINK_EN_MODE_ADDR, mask | links); // enable all link A~D
    if (ret)
        goto err;

    if(priv->vdd_supply_1v2 == 1) { //Enable regulator manual mode to allow regulator to be forced on or off via REG_ENABLE
        max96712_write_reg(dev, MAX96712_CTRL0_ADDR, 0x10|CTRL0_REG_ENABLE);
        max96712_write_reg(dev, MAX96712_CTRL2_ADDR, 0x84|CTRL0_REG_MNL);
    }

err:
    return ret;
}


#define ORBBEC_POWER_GPIOA_ADDR 0x2D6
#define ORBBEC_POWER_GPIOB_ADDR 0x2D7

#if 0
static int max96712_set_sensor_on(struct device *dev, int link_id)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int ret = max96712_write_reg_with_addr(dev, TO_SERI_ADDR(link_id), ORBBEC_POWER_GPIOA_ADDR, 0x00);
    if (ret)
        dev_err(dev, "%s:set_sensor_on fail\n", __func__);
    return ret;
}

static int max96712_set_all_links_sensor_on(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err = 0;
    int i = 0;

    if(priv->links_map == 0)
        return err;

    /* power on */
    mutex_lock(&priv->lock);
    for (i = 0; i < MAX96712_MAX_LINKS; i++) { //link A~D
        if(priv->links_map & (1<<i)) {
            err = max96712_set_sensor_on(dev, i);
            if(err) {
                dev_err(dev, "max96712 power on MX6800 :link %d failed \n", i);
                continue;
                //break;
            }
            dev_info(dev, "%s power on MX6800 :link %d success\n", __func__, i);
        }
    }
    mutex_unlock(&priv->lock);

    dev_info(dev, "%s : sleep 3(s) after power on MX6800\n", __func__);
    msleep(3000);
    return err;
}
#endif

static int max96712_set_sensor_off(struct device *dev, int link_id)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int ret = max96712_write_reg_with_addr(dev, TO_SERI_ADDR(link_id), ORBBEC_POWER_GPIOA_ADDR, 0x10);
    if (ret)
        dev_err(dev, "%s:set_sensor_off fail\n", __func__);
    return ret;
}

static int max96712_set_all_links_sensor_off(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err = 0;
    int i = 0;

    if(priv->links_map == 0)
        return err;

    /* power on */
    for (i = 0; i < MAX96712_MAX_LINKS; i++) { //link A~D
        if(priv->links_map & (1<<i)) {
            err = max96712_set_sensor_off(dev, i); //power off
            if(err) {
                dev_err(dev, "max96712 power off MX6800 : link %d failed \n", i);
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
static int max96712_set_snr_proxy_addr(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int i, err = 0;

    if(priv->links_map == 0)
        return err;

    for (i = 0; i < MAX96712_MAX_LINKS; i++) { //link A~D
        if(priv->links_map & (1<<i)) {
            int ret = 0;
            ret  = max96712_write_reg_with_addr(dev, TO_SERI_ADDR(i), 0x0042, (priv->snr_proxy_addr + i)<<1);
            ret += max96712_write_reg_with_addr(dev, TO_SERI_ADDR(i), 0x0043, priv->snr_real_addr<<1);
            if(ret) {
                dev_err(dev, "max96712 set link %d snr_proxy_addr failed %d\n", i, ret);
                err = ret;
                continue;
            }
        }
    }
    return err;
}

static int __max96712_set_pipe(struct device *dev, u8 link_id, u8 pipe_id, 
                u8 data_type1_src, u8 data_type1_dst, u8 data_type2, u8 src_vc_id, u8 dst_vc_id)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int i, err;
    u8 mapping2csi, mappings_en = 0x0F;

    struct max_reg_pair map_pipe_control[] = {
        /* Enable 4 mappings for Pipe X */
        {MAX96712_TX11_PIPE_X_EN_ADDR,   0x0F}, //0x90B
        /* Map data_type1 on vc_id */
        {MAX96712_PIPE_X_SRC_0_MAP_ADDR, 0x1E}, //0x90D
        {MAX96712_PIPE_X_DST_0_MAP_ADDR, 0x1E},
        /* Map frame_start on vc_id */
        {MAX96712_PIPE_X_SRC_1_MAP_ADDR, 0x00}, //0x90F
        {MAX96712_PIPE_X_DST_1_MAP_ADDR, 0x00},
        /* Map frame end on vc_id */
        {MAX96712_PIPE_X_SRC_2_MAP_ADDR, 0x01}, //0x911
        {MAX96712_PIPE_X_DST_2_MAP_ADDR, 0x01},
        /* Map data_type2 on vc_id */
        {MAX96712_PIPE_X_SRC_3_MAP_ADDR, 0x12}, //0x913
        {MAX96712_PIPE_X_DST_3_MAP_ADDR, 0x12},
        /* All mappings to PHY1 (master for port A) */
        {MAX96712_TX45_PIPE_X_DST_CTRL_ADDR, 0x55}, //0x92D
        /* Disable “Heartbeat” Mode, I's use for DSI */
        {0x0100, 0x23}, //0x23, SEQ_MISS_EN=0, LINE_CRC_EN=0, DIS_PKT_DET=1
        {0x0106, 0x0A}, //LIM_HEART
    };

    for (i = 0; i < 10; i++)
        map_pipe_control[i].addr += 0x40 * pipe_id;
    for (; i < 12; i++)
        map_pipe_control[i].addr += (pipe_id < 5) ? (0x12 * pipe_id) : (0x12 * pipe_id + 6);

    if(priv->csi_mode == MAX96712_CSI_MODE_2X4) {
        if(priv->is_port_b_connected)
            mapping2csi = (link_id > 1) ? 0xAA : 0x55;  //Link A/B -> Controller1(PHY1), Link C/D -> Controller2(PHY2)
        else
            mapping2csi = 0x55; //Link A/B/C/D -> Controller1(PHY1)
    }
    else {
        if(priv->is_port_b_connected)
            mapping2csi = 0x55*link_id; //Link A~D -> Controller0~3(PHY0~3)
        else
            mapping2csi = (link_id > 1) ? 0x55 : 0x00; //Link A/B -> Controller0(PHY0), Link C/D -> Controller1(PHY1)
    }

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

    dev_info(dev, "set pipe start\n");

    err = max96712_set_registers(dev, map_pipe_control, ARRAY_SIZE(map_pipe_control));

    dev_info(dev, "set pipe %s!\n", err ? "failed" : "success");

    return err;
}

/*
   link_id: 0~3 -> deser link A~D
   pipe_id: 0~7 -> deser pipe id 0~7
   seri_stream_id: 0~3 = seri pipe id x, y, z, u
*/
int max96712_link_pipe_bind(struct device *dev, u8 link_id, u8 pipe_id, u8 seri_stream_id)
{
#if 1
    struct max96712 *priv = dev_get_drvdata(dev);
    const u8 pipe_sel_tb[4] = {
        MAX96712_PIPE_SEL_01_ADDR,
        MAX96712_PIPE_SEL_23_ADDR,
        MAX96712_PIPE_SEL_45_ADDR,
        MAX96712_PIPE_SEL_67_ADDR
    };
    int err;
    u8 addr, val, temp;

    dev_info(dev, "%s bind pipe, deser link=%d, deser id=%d, seri id=%d\n", __func__, link_id, pipe_id, seri_stream_id);

    addr = pipe_sel_tb[pipe_id/2];

    err = max96712_read_reg(dev, addr, &val);
    if(err) {
        dev_err(dev, "%s read reg failed, 0x%04x\n", __func__, addr);
        return -EIO;
    }

    temp = (link_id<<2) | seri_stream_id;
    if (pipe_id & 1) {
        val = (val & 0x0f) | (temp<<4);
    } else {
        val = (val & 0xf0) | temp;
    }

    err = max96712_write_reg(dev, addr, val);
    if(err == 0)
        dev_info(dev, "%s bind pipe success\n", __func__);

    dev_info(dev, "%s oneshot reset all link\n", __func__);
    max96712_write_reg(dev, MAX96712_LINK_RESET_ADDR, 0x0f); //0x18, 0x0f -> all link oneshot reset
    max96712_write_reg(dev, MAX96712_PIPE_EN_ADDR, priv->pipes_map); //0xF4, pipe en

    return err;
#else
    return 0;
#endif
}
EXPORT_SYMBOL(max96712_link_pipe_bind);

int max96712_set_pipe(struct device *dev, u8 link_id, u8 pipe_id,
             u8 data_type1_src, u8 data_type1_dst, u8 data_type2, u8 src_vc_id, u8 dst_vc_id)
{
    int err = 0;

    if (pipe_id > (MAX96712_MAX_PIPES - 1)) {
        dev_err(dev, "%s, input pipe_id: %d exceed max96712 max pipes\n", __func__, pipe_id);
        return -EINVAL;
    }

    dev_info(dev, "%s pipe_id:%d, dt1_src:%u, dt1_dst:%u, dt2:%u, src_vc:%u, dst_vc:%u\n",
        __func__, pipe_id, data_type1_src, data_type1_dst, data_type2, src_vc_id, dst_vc_id);

    err = __max96712_set_pipe(dev, link_id, pipe_id, data_type1_src, data_type1_dst, data_type2, src_vc_id, dst_vc_id);

    err |= max96712_link_pipe_bind(dev, link_id, pipe_id, dst_vc_id); // dst_vc_id = seri_pipe_id = seri_stream_id

    return err;
}
EXPORT_SYMBOL(max96712_set_pipe);

int max96712_init_settings(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err = 0;

    struct max_reg_pair map_pipe_opt[] = {
    #if 0
        {0x1458, 0x28}, // PHY A Optimization
        {0x1459, 0x68}, // PHY A Optimization
        {0x1558, 0x28}, // PHY B Optimization
        {0x1559, 0x68}, // PHY B Optimization
        {0x1658, 0x28}, // PHY C Optimization
        {0x1659, 0x68}, // PHY C Optimization
        {0x1758, 0x28}, // PHY D Optimization
        {0x1759, 0x68}, // PHY D Optimization
    #endif
        /* ----------Video pipes configure ----------------------*/
        {MAX96712_PIPE_SEL_01_ADDR, 0x10}, //0xF0, Link A ID 0 to pipe 0 , Link A ID 1 to pipe 1
        {MAX96712_PIPE_SEL_23_ADDR, 0x32}, //0xF1, Link A ID 2 to pipe 2 , Link A ID 3 to pipe 3
        // {MAX96712_PIPE_SEL_45_ADDR, 0x54}, //0x10}, //0xF0, Link A ID 0 to pipe 0 , Link A ID 1 to pipe 1
        // {MAX96712_PIPE_SEL_67_ADDR, 0x76}, //0x32}, //0xF1, Link A ID 2 to pipe 2 , Link A ID 3 to pipe 3
        {MAX96712_PIPE_SEL_45_ADDR, 0x98}, //0xF2, Link C ID 0 to pipe 4 , Link C ID 1 to pipe 5
        {MAX96712_PIPE_SEL_67_ADDR, 0xBA}, //0xF3, Link C ID 2 to pipe 6 , Link C ID 3 to pipe 7

        {MAX96712_PIPE_EN_ADDR, 0x00}, //0xF4, Enable pipe 0-3, 0xFF

        /* ------------Disable heartbeat mode --------------------*/
    #if 0
        {0x0100, 0x23},
        {0x0112, 0x23},
        {0x0124, 0x23},
        {0x0136, 0x23},

        {0x0106, 0x0A},
        {0x0118, 0x0A},
        {0x012A, 0x0A},
        {0x013C, 0x0A},
    #endif
    };

    struct max_reg_pair map_phy_opt_2x4[] = 
    {
        /* MIPI D-PHY Config */
        {MAX96712_DST_CSI_MODE_ADDR, (MAX96712_CSI_MODE_2X4 | (priv->port_a_clk == CKC_P_N ? 0x20 : 0x00))}, //0x8A0
        {MAX96712_LANE_MAP1_ADDR, 0xE4}, //0x8A3, Default 4x2 lane mapping
        {MAX96712_LANE_MAP2_ADDR, 0xE4}, //0x8A4, Default 4x2 lane mapping

        /* 4 lanes on port A,  0x40 -> 2 lanes, 0xC0 -> 4 lanes */
        // {MAX96712_LANE_CTRL0_ADDR, 0xC0}, //0x90A, MIPI PHY0
        {MAX96712_LANE_CTRL1_ADDR, MAX96712_LANE_CTRL_MAP(priv->num_lanes > 4 ? 4 : priv->num_lanes)}, //0x94A, MIPI PHY1, as Master controller for A 4lane
        {MAX96712_LANE_CTRL2_ADDR, MAX96712_LANE_CTRL_MAP(priv->num_lanes > 4 ? 4 : priv->num_lanes)}, //0x98A, MIPI PHY2, as Master controller for B 4lane
        // {MAX96712_LANE_CTRL3_ADDR, 0xC0}, //0x9CA, MIPI PHY3

        /* Put DPLL for ctrl 1 and 2 in reset (config_soft_rst_n = 0) before changing MIPI lane rates */
        // {0x1C00, 0xF4}, //PHY0
        {0x1D00, 0xF4}, //PHY1
        {0x1E00, 0xF4}, //PHY2
        // {0x1F00, 0xF4}, //PHY3

        /* 1500Mbps/lane on port A */
        // {MAX96712_PHY0_CLK_ADDR, 0x2F}, //0x415, MIPI PHY0
        {MAX96712_PHY1_CLK_ADDR, MAX96712_DISABLE_SOFTWARE_OVERRIDE | (priv->mipi_rate & 0x1F)}, //0x418, MIPI PHY1, this
        {MAX96712_PHY2_CLK_ADDR, MAX96712_DISABLE_SOFTWARE_OVERRIDE | (priv->mipi_rate & 0x1F)}, //0x41B, MIPI PHY2, this
        // {MAX96712_PHY3_CLK_ADDR, 0x2F}, //0x41E, MIPI PHY3

        /* Deskew */
        //{0x903, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY0
        {0x943, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY1
        {0x983, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY2
        //{0x9C3, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY3

        /* Release DPLL reset (config_soft_rst_n = 1) */
        // {0x1C00, 0xF5}, //PHY0
        {0x1D00, 0xF5}, //PHY1
        {0x1E00, 0xF5}, //PHY2
        // {0x1F00, 0xF5}, //PHY3

        /* Do not un-double 8bpp (Un-double 8bpp data) */
        //{0x0414, 0xF0}, //Pipe0~3, Process BPP = 8 as 16-bit color
        //{0x0417, 0xF0}, //Enable 8-bit write alternate map to RAMs for pipeline X~U
        //{0x0434, 0xF0}, //Pipe4~7, Process BPP = 8 as 16-bit color
        //{0x0437, 0xF0}, //Enable 8-bit write alternate map to RAMs for pipeline X~U
    
        /* 0x02: ALT_MEM_MAP8, 0x10: ALT2_MEM_MAP8 */
        {0x0933, 0x10}, //MIPI TX0
        {0x0973, 0x10}, //0x10, MIPI TX1
        {0x09B3, 0x10}, //0x10, MIPI TX2
        {0x09F3, 0x10}, //MIPI TX3
        {0x0A31, 0x10},  
        {0x0A71, 0x10},
        {0x0AB1, 0x10},
        {0x0AF1, 0x10},

        {MAX96712_PWDN_PHYS_ADDR, 0xF4}, //0x8A2
        {0x40B, 0x02},  // (CSI_OUT_EN): CSI output enabled
    };
    struct max_reg_pair map_phy_opt_4x2[] = {
        /* MIPI D-PHY Config */
        {MAX96712_DST_CSI_MODE_ADDR, MAX96712_CSI_MODE_4X2}, //0x8A0
        {MAX96712_LANE_MAP1_ADDR, 0x44}, //0x8A3, Default 4x2 lane mapping
        {MAX96712_LANE_MAP2_ADDR, 0x44}, //0x8A4, Default 4x2 lane mapping

        /* 4 lanes on port A,  0x40 -> 2 lanes, 0xC0 -> 4 lanes */
        {MAX96712_LANE_CTRL0_ADDR, MAX96712_LANE_CTRL_MAP(priv->num_lanes > 2 ? 2 : priv->num_lanes)}, //0x90A, MIPI PHY0
        {MAX96712_LANE_CTRL1_ADDR, MAX96712_LANE_CTRL_MAP(priv->num_lanes > 2 ? 2 : priv->num_lanes)}, //0x94A, MIPI PHY1, as Master controller for A 4lane
        {MAX96712_LANE_CTRL2_ADDR, MAX96712_LANE_CTRL_MAP(priv->num_lanes > 2 ? 2 : priv->num_lanes)}, //0x98A, MIPI PHY2, as Master controller for B 4lane
        {MAX96712_LANE_CTRL3_ADDR, MAX96712_LANE_CTRL_MAP(priv->num_lanes > 2 ? 2 : priv->num_lanes)}, //0x9CA, MIPI PHY3

        /* Deskew */
        {0x903, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY0
        {0x943, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY1
        {0x983, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY2
        {0x9C3, (priv->mipi_rate > 15 ? 0x87 : 0x00)}, //PHY3

        /* Put DPLL for ctrl 1 and 2 in reset (config_soft_rst_n = 0) before changing MIPI lane rates */
        {0x1C00, 0xF4}, //PHY0
        {0x1D00, 0xF4}, //PHY1
        {0x1E00, 0xF4}, //PHY2
        {0x1F00, 0xF4}, //PHY3

        /* 1500Mbps/lane on port A */
        {MAX96712_PHY0_CLK_ADDR, MAX96712_DISABLE_SOFTWARE_OVERRIDE | (priv->mipi_rate & 0x1F)}, //0x415, MIPI PHY0
        {MAX96712_PHY1_CLK_ADDR, MAX96712_DISABLE_SOFTWARE_OVERRIDE | (priv->mipi_rate & 0x1F)}, //0x418, MIPI PHY1, this
        {MAX96712_PHY2_CLK_ADDR, MAX96712_DISABLE_SOFTWARE_OVERRIDE | (priv->mipi_rate & 0x1F)}, //0x41B, MIPI PHY2, this
        {MAX96712_PHY3_CLK_ADDR, MAX96712_DISABLE_SOFTWARE_OVERRIDE | (priv->mipi_rate & 0x1F)}, //0x41E, MIPI PHY3

        /* Release DPLL reset (config_soft_rst_n = 1) */
        {0x1C00, 0xF5}, //PHY0
        {0x1D00, 0xF5}, //PHY1
        {0x1E00, 0xF5}, //PHY2
        {0x1F00, 0xF5}, //PHY3

        /* Do not un-double 8bpp (Un-double 8bpp data) */
        // {0x0414, 0xF0}, //Pipe0~3, Process BPP = 8 as 16-bit color
        // {0x0417, 0xF0}, //Enable 8-bit write alternate map to RAMs for pipeline X~U
        // {0x0434, 0xF0}, //Pipe4~7, Process BPP = 8 as 16-bit color
        // {0x0437, 0xF0}, //Enable 8-bit write alternate map to RAMs for pipeline X~U
    
        /* 0x02: ALT_MEM_MAP8, 0x10: ALT2_MEM_MAP8 */
        {0x0933, 0x10}, //MIPI TX0
        {0x0973, 0x10}, //0x10, MIPI TX1
        {0x09B3, 0x10}, //0x10, MIPI TX2
        {0x09F3, 0x10}, //MIPI TX3
        {0x0A31, 0x10},  
        {0x0A71, 0x10},
        {0x0AB1, 0x10},
        {0x0AF1, 0x10},

        {MAX96712_PWDN_PHYS_ADDR, 0xF4}, //0x8A2, 0xF4
        {0x40B, 0x02},  // (CSI_OUT_EN): CSI output enabled
    };

    dev_info(dev, "%s start\n", __func__);

    err |= max96712_set_registers(dev, map_pipe_opt, ARRAY_SIZE(map_pipe_opt));

    if(priv->csi_mode == MAX96712_CSI_MODE_2X4)
        err |= max96712_set_registers(dev, map_phy_opt_2x4, ARRAY_SIZE(map_phy_opt_2x4));
    else
        err |= max96712_set_registers(dev, map_phy_opt_4x2, ARRAY_SIZE(map_phy_opt_4x2));

    if (err == 0)
        dev_info(dev, "%s done\n", __func__);
    else
        dev_err(dev, "%s failed, err %d\n", __func__, err);

    return err;
}
EXPORT_SYMBOL(max96712_init_settings);

int max96712_init_tx_gpio(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int err = 0;

    struct max_reg_pair map_fsync_trigger[] = {
        /* MFP2 fsync out */
        /* Set Internal FSYNC off, GPIO is used for FSYNC, type = GMSL2 */
        {0x04A0, 0x08},
        {0x04AF, 0x9F},
        /* Config MAX96712/722 MFP2 to receive external FSYNC signal for each link */
        {0x0306, 0x83}, // RES_CFG[7]: 0->40K, 1->1M; GPIO_RX_EN[2]; GPIO_TX_EN[1], GPIO_OUT[4]; GPIO_IN[3]; GPIO_OUT_DIS[0]: 1->disable
        {0x0307, 0xA2}, // PULL_UPDN_SEL[7:6]: 0->no pullup, 1->Pullup, 2->Pulldown; OUT_TYPE[5]: 1->Push-pull, 0->Open-drain; GPIO_TX_ID[4:0]
        {0x033D, 0x22},
        {0x0374, 0x22},
        {0x03AA, 0x22},
    };
#if 0
    struct max_reg_pair map_pps_trigger[] = {
        /* MFP9 pps, TX */
        {0x031C, 0x83}, // RES_CFG[7]: 0->40K, 1->1M; GPIO_RX_EN[2]; GPIO_TX_EN[1], GPIO_OUT[4]; GPIO_IN[3]; 
        {0x031D, 0x1D}, // PULL_UPDN_SEL[7:6]: 0->no pullup, 1->Pullup, 2->Pulldown; OUT_TYPE[5]: 1->Push-pull, 0->Open-drain; GPIO_TX_ID[4:0]
        {0x0354, 0x3D},
        {0x038A, 0x3D},
        {0x03C1, 0x3D},
    };
#endif
    dev_info(dev, "%s start\n", __func__);

    map_fsync_trigger[2].addr = 0x300 + priv->fsync_mfp_x * 3 + priv->fsync_mfp_x / 5;
    map_fsync_trigger[3].addr = map_fsync_trigger[2].addr + 1;
    map_fsync_trigger[4].addr = 0x337 + priv->fsync_mfp_x * 3 + (priv->fsync_mfp_x + 2) / 5;
    map_fsync_trigger[5].addr = 0x36D + priv->fsync_mfp_x * 3 + (priv->fsync_mfp_x + 4) / 5;
    map_fsync_trigger[6].addr = 0x3A4 + priv->fsync_mfp_x * 3 + (priv->fsync_mfp_x + 1) / 5;
    err |= max96712_set_registers(dev, map_fsync_trigger, ARRAY_SIZE(map_fsync_trigger));

#if 0
    // PPS Trigger
    map_pps_trigger[0].addr = 0x300 + priv->pps_mfp_x * 3 + priv->fsync_mfp_x / 5;
    map_pps_trigger[1].addr = map_pps_trigger[0].addr + 1;
    map_pps_trigger[2].addr = 0x337 + priv->pps_mfp_x * 3 + (priv->fsync_mfp_x + 2) / 5;
    map_pps_trigger[3].addr = 0x36D + priv->pps_mfp_x * 3 + (priv->fsync_mfp_x + 4) / 5;
    map_pps_trigger[4].addr = 0x3A4 + priv->pps_mfp_x * 3 + (priv->fsync_mfp_x + 1) / 5;
    err |= max96712_set_registers(dev, map_pps_trigger, ARRAY_SIZE(map_pps_trigger));
#endif

    if (err == 0)
        dev_info(dev, "%s done\n", __func__);
    else
        dev_err(dev, "%s failed, err %d\n", __func__, err);

    return err;
}
EXPORT_SYMBOL(max96712_init_tx_gpio);

int max96712_reset_dev(struct device *dev, u8 link_id)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int ret, link_state;
    // if links init no finish, can't reset
    if (priv->links_init_flag) {
        dev_err(dev, "links init no finish, can't reset max96712\n");
        return 0;
    }

    max96712_get_link_state(dev, link_id, &link_state);
    if(link_state == 0) {
        dev_err(dev, "link %d is not connected, no need reset max96712\n", link_id);
        return -EINVAL;
    }

    max96712_power_off(dev);
    msleep(600);
    ret = max96712_power_on(dev);
    if (ret) {
        dev_err(dev, "power on failed, %d\n", ret);
        return ret;
    }
    msleep(200);

    /* Serializer i2c address trans */
    ret = max96712_seri_i2c_addr_trans(dev);
    if(ret) {
        dev_err(dev, "Serializer i2c address change failed, %d\n", ret);
        return ret;
    }

    ret = max96712_init_settings(dev);
    if(ret) {
        dev_err(dev, "max96712 init settings failed, %d\n", ret);
        return ret;
    }

    ret = max96712_set_snr_proxy_addr(dev);
    if(ret) {
        dev_err(dev, "max96712 set_snr_proxy_addr failed, %d\n", ret);
        return ret;
    }

    ret = max96712_set_all_links_sensor_off(dev);
    if(ret){
        dev_err(dev, "max96712_set_all_links_sensor_off failed, %d\n", ret);
        return ret;
    }
    /*set daymode by fault*/
    dev_info(dev, "%s: success\n", __func__);

    return ret;
}
EXPORT_SYMBOL(max96712_reset_dev);

int max96712_get_link_state(struct device *dev, u8 link_id, int *value)
{
    int ret;

    ret = max96712_read_link_lock(dev, link_id);
    if(ret >= 0)
        *value = ret;

    dev_info(dev, "%s, %d\n", __func__, ret);

    return ret;
}
EXPORT_SYMBOL(max96712_get_link_state);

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
    [ORB_LINKA] = MAX96712_DEC_ERR_A_ADDR,
    [ORB_LINKB] = MAX96712_DEC_ERR_B_ADDR,
    [ORB_LINKC] = MAX96712_DEC_ERR_C_ADDR,
    [ORB_LINKD] = MAX96712_DEC_ERR_D_ADDR,
};

/**
 * max96712_get_gmsl_status - Get MAX96712 deserializer GMSL status
 * @dev: deserializer device (orb->dser_dev)
 * @cam_type: camera type (orb_cam_type_e)
 * @link_id: GMSL link ID (ORB_LINKA~D, orb->dser_link)
 * @pipe_id: PIPE ID (GMSL data channel)
 * @status: output param, all GMSL status bits (64-bit), must be initialized
 *
 * Implements orb_deser_ops->get_gmsl_status
 */
int max96712_get_gmsl_status(struct device *dev, orb_cam_type_e cam_type,
                             u8 link_id, u8 pipe_id, __u64 *status)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    const struct cam_status_bits *status_bits;
    int ret = 0;
    u8 val;
    int link_state;

    if (!dev || !status || !priv || cam_type >= ORB_CAM_TYPE_COUNT ||
        link_id >= MAX96712_MAX_LINKS || link_id >= ARRAY_SIZE(g_dec_err_reg_tab) ||
        pipe_id >= MAX96712_MAX_PIPES) {
        dev_err(dev, "invalid param: dev=%p priv=%p cam=%d link=%d pipe=%d\n",
                dev, priv, cam_type, link_id, pipe_id);
        return -EINVAL;
    }

    status_bits = &g_cam_status_map[cam_type];

    // Pipe ID adaptation: adjust when Port B is not connected
    if (priv->is_port_b_connected == 0 && priv->csi_mode == MAX96712_CSI_MODE_2X4 && pipe_id >= CSI_VC_MAX_NUMS) {
        pipe_id -= CSI_VC_MAX_NUMS;
        dev_dbg(dev, "port B disconnected, pipe_id adjusted to %d\n", pipe_id);
    }

    // Read link lock status

    ret = max96712_get_link_state(dev, link_id, &link_state);

    if (ret < 0) {
        dev_err(dev, "get link %d state failed, all %d retries done (ret=%d)\n",
                link_id, ORBBEC_I2C_RETRY_CNT, ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    } else {
        // Update link lock status: locked -> clear unlock bit, unlocked -> set unlock bit
        UPDATE_GMSL_STATUS(status, link_state, GMSL_STATUS_LINK_UNLOCKED, 0);
        dev_dbg(dev, "LINK %d %s\n", link_id, link_state ? "LOCKED" : "UNLOCKED");
        if (!link_state) {
            dev_warn(dev, "LINK %d UNLOCKED\n", link_id);
        }
    }

    // Read SER PIPE status
    ret = max96712_read_reg_with_addr(dev, TO_SERI_ADDR(link_id), g_ser_pipe_status_addr_tab[pipe_id], &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d SER pipe status:0x%04x = 0x%02x\n", link_id, cam_type, g_ser_pipe_status_addr_tab[pipe_id], val);
        UPDATE_GMSL_STATUS(status, (val & SER_PIPE_PCLK_DET_BIT), status_bits->pclk_undetected, 0);
        UPDATE_GMSL_STATUS(status, (val & SER_PIPE_DRIFT_ERR_BIT), status_bits->drift_err, 1);
        UPDATE_GMSL_STATUS(status, (val & SER_PIPE_OVERFLOW_BIT), status_bits->overflow, 1);
    }

    // Read DESER PIPE status
    ret = max96712_read_reg(dev, g_deser_pipe_status_addr_tab[pipe_id], &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d DESER pipe status:0x%04x = 0x%02x\n", link_id, cam_type, g_deser_pipe_status_addr_tab[pipe_id], val);
        UPDATE_GMSL_STATUS(status, (val & DESER_PIPE_VID_LOCK_BIT), status_bits->vid_unlock, 0);
        UPDATE_GMSL_STATUS(status, (val & DESER_PIPE_PKT_DET_BIT), status_bits->pkt_undetected, 0);
    } else {
        dev_err(dev, "read DESER pipe status failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read DESER PIPE CRC status
    ret = max96712_read_reg(dev, g_deser_pipe_crc_status_addr_tab[pipe_id], &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d DESER CRC status:0x%04x = 0x%02x\n", link_id, cam_type, g_deser_pipe_crc_status_addr_tab[pipe_id], val);
        UPDATE_GMSL_STATUS(status, (val & DESER_PIPE_LINE_CRC_BIT), status_bits->line_crc_err, 1);
    } else {
        dev_err(dev, "read DESER pipe CRC status failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read BACKTOP25 - line memory error status
    ret = max96712_read_reg(dev, MAX96712_BACKTOP25_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d BACKTOP25:0x%04x = 0x%02x\n", link_id, cam_type, MAX96712_BACKTOP25_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & (MAX96712_LINE_MEM_ERR_BIT << pipe_id)), status_bits->line_mem_err, 1);
    } else {
        dev_err(dev, "read BACKTOP25 failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read BACKTOP1 - CSI PLL lock status
    ret = max96712_read_reg(dev, MAX96712_BACKTOP1_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d BACKTOP1:0x%04x = 0x%02x\n", link_id, cam_type, MAX96712_BACKTOP1_ADDR, val);
        if (priv->csi_mode == MAX96712_CSI_MODE_2X4) {
            if (priv->is_port_b_connected)
                UPDATE_GMSL_STATUS(status, (val & (MAX96712_CSIPLL_LOCK_BIT << ((link_id > 1) ? 2 : 1))), GMSL_STATUS_MIPI_PLL_UNLOCKED, 0);
            else
                UPDATE_GMSL_STATUS(status, (val & (MAX96712_CSIPLL_LOCK_BIT << 1)), GMSL_STATUS_MIPI_PLL_UNLOCKED, 0);
        } else {
            if (priv->is_port_b_connected)
                UPDATE_GMSL_STATUS(status, (val & (MAX96712_CSIPLL_LOCK_BIT << link_id)), GMSL_STATUS_MIPI_PLL_UNLOCKED, 0);
            else
                UPDATE_GMSL_STATUS(status, (val & (MAX96712_CSIPLL_LOCK_BIT << ((link_id > 1) ? 1 : 0))), GMSL_STATUS_MIPI_PLL_UNLOCKED, 0);
        }
    } else {
        dev_err(dev, "read BACKTOP1 failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read MIPI_PHY11 - FIFO overflow/underflow status
    ret = max96712_read_reg(dev, MAX96712_MIPI_PHY11_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d MIPI_PHY20:0x%04x = 0x%02x\n", link_id, cam_type, MAX96712_MIPI_PHY11_ADDR, val);
        UPDATE_GMSL_STATUS(status, ((val & MAX96712_MIPI_PHY_COPY0_OVERFLOW_STATUS_BIT) || \
                                    (val & MAX96712_MIPI_PHY_COPY1_OVERFLOW_STATUS_BIT)), GMSL_STATUS_MIPI_FIFO_OVERFLOW, 1);
        UPDATE_GMSL_STATUS(status, ((val & MAX96712_MIPI_PHY_COPY0_UNDERFLOW_STATUS_BIT) || \
                                    (val & MAX96712_MIPI_PHY_COPY1_UNDERFLOW_STATUS_BIT)), GMSL_STATUS_MIPI_FIFO_UNDERFLOW, 1);
    } else {
        dev_err(dev, "read MIPI_PHY11 failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    ret = max96712_read_reg(dev, MAX96712_DEC_ERR_FLG_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d DEC_ERR_FLG:0x%04x = 0x%02x\n", link_id, cam_type, MAX96712_DEC_ERR_FLG_ADDR, val);
        if (val & (MAX96712_DEC_ERR_FLG_BIT << link_id)) {
            ret = max96712_read_reg(dev, g_dec_err_reg_tab[link_id], &val);
            if (!ret) {
                dev_info(dev, "link%d cam%d DEC_ERR:0x%04x = 0x%02x\n", link_id, cam_type, g_dec_err_reg_tab[link_id], val);
                UPDATE_GMSL_STATUS(status, (val > 0), GMSL_STATUS_LINK_DEC_ERR, 1);
            }
        } else {
            UPDATE_GMSL_STATUS(status, 0, GMSL_STATUS_LINK_DEC_ERR, 1);
        }
    } else {
        dev_err(dev, "read DEC_ERR_FLG failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read INTR5_FLG - EOM error status
    ret = max96712_read_reg(dev, MAX96712_INTR5_FLG_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d INTR5_FLG:0x%04x = 0x%02x\n", link_id, cam_type, MAX96712_INTR5_FLG_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & (MAX96712_LINKA_EOM_ERR_FLG_BIT << link_id)), GMSL_STATUS_LINK_EOM_ERR_FLAG, 1);
    } else {
        dev_err(dev, "read INTR5_FLG failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    // Read CTRL3 - ERRB status
    ret = max96712_read_reg(dev, MAX96712_CTRL3_ADDR, &val);
    if (!ret) {
        dev_info(dev, "link%d cam%d CTRL3:0x%04x = 0x%02x\n", link_id, cam_type, MAX96712_CTRL3_ADDR, val);
        UPDATE_GMSL_STATUS(status, (val & MAX96712_ERRB_ASSERTED), GMSL_STATUS_DESER_ERRB_ASSERTED, 1);
    } else {
        dev_err(dev, "read CTRL3 failed, ret=%d\n", ret);
        *status |= GMSL_STATUS_DESER_I2C_STATUS_ERR;
    }

    return ret;
}
EXPORT_SYMBOL(max96712_get_gmsl_status);

int max96712_get_available_pipe_id(struct device *dev, int dst_vc_id)
{
    struct max96712 *priv = dev_get_drvdata(dev);
    int pipe_id = -1;

    if (dst_vc_id < 0 || dst_vc_id >= MAX96712_MAX_PIPES)
        return -EINVAL;

    if(priv->is_port_b_connected == 0 && priv->csi_mode == MAX96712_CSI_MODE_2X4 && dst_vc_id >= CSI_VC_MAX_NUMS) {
        dst_vc_id = dst_vc_id - CSI_VC_MAX_NUMS; //One MIPI CSI, only 4 VC IDs (VC0–VC3).
    }

    mutex_lock(&priv->lock);

#if 0
    for (int i = 0; i < MAX96712_MAX_PIPES; i++) {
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

    dev_info(dev, "request pipe id, %x\n", dst_vc_id);

    return pipe_id;
}
EXPORT_SYMBOL(max96712_get_available_pipe_id);

int max96712_release_pipe(struct device *dev, u8 link_id, u8 pipe_id)
{
#if 1
    struct max96712 *priv = dev_get_drvdata(dev);

    if (link_id > 3 || pipe_id < 0 || pipe_id >= MAX96712_MAX_PIPES)
        return -EINVAL;

    max96712_write_reg(dev, MAX96712_LINK_RESET_ADDR, 1<<link_id); //link reset oneshot

    mutex_lock(&priv->lock);
    priv->pipes_map &= ~(1<<pipe_id);
    mutex_unlock(&priv->lock);

    max96712_write_reg(dev, MAX96712_PIPE_EN_ADDR, priv->pipes_map); //pipe disable

    dev_info(dev, "release pipe id, 0x%02x\n", priv->pipes_map);
#endif

    return 0;
}
EXPORT_SYMBOL(max96712_release_pipe);

int max96712_reset_oneshot(struct device *dev)
{
    int err = 0;

    dev_info(dev, "%s oneshot reset all link.\n", __func__);
    err = max96712_write_reg(dev, MAX96712_LINK_RESET_ADDR, 0x0f); //0x18, 0x0f -> all link oneshot reset

    return err;
}
EXPORT_SYMBOL(max96712_reset_oneshot);

static int max96712_stats_show(struct seq_file *s, void *data)
{
    return 0;
}

static int max96712_debugfs_open(struct inode *inode, struct file *file)
{
    return single_open(file, max96712_stats_show, inode->i_private);
}

static ssize_t max96712_debugfs_write(struct file *s,
                const char __user *user_buf,
                size_t count, loff_t *ppos)
{
    struct max96712 *priv = ((struct seq_file *)s->private_data)->private;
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
        // max96712_read_reg(&i2c_client->dev, 0x0010, &val);
        return count;
    }

    if (buf[0] == 'n') {
        dev_info(&i2c_client->dev, "%s, set nightmode\n", __func__);
        return count;
    }

    return count;
}


static const struct file_operations max96712_debugfs_fops = {
    .open = max96712_debugfs_open,
    .read = seq_read,
    .write = max96712_debugfs_write,
    .llseek = seq_lseek,
    .release = single_release,
};

int max96712_power_on(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);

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
EXPORT_SYMBOL(max96712_power_on);

void max96712_power_off(struct device *dev)
{
    struct max96712 *priv = dev_get_drvdata(dev);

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
EXPORT_SYMBOL(max96712_power_off);

static int max96712_debugfs_init(const char *dir_name,
                struct dentry **d_entry,
                struct dentry **f_entry,
                struct max96712 *priv)
{
    struct dentry  *dp, *fp;
    char dev_name[20];
    struct i2c_client *i2c_client = priv->i2c_client;
    int err = 0;

    err = snprintf(dev_name, sizeof(dev_name), "max96712_%d", priv->index);
    if (err < 0)
        return -EINVAL;

    dp = debugfs_create_dir(dev_name, NULL);
    if (dp == NULL) {
        dev_err(&i2c_client->dev, "%s: debugfs create dir failed\n", __func__);
        return -ENOMEM;
    }

    fp = debugfs_create_file("max96712", 0644, dp, priv, &max96712_debugfs_fops);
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

static const struct of_device_id max96712_of_match[] = {
    { .compatible = "maxim,obc_max96712", },
    { },
};
MODULE_DEVICE_TABLE(of, max96712_of_match);

static int max96712_parse_dt(struct max96712 *priv, struct i2c_client *client)
{
    struct device_node *node = client->dev.of_node;
    const struct of_device_id *match;
    const char *str_value;
    int value, err = 0;

    if (!node)
        return -EINVAL;

    match = of_match_device(max96712_of_match, &client->dev);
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

    err = of_property_read_string(node, "csi-mode", &str_value);
    if (err < 0) {
        dev_err(&client->dev, "csi-mode property not found\n");
        priv->csi_mode = MAX96712_CSI_MODE_2X4;
    }

    if (!strcmp(str_value, "2x4")) {
        priv->csi_mode = MAX96712_CSI_MODE_2X4;
    } else if (!strcmp(str_value, "4x2")) {
        priv->csi_mode = MAX96712_CSI_MODE_4X2;
    } else {
        priv->csi_mode = MAX96712_CSI_MODE_2X4;
        dev_err(&client->dev, "invalid csi mode\n");
    }

    err = of_property_read_string(node, "port_a_clk", &str_value);
    if (err < 0) {
        dev_err(&client->dev, "port_a_clk property not found\n");
        priv->port_a_clk = CKA_P_N;
    }else {
        // Use strcmp for full string comparison, avoid multi-character constants
        if (strcmp(str_value, "CKA") == 0) {
            priv->port_a_clk = CKA_P_N;
        } else if (strcmp(str_value, "CKB") == 0) {
            priv->port_a_clk = CKB_P_N;
        } else if (strcmp(str_value, "CKC") == 0) {
            priv->port_a_clk = CKC_P_N;
        } else if (strcmp(str_value, "CKD") == 0) {
            priv->port_a_clk = CKD_P_N;
        } else if (strcmp(str_value, "CKE") == 0) {
            priv->port_a_clk = CKE_P_N;
        } else if (strcmp(str_value, "CKF") == 0) {
            priv->port_a_clk = CKF_P_N;
        } else {
            // Unknown string, use default value
            dev_warn(&client->dev, "port_a_clk %s is invalid, use default CKA_P_N\n", str_value);
            priv->port_a_clk = CKA_P_N;
        }
    }

    if (of_get_property(node, "is_port_b_connected", NULL)) {
        priv->is_port_b_connected = 1;
    } else {
        priv->is_port_b_connected = 0;
    }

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

    err = of_property_read_u32(node, "seri-addr", &value);
    if (err) {
        priv->seri_start_addr = 0x48;
        dev_err(&client->dev, "seri-addr not found\n");
    } else {
        priv->seri_start_addr = value;
    }
        
    err = of_property_read_u32(node, "proxy-addr", &value);
    if (err) {
        priv->snr_proxy_addr = 0x20;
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
        priv->link_mask = 0x0F;
        dev_err(&client->dev, "link_mask not found\n");
    } else {
        priv->link_mask = value;
    }

    dev_info(&client->dev, "link_mask: 0x%02x\n", priv->link_mask);

    err = of_property_read_u32(node, "fsync_mfp_index", &value);
    if (err < 0) {
        priv->fsync_mfp_x = 2;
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

static struct regmap_config max96712_regmap_config = {
    .reg_bits = 16,
    .val_bits = 8,
    .cache_type = REGCACHE_NONE, // REGCACHE_RBTREE,
};

#if defined(NV_I2C_DRIVER_STRUCT_PROBE_WITHOUT_I2C_DEVICE_ID_ARG) /* Linux 6.3 */
static int max96712_probe(struct i2c_client *client)
#else
static int max96712_probe(struct i2c_client *client, const struct i2c_device_id *id)
#endif
{
    struct max96712 *priv;
    int err = 0;

    dev_info(&client->dev, "%s: enter\n", __func__);

    priv = devm_kzalloc(&client->dev, sizeof(*priv), GFP_KERNEL);
    priv->i2c_client = client;
    priv->regmap = devm_regmap_init_i2c(priv->i2c_client, &max96712_regmap_config);
    if (IS_ERR(priv->regmap)) {
        dev_err(&client->dev, "regmap init i2c failed: %ld\n", PTR_ERR(priv->regmap));
        return -ENODEV;
    }
    dev_set_drvdata(&client->dev, priv);

    err = max96712_parse_dt(priv, client);   //parse devicetree
    if (err) {
        dev_err(&client->dev, "parse devicetree error, %d\n", err);
        return -EFAULT;
    }

    mutex_init(&priv->lock);

    max96712_power_off(&client->dev);
    msleep(400);
    err = max96712_power_on(&client->dev);
    if (err) {
        dev_err(&client->dev, "power on failed, %d\n", err);
        return err;
    }
    msleep(300);

    err = max96712_debugfs_init(NULL, NULL, NULL, priv);
    if (err)
        return err;

    /* Serializer i2c address trans */
    err = max96712_seri_i2c_addr_trans(&client->dev);
    if(err) {
        dev_err(&client->dev, "Serializer i2c address change failed, %d\n", err);
        return 0; //err;
    }

    err = max96712_init_settings(&client->dev);
    if(err) {
        dev_err(&client->dev, "max96712 init settings failed, %d\n", err);
        return 0; //err;
    }

    err = max96712_set_snr_proxy_addr(&client->dev);
    if(err) {
        dev_err(&client->dev, "max96712 set_snr_proxy_addr failed, %d\n", err);
        return 0; //err;
    }

    err = max96712_set_all_links_sensor_off(&client->dev);
    if(err){
        dev_err(&client->dev, "max96712_set_all_links_sensor_off failed, %d\n", err);
        return 0; //err;
    }
    /*set daymode by fault*/
    dev_info(&client->dev, "%s: success\n", __func__);

    return 0; //err;
}

#if defined(NV_I2C_DRIVER_STRUCT_REMOVE_RETURN_TYPE_INT) /* Linux 6.1 */
static int max96712_remove(struct i2c_client *client)
#else
static void max96712_remove(struct i2c_client *client)
#endif
{
    struct max96712 *priv;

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

static const struct i2c_device_id max96712_id[] = {
    { "obc_max96712", 0 },
    { },
};
MODULE_DEVICE_TABLE(i2c, max96712_id);

static struct i2c_driver max96712_i2c_driver = {
    .driver = {
        .owner = THIS_MODULE,
        .name = "obc_max96712",
        .of_match_table = of_match_ptr(max96712_of_match),
    },
    .probe = max96712_probe,
    .remove = max96712_remove,
    .id_table = max96712_id,
};

module_i2c_driver(max96712_i2c_driver);

MODULE_DESCRIPTION("IO Expander driver max96712");
MODULE_AUTHOR("NVIDIA Corporation");
MODULE_LICENSE("GPL v2");
