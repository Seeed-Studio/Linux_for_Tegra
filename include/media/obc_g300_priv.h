/*
 * obc_g300_priv.h - Orbbec G300 camera driver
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
#include <linux/types.h>

#ifndef _OBC_G300_PRIV_H_
#define _OBC_G300_PRIV_H_

#define ORBBEC_GMSL_CAMERA_DRIVER_VERSION "1.2.21(JP7.2)"
#define CONFIG_TEGRA_CAMERA_PLATFORM  1

//---------------------------------------------------------------------------
#define MAX_I2C_PACKET_SIZE 	240

#define ORB_FORMARS_MAX     	5
#define ORB_RESOLUTIONS_MAX    	30

#define ORB_METADATA_IN_IMAGE_FIRST_ROW 		1
#define ORB_METADATA_IN_EMB 		            0
#define MAX9296_MAX_LINKS   2
#define MAX96712_MAX_LINKS  4

#define GEMINI_335LG_PID    0x080B
#define GEMINI_338LG_PID    0x081A  //
#define CAM_5530_PID        0x0819  //

#define GEMINI_345LG_PID    0x0813
#define DABAI_AL_PID        0x0A13

#define GEMINI_305G_PID     0x0842
#define GEMINI_301G_PID     0x0843
#define GEMINI_309G_PID     0x0845 //

#define ORBBEC_BOOT_PID     0x0501

//---------------------------------------------------------------------------
#define GEMINI_305G_SERIES_PID(pid) \
    (((pid) >= 0x0842 && (pid) <= 0x0845) || \
     ((pid) >= 0x0868 && (pid) <= 0x086B))

#define GEMINI_335LG_SERIES_PID(pid) \
    (((pid) >= 0x080B && (pid) <= 0x080D) || \
     ((pid) >= 0x0819 && (pid) <= 0x081A) || \
     ((pid) >= 0x0860 && (pid) <= 0x0867) || \
     ((pid) >= 0x800C && (pid) <= 0x800D) || \
     ((pid) == 0x8004))

#define GEMINI_345LG_SERIES_PID(pid) \
    (((pid) == GEMINI_345LG_PID) || \
     ((pid) == DABAI_AL_PID) || \
     ((pid) >= 0x086C && (pid) <= 0x086F) || \
     ((pid) >= 0x0A20 && (pid) <= 0x0A23))

//---------------------------------------------------------------------------
#define SERIALIZER_PIPE_U_SELECT 		0x8
#define SERIALIZER_PIPE_Z_SELECT 		0x4
#define SERIALIZER_PIPE_Y_SELECT 		0x2
#define SERIALIZER_PIPE_X_SELECT 		0x1
#define SERIALIZER_PIPE_NO_SELECT 		0x0

#define ORBBEC_I2C_RETRY_CNT		10      // 最大重试次数（含首次）
#define ORBBEC_I2C_RETRY_DELAY      10      // 重试间隔（毫秒），可选配置
#define MAX9296A_RETRY_DELAY_US   	100     // 重试间隔（微秒）
#define MAX96712_RETRY_DELAY_US   	100     // 重试间隔（微秒）

#define WORK_MODE_HASH_CODE_LEN 16 // bytes, MD5/SHA1
#define WORK_MODE_DESC_STR_LEN 32
#define WORK_MODE_DESC_VER 0x0000


struct orbbec_header {
	u16 len;
    u16 code;
    u16 index;
};

struct orbbec_msg_body {
	uint16_t res;
	uint16_t prop_ver;
    uint8_t  data[MAX_I2C_PACKET_SIZE - 4];
};

struct orbbec_msg_body1 {
	uint16_t res;
    uint8_t  data[MAX_I2C_PACKET_SIZE - 2];
};

struct orbbec_set_imu_cmd {
	uint16_t prop_code0;
	uint16_t prop_code1;
	uint16_t value0;
	uint16_t value1;
};

struct orbbec_set_stream_cmd {
	uint8_t stream_type;
	uint8_t res;
	uint8_t format;
	uint8_t fps;
};

struct orbbec_cmd {
	struct orbbec_header header;
	union {
		uint8_t _data[MAX_I2C_PACKET_SIZE];
        struct orbbec_msg_body msg_body;
		struct orbbec_msg_body1 msg_body1;
		struct orbbec_set_stream_cmd set_stream_cmd;
		struct orbbec_set_imu_cmd set_imu_cmd;
	};
};

struct orbbec_device_info {
	uint16_t vid;
	uint16_t pid;
	uint8_t  sn[16];
    uint8_t  asic_sn[16];
	uint16_t video_type;
	uint16_t sub_num;
	uint32_t cam_num;
};

typedef struct {
    char    firmware_version[16];   /* Firmware version number */
    char    hardware_version[16];   /* Hardware version number */
    char    sdk_version[16];        /* Minimum supported SDK version number */
    char    depth_chip[16];         /* Depth chip model */
    char    system_chip[16];        /* System chip model */
    char    serial_number[16];      /* Serial number */
    int32_t device_type;            /* Device type */
    char    device_name[16];        /* Device name */
    char    sub_system_version[16];  /* Subsystem version number */
    char    reserved[32];          /* Reserved field */
} orbbec_device_version_info;

