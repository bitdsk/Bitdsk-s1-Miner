/*
* Copyright 2023 NXP
* NXP Confidential and Proprietary. This software is owned or controlled by NXP and may only be used strictly in
* accordance with the applicable license terms. By expressly accepting such terms or by downloading, installing,
* activating and/or otherwise using the software, you are agreeing that you have read, and that you agree to
* comply with and are bound by, such license terms.  If you do not agree to be bound by the applicable license
* terms, then you may not retain, install, activate or otherwise use the software.
*/


/*********************
 *      INCLUDES
 *********************/
#include <stdio.h>
#include "lvgl.h"
#include "custom.h"
#include "gui_guider.h"
#include "esp_log.h"


extern lv_ui guider_ui;


void screen_switch_event_handler(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    

    if (code == LV_EVENT_CLICKED) {

        if(!lv_obj_has_flag(guider_ui.screen_cont_0, LV_OBJ_FLAG_HIDDEN)){
            return;
        }


            lv_obj_t *current_target = lv_event_get_current_target(e);
            lv_obj_t *actual_target = lv_event_get_target(e);


            if (actual_target != current_target) {
                
                return; 
            }



           
            bool cont_1_hidden = lv_obj_has_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
            bool cont_3_hidden = lv_obj_has_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
            bool cont_price_hidden = lv_obj_has_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);

          
            if (!cont_1_hidden) {
  
                lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                
            } else if (!cont_3_hidden) {

                lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                
            } else if (!cont_price_hidden) {

                lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                
            } else {

                lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
            }

        



    }else if (code == LV_EVENT_PRESSING) {

        ESP_LOGW("LVGL_EVENT", "Received PRESSING event. (Potential Long Press/Drag)");
    } else if (code == LV_EVENT_RELEASED) {

        ESP_LOGW("LVGL_EVENT", "Received RELEASED event.");
    }


}


void price_to_return_event_handler(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        lv_obj_t *current_target = lv_event_get_current_target(e);
        lv_obj_t *actual_target = lv_event_get_target(e);
        lv_ui *ui = (lv_ui *)lv_event_get_user_data(e);
        

        if (actual_target == current_target) {
            ESP_LOGI("LVGL_EVENT", "Price Container CLICKED BACKGROUND. Returning to cont_1.");
            

            lv_obj_add_flag(ui->screen_cont_price, LV_OBJ_FLAG_HIDDEN);
            

            lv_obj_clear_flag(ui->screen_cont_4, LV_OBJ_FLAG_HIDDEN);
        }
    }
}



void cont4_to_price_event_handler(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    

    if (code == LV_EVENT_CLICKED) {
        lv_ui *ui = (lv_ui *)lv_event_get_user_data(e);
        

        lv_obj_add_flag(ui->screen_cont_4, LV_OBJ_FLAG_HIDDEN); 
        

        lv_obj_clear_flag(ui->screen_cont_price, LV_OBJ_FLAG_HIDDEN);

    }
}

void custom_events_init(lv_ui *ui)
{
    lv_obj_add_event_cb(ui->screen_cont_1, screen_switch_event_handler, LV_EVENT_CLICKED, ui);
    lv_obj_add_event_cb(ui->screen_cont_3, screen_switch_event_handler, LV_EVENT_CLICKED, ui);
    lv_obj_add_event_cb(ui->screen_cont_4, screen_switch_event_handler, LV_EVENT_CLICKED, ui);
    lv_obj_add_event_cb(ui->screen_cont_price, screen_switch_event_handler, LV_EVENT_CLICKED, ui);


}
