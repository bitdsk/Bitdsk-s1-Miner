/*
* Copyright 2026 NXP
* NXP Confidential and Proprietary. This software is owned or controlled by NXP and may only be used strictly in
* accordance with the applicable license terms. By expressly accepting such terms or by downloading, installing,
* activating and/or otherwise using the software, you are agreeing that you have read, and that you agree to
* comply with and are bound by, such license terms.  If you do not agree to be bound by the applicable license
* terms, then you may not retain, install, activate or otherwise use the software.
*/

#ifndef GUI_GUIDER_H
#define GUI_GUIDER_H
#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"

typedef struct
{
  
	lv_obj_t *screen;
	bool screen_del;
	lv_obj_t *screen_cont_1;
	lv_obj_t *screen_label_14;
	lv_obj_t *screen_label_2;
	lv_obj_t *screen_label_5;
	lv_obj_t *screen_label_6;
	lv_obj_t *screen_label_7;
	lv_obj_t *screen_label_8;
	lv_obj_t *screen_label_11;
	lv_obj_t *screen_label_15;
	lv_obj_t *screen_label_17;
	lv_obj_t *screen_label_63;
	lv_obj_t *screen_label_16;
	lv_obj_t *screen_label_64;
	lv_obj_t *screen_label_62;
	lv_obj_t *screen_img_112;
	lv_obj_t *screen_label_68;
	lv_obj_t *screen_label_73;
	lv_obj_t *screen_label_74;
	lv_obj_t *screen_label_75;
	lv_obj_t *screen_cont_0;
	lv_obj_t *screen_label_19;
	lv_obj_t *screen_label_21;
	lv_obj_t *screen_label_20;
	lv_obj_t *screen_img_110;
	lv_obj_t *screen_cont_3;
	lv_obj_t *screen_label_22;
	lv_obj_t *screen_label_23;
	lv_obj_t *screen_label_26;
	lv_obj_t *screen_label_25;
	lv_obj_t *screen_label_31;
	lv_obj_t *screen_label_30;
	lv_obj_t *screen_label_32;
	lv_obj_t *screen_label_33;
	lv_obj_t *screen_label_34;
	lv_obj_t *screen_label_29;
	lv_obj_t *screen_label_weather_icon;
	lv_obj_t *screen_line_1;
	lv_obj_t *screen_line_2;
	lv_obj_t *screen_cont_4;
	lv_obj_t *screen_label_35;
	lv_obj_t *screen_label_36;
	lv_obj_t *screen_label_37;
	lv_obj_t *screen_label_40;
	lv_obj_t *screen_label_39;
	lv_obj_t *screen_label_42;
	lv_obj_t *screen_label_41;
	lv_obj_t *screen_label_44;
	lv_obj_t *screen_label_43;
	lv_obj_t *screen_label_46;
	lv_obj_t *screen_label_45;
	lv_obj_t *screen_label_59;
	lv_obj_t *screen_label_58;
	lv_obj_t *screen_label_60;
	lv_obj_t *screen_cont_price;
	lv_obj_t *screen_label_67;
	lv_obj_t *screen_img_111;
	lv_obj_t *screen_chart_1;
	lv_obj_t *screen_label_69;
	lv_obj_t *screen_label_p5;
	lv_obj_t *screen_label_p4;
	lv_obj_t *screen_label_p3;
	lv_obj_t *screen_label_p2;
	lv_obj_t *screen_label_p1;
	lv_obj_t *screen_label_p6;
	lv_obj_t *screen_label_70;
	lv_obj_t *screen_label_71;
	lv_obj_t *screen_label_72;
}lv_ui;

typedef void (*ui_setup_scr_t)(lv_ui * ui);

void ui_init_style(lv_style_t * style);

void ui_load_scr_animation(lv_ui *ui, lv_obj_t ** new_scr, bool new_scr_del, bool * old_scr_del, ui_setup_scr_t setup_scr,
                           lv_scr_load_anim_t anim_type, uint32_t time, uint32_t delay, bool is_clean, bool auto_del);

void ui_animation(void * var, int32_t duration, int32_t delay, int32_t start_value, int32_t end_value, lv_anim_path_cb_t path_cb,
                       uint16_t repeat_cnt, uint32_t repeat_delay, uint32_t playback_time, uint32_t playback_delay,
                       lv_anim_exec_xcb_t exec_cb, lv_anim_start_cb_t start_cb, lv_anim_ready_cb_t ready_cb, lv_anim_deleted_cb_t deleted_cb);


void init_scr_del_flag(lv_ui *ui);

void setup_ui(lv_ui *ui);


extern lv_ui guider_ui;


void setup_scr_screen(lv_ui *ui);

LV_IMG_DECLARE(_bg2_320x240);
LV_IMG_DECLARE(_logo_alpha_100x58);
LV_IMG_DECLARE(_logo_alpha_188x101);

LV_IMG_DECLARE(_Gemini_Generated_Image_dzbpphdzbpphdzbp_320x240);

LV_IMG_DECLARE(_Gemini_Generated_Image_dzbpphdzbpphdzbp_320x240);

LV_IMG_DECLARE(_Gemini_Generated_Image_dzbpphdzbpphdzbp_320x240);
LV_IMG_DECLARE(_logo_alpha_67x43);

LV_FONT_DECLARE(lv_font_digital7_10)
LV_FONT_DECLARE(lv_font_montserratMedium_16)
LV_FONT_DECLARE(lv_font_digital7_80)
LV_FONT_DECLARE(lv_font_SourceHanSerifSC_Regular_11)
LV_FONT_DECLARE(lv_font_digital7_15)
LV_FONT_DECLARE(lv_font_Adventpro_regular_15)
LV_FONT_DECLARE(lv_font_digital7_14)
LV_FONT_DECLARE(lv_font_montserratMedium_10)
LV_FONT_DECLARE(lv_font_digital7_11)
LV_FONT_DECLARE(lv_font_digital7_65)
LV_FONT_DECLARE(lv_font_Antonio_Regular_12)
LV_FONT_DECLARE(lv_font_montserratMedium_14)
LV_FONT_DECLARE(lv_font_digital7_16)
LV_FONT_DECLARE(lv_font_Antonio_Regular_18)
LV_FONT_DECLARE(lv_font_cccc99_87)
LV_FONT_DECLARE(lv_font_montserratMedium_20)
LV_FONT_DECLARE(lv_font_digital7_40)
LV_FONT_DECLARE(lv_font_digital7_20)
LV_FONT_DECLARE(lv_font_montserratMedium_9)
LV_FONT_DECLARE(lv_font_montserratMedium_12)
LV_FONT_DECLARE(lv_font_montserratMedium_8)


#ifdef __cplusplus
}
#endif
#endif