typedef struct
{
    uint32_t upsample_en:1;
    uint32_t bypass_ref:1;
    uint32_t orig_ir_streams:1;
    uint32_t rectify_out_mirror_state:1;
    uint32_t interleave_stream_state:1;
    uint32_t mipi_channel_status:1;
    uint32_t custom_preset_flag:1;
    uint32_t reserved:25;
} orbbec_dev_option;

typedef struct work_mode_desc {
    uint8_t hash[WORK_MODE_HASH_CODE_LEN];
    uint8_t desc[WORK_MODE_DESC_STR_LEN];
    orbbec_dev_option dev_option;
} orbbec_work_mode_desc;

//---------------------------------------------------------------------------
typedef enum {
	ORB_CAM_DEPTH,
	ORB_CAM_COLOR,
	ORB_CAM_IR_L,
	ORB_CAM_IR_R,
	ORB_CAM_TYPE_COUNT,
} orb_cam_type_e;

typedef enum {
	ORB_LINKA,
	ORB_LINKB,
	ORB_LINKC,
	ORB_LINKD,
	ORB_LINK_COUNT,
} orb_link_nums;

#ifdef CONFIG_TEGRA_CAMERA_PLATFORM
#include <media/camera_common.h>
#define orb_mux_subdev camera_common_data
#else
struct orb_mux_subdev {
	struct v4l2_subdev subdev;
};
#endif

struct orb_resolution {
	u16 width;
	u16 height;
	u8 n_framerates;
	const u16 *framerates;
};

struct orb_format {
	unsigned int n_resolutions;
	struct orb_resolution *resolutions;
	u32 mbus_code;
	u8 data_type;
};

struct orb_sensor {
	struct orb_mux_subdev sd;
	struct media_pad pad;
	struct v4l2_mbus_framefmt format;
	struct {
		struct orb_format *format;
		struct orb_resolution *resolution;
		u16 framerate;
	} config;
	bool streaming;
	/*struct orb_vchan *vchan;*/
	struct orb_format *formats;
	unsigned int n_formats;
	s16 pipe_id;
};


struct orb_ctrls {
	struct v4l2_ctrl_handler handler;
	// struct {
		struct v4l2_ctrl *log;
		struct v4l2_ctrl *fw_version;
		struct v4l2_ctrl *gvd;
		struct v4l2_ctrl *get_depth_calib;
		struct v4l2_ctrl *set_depth_calib;
		struct v4l2_ctrl *get_coeff_calib;
		struct v4l2_ctrl *set_coeff_calib;
		struct v4l2_ctrl *ae_roi_get;
		struct v4l2_ctrl *ae_roi_set;
		struct v4l2_ctrl *ae_setpoint_get;
		struct v4l2_ctrl *ae_setpoint_set;
		struct v4l2_ctrl *erb;
		struct v4l2_ctrl *ewb;
		struct v4l2_ctrl *hwmc;
		struct v4l2_ctrl *auto_exp;
		struct v4l2_ctrl *exposure;
		/* in ORB manual gain only works with manual exposure */
		struct v4l2_ctrl *gain;
		struct v4l2_ctrl *backlight;
		struct v4l2_ctrl *brightness;
		struct v4l2_ctrl *contrast;
		struct v4l2_ctrl *gamma;
		struct v4l2_ctrl *hue;
		struct v4l2_ctrl *saturation;
		struct v4l2_ctrl *sharpness;
		struct v4l2_ctrl *whitebalance;
		struct v4l2_ctrl *autowhitebalance;
		struct v4l2_ctrl *powerlinefreq;
		struct v4l2_ctrl *aepriority;
		//struct v4l2_ctrl *focus_absolute;

		struct v4l2_ctrl *set_date;
		struct v4l2_ctrl *reset_device_link;
		struct v4l2_ctrl *reset_device;
		struct v4l2_ctrl *pps_trigger;
		struct v4l2_ctrl *set_datelen;
		struct v4l2_ctrl *get_date;
		struct v4l2_ctrl *get_pid_sn;
		struct v4l2_ctrl *get_version;
		struct v4l2_ctrl *get_imu_fps;
		//struct v4l2_ctrl *get_imu_stock;
		struct v4l2_ctrl *get_imu_data;
		struct v4l2_ctrl *get_link_state;
		struct v4l2_ctrl *get_metadata_place;
		struct v4l2_ctrl *get_gmsl_status;
	// };
};

struct max_reg_pair {
	u16 addr;
	u8 val;
};

struct orb_deser_ops {
	int (*init)(struct device *dev);
	u8 (*get_link_map)(struct device *dev);
	u8 (*get_link_init_flag)(struct device *dev);
	int (*init_tx_gpio)(struct device *dev);
	void (*set_link_init_flag)(struct device *dev, u8 link);
	int (*get_link_state)(struct device *dev, u8 link_id, int *value);
	int (*get_available_pipe)(struct device *dev, int dst_vc_id);
	int (*set_pipe)(struct device *dev, u8 link_id, u8 pipe_id,
				 u8 data_type1_src, u8 data_type1_dst, u8 data_type2, u8 src_vc_id, u8 dst_vc_id);
	u8 (*check_pipe_lock)(struct device *dev);
	int (*release_pipe)(struct device *dev, u8 link_id, u8 pipe_id);
	int (*power_on)(struct device *dev);
	void (*power_off)(struct device *dev);
	int (*reset_dev)(struct device *dev, u8 link_id);
	int (*write_seri_reg)(struct device *dev, u8 link_id, u16 addr, u8 val);
	int (*write_seri_tab)(struct device *dev, u8 link_id, struct max_reg_pair buf[], u16 size);
	int (*write_sensor)(struct device *dev, u8 link_id, void *data, u16 length);
	int (*read_sensor)(struct device *dev, u8 link_id, void *data, u16 length);
	int (*reset_oneshot)(struct device *dev);
	int (*get_gmsl_status)(struct device *dev, orb_cam_type_e cam_type, u8 link_id, u8 pipe_id, __u64 *status);
};

struct orbbec_device_info_cache;

struct orb {
	struct orb_sensor sensor;
	struct orb_resolution orb_depth_sizes[ORB_FORMARS_MAX][ORB_RESOLUTIONS_MAX];
	struct orb_resolution orb_ir_l_sizes[ORB_FORMARS_MAX][ORB_RESOLUTIONS_MAX];
	struct orb_resolution orb_ir_r_sizes[ORB_FORMARS_MAX][ORB_RESOLUTIONS_MAX];
	struct orb_resolution orb_rgb_sizes[ORB_FORMARS_MAX][ORB_RESOLUTIONS_MAX];
	struct orb_resolution orb_default_sizes[ORB_FORMARS_MAX][ORB_RESOLUTIONS_MAX];
	struct orb_format orb_depth_formats[ORB_FORMARS_MAX];
	struct orb_format orb_default_formats[ORB_FORMARS_MAX];
	struct orb_format orb_ir_l_formats[ORB_FORMARS_MAX];
	struct orb_format orb_ir_r_formats[ORB_FORMARS_MAX];
	struct orb_format orb_rgb_formats[ORB_FORMARS_MAX];
	struct orb_ctrls ctrls;
	struct i2c_client *client;
	/* All below pointers are used for writing, cannot be const */
	struct mutex lock;
	struct regmap *regmap;
	struct regulator *vcc;
	//const struct orb_variant *variant;
	struct device *dser_dev;
	const struct orb_deser_ops *deser_ops;

	struct orbbec_device_info device_info;
	struct orbbec_device_info_cache *device_info_cache;
	u8 src_vc; //source vc id, form max9295d
	u8 dst_vc; //destination vc id, to max9296
	u8 dser_link; //max9296 link port A,B,C,D
	u8 max_link_num;
	// u8 dev_real_addr;  //g3xx sensor real address, 0x66
	// u8 dev_proxy_addr; //sensor proxy address, 0x1a/0x1b -> 0x66
	orb_cam_type_e cam_type;
	u16 imu_fps;
	u8 embedded_metadata_height;
	int pps_gpios;
	int orb_depth_formats_num;
	int orb_default_formats_num;
	int orb_ir_l_formats_num;
	int orb_ir_r_formats_num;
	int orb_rgb_formats_num;

	/* Static command buffer to avoid frequent kmalloc/kfree */
	struct orbbec_cmd orbbec_cmd_buffer;
};

extern int orbbec_probing;
typedef enum {
	GMSL_STATUS_DESER_I2C_STATUS_ERR     			 = (1ULL << 0),    // 解串器I2C传输状态：0=正常，1=存在异常
	GMSL_STATUS_LINK_UNLOCKED                 		 = (1ULL << 1),    // Link锁定状态：0=已锁定，1=未锁定
    GMSL_STATUS_SER_I2C_STATUS_ERR     				 = (1ULL << 2),    // 串器I2C传输状态：0=正常，1=存在异常
	GMSL_STATUS_CAMERA_I2C_STATUS_ERR     			 = (1ULL << 3),    // 相机I2C传输状态：0=正常，1=存在异常
    GMSL_STATUS_SER_DEPTH_PIPE_PCLK_UNDETECTED       = (1ULL << 4),    // 串行器深度PIPE PCLK检测：0=检测到，1=未检测到
    GMSL_STATUS_SER_DEPTH_PIPE_OVERFLOW              = (1ULL << 5),    // 串行器深度PIPE带宽溢出：0=正常，1=溢出
    GMSL_STATUS_SER_DEPTH_PIPE_DRIFT_ERR             = (1ULL << 6),    // 串行器深度PIPE PCLK漂移错误：0=正常，1=错误
    GMSL_STATUS_DESER_DEPTH_PIPE_VID_UNLOCK          = (1ULL << 7),    // 解串器深度视频PIPE锁定：0=已锁定，1=未锁定
    GMSL_STATUS_DESER_DEPTH_PIPE_PKT_UNDETECTED      = (1ULL << 8),    // 解串器深度PIPE数据包检测：0=检测到充足的数据包，1=未检测到充足的数据包
    GMSL_STATUS_DESER_DEPTH_PIPE_LINE_CRC_ERR        = (1ULL << 9),    // 解串器深度PIPE行CRC_ERR错误：0=无错误，1=存在错误
    GMSL_STATUS_DESER_DEPTH_PIPE_LINE_MEM_ERR        = (1ULL << 10),   // 解串器深度PIPE行内存错误：0=无错误，1=存在错误
	GMSL_STATUS_SER_COLOR_PIPE_PCLK_UNDETECTED       = (1ULL << 11),   // 串行器RGB PIPE PCLK检测：0=检测到，1=未检测到
    GMSL_STATUS_SER_COLOR_PIPE_OVERFLOW              = (1ULL << 12),   // 串行器RGB PIPE带宽溢出：0=正常，1=溢出
    GMSL_STATUS_SER_COLOR_PIPE_DRIFT_ERR             = (1ULL << 13),   // 串行器RGB PIPE PCLK漂移错误：0=正常，1=错误
    GMSL_STATUS_DESER_COLOR_PIPE_VID_UNLOCK          = (1ULL << 14),   // 解串器RGB视频PIPE锁定：0=已锁定，1=未锁定
    GMSL_STATUS_DESER_COLOR_PIPE_PKT_UNDETECTED      = (1ULL << 15),   // 解串器RGB PIPE数据包检测：0=检测到充足的数据包，1=未检测到充足的数据包
    GMSL_STATUS_DESER_COLOR_PIPE_LINE_CRC_ERR        = (1ULL << 16),   // 解串器RGB PIPE行CRC_ERR错误：0=无错误，1=存在错误
    GMSL_STATUS_DESER_COLOR_PIPE_LINE_MEM_ERR        = (1ULL << 17),   // 解串器RGB PIPE行内存错误：0=无错误，1=存在错误
	GMSL_STATUS_SER_IR_L_PIPE_PCLK_UNDETECTED        = (1ULL << 18),   // 串行器IR_L PIPE PCLK检测：0=检测到，1=未检测到
    GMSL_STATUS_SER_IR_L_PIPE_OVERFLOW               = (1ULL << 19),   // 串行器IR_L PIPE带宽溢出：0=正常，1=溢出
    GMSL_STATUS_SER_IR_L_PIPE_DRIFT_ERR              = (1ULL << 20),   // 串行器IR_L PIPE PCLK漂移错误：0=正常，1=错误
    GMSL_STATUS_DESER_IR_L_PIPE_VID_UNLOCK           = (1ULL << 21),   // 解串器IR_L视频PIPE锁定：0=已锁定，1=未锁定
    GMSL_STATUS_DESER_IR_L_PIPE_PKT_UNDETECTED       = (1ULL << 22),   // 解串器IR_L PIPE数据包检测：0=检测到充足的数据包，1=未检测到充足的数据包
    GMSL_STATUS_DESER_IR_L_PIPE_LINE_CRC_ERR         = (1ULL << 23),   // 解串器IR_L PIPE行CRC_ERR错误：0=无错误，1=存在错误
    GMSL_STATUS_DESER_IR_L_PIPE_LINE_MEM_ERR         = (1ULL << 24),   // 解串器IR_L PIPE行内存错误：0=无错误，1=存在错误
	GMSL_STATUS_SER_IR_R_PIPE_PCLK_UNDETECTED        = (1ULL << 25),   // 串行器IR_R PIPE PCLK检测：0=检测到，1=未检测到
    GMSL_STATUS_SER_IR_R_PIPE_OVERFLOW               = (1ULL << 26),   // 串行器IR_R PIPE带宽溢出：0=正常，1=溢出
    GMSL_STATUS_SER_IR_R_PIPE_DRIFT_ERR              = (1ULL << 27),   // 串行器IR_R PIPE PCLK漂移错误：0=正常，1=错误
    GMSL_STATUS_DESER_IR_R_PIPE_VID_UNLOCK           = (1ULL << 28),   // 解串器IR_R视频PIPE锁定：0=已锁定，1=未锁定
    GMSL_STATUS_DESER_IR_R_PIPE_PKT_UNDETECTED       = (1ULL << 29),   // 解串器IR_R PIPE数据包检测：0=检测到充足的数据包，1=未检测到充足的数据包
    GMSL_STATUS_DESER_IR_R_PIPE_LINE_CRC_ERR         = (1ULL << 30),   // 解串器IR_R PIPE行CRC_ERR错误：0=无错误，1=存在错误
    GMSL_STATUS_DESER_IR_R_PIPE_LINE_MEM_ERR         = (1ULL << 31),   // 解串器IR_R PIPE行内存错误：0=无错误，1=存在错误
	GMSL_STATUS_MIPI_PLL_UNLOCKED             		 = (1ULL << 32),   // MIPI CSI PLL锁定：0=已锁定，1=未锁定
    GMSL_STATUS_MIPI_FIFO_OVERFLOW          		 = (1ULL << 33),   // MIPI FIFO溢出：0=无溢出，1=溢出
    GMSL_STATUS_MIPI_FIFO_UNDERFLOW         		 = (1ULL << 34),   // MIPI FIFO下溢：0=无下溢，1=下溢
	GMSL_STATUS_LINK_DEC_ERR                		 = (1ULL << 35),   // Link解码错误：0=无错误，1=存在错误
    GMSL_STATUS_LINK_EOM_ERR_FLAG              		 = (1ULL << 36),   // Link EOM眼图监测器错误：0=无错误，1=存在错误
    GMSL_STATUS_DESER_ERRB_ASSERTED         		 = (1ULL << 37),   // 解串器ERRB置位：0=未置位，1=已置位
} gmsl_status_t;

struct v4l2_gmsl_status {
    __u64 gmsl_status;
};
//---------------------------------------------------------------------------
int max9295d_set_pipe(struct orb *state, u8 link_id, u8 pipe_id, u8 data_type1, u8 data_type2, u8 src_vc_id);
int max9295d_release_pipe(struct orb *state, u8 pipe_id);
int max9295d_init_settings(struct orb *state, u8 link_id);
int max9295d_set_orbbec_on(struct orb *state, u8 link_id);
int max9295d_set_orbbec_off(struct orb *state, u8 link_id);
int max9295d_set_pipe_from(struct orb *state, u8 link_id, u8 port_a_select, u8 port_b_select);

int orbbec_reset_device_link(struct orb *state, s32 value);

//---------------------------------------------------------------------------
int orbbec_get_frame_profile_data(struct orb *state, void * data, int offset, int length);
int orbbec_get_frame_profile_len(struct orb *state, void * data);
int orbbec_get_deviceinfo(struct orb *state, void *vid, void *pid, void *sn, void *asic_sn);
int orbbec_device_info_cache_get(struct orb *state);
void orbbec_device_info_cache_put(struct orb *state);
void orbbec_device_info_cache_invalidate(struct orb *state);
int sensor_stream_opt(struct orb *state, struct orbbec_set_stream_cmd *strcmd, int on);
int orbbec_get_version(struct orb *state, void * data);
void parse_and_print_version_info(struct orb *state, struct orbbec_cmd *cmd);
int orbbec_is_factory_calib_mode(struct orb *state);

int orb_ctrl_init(struct orb *state);
int orbbec_set_metadata_place(struct orb *state, u8 data);
int orbbec_get_metadata_place(struct orb *state, u8 *data);
#endif
