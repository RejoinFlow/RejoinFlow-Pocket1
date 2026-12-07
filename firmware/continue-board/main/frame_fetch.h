#pragma once
#include "app.h"
#include "cloud_transport.h"
#include "frame_payload.h"
#include "live_pcm.h"
#include "power_control.h"
#include "freertos/task.h"
#include <stdio.h>

typedef cJSON *(*cb_frame_request_t)(esp_http_client_method_t,const char *,const cJSON *,size_t,int *);
/* Opportunistic admission can lose to a heartbeat between adjacent frames.
 * No HTTP was sent in that case. Yield without discarding a staged bundle;
 * capture and foreground work retain their existing cancellation priority. */
static inline bool cb_fetch_frame(cb_frame_request_t request,const char *hash,uint8_t *frame){
    if(!cb_hash_valid(hash)||cb_network_defer_background())return false;
    char path[100];snprintf(path,sizeof(path),"/v1/page-frames/%s",hash);
    unsigned failures=0;uint64_t busy_until=0;
    for(;;){
        if(cb_record_active||cb_rec_pressed||cb_reconfiguring||cb_power_shutting_down()||cb_live_busy()||cb_network_defer_background())return false;
        int status;cJSON *reply=request(HTTP_METHOD_GET,path,NULL,72000,&status);
        bool ok=status==200&&cb_frame_payload(reply,hash,frame);cJSON_Delete(reply);
        if(ok)return true;
        if(cb_record_active||cb_rec_pressed||cb_reconfiguring||cb_power_shutting_down()||cb_live_busy()||cb_network_defer_background())return false;
        if(status==CB_CLOUD_LANE_BUSY){
            if(!busy_until)busy_until=cb_now()+6000;
            if(cb_now()>=busy_until)return false;
        }else{
            if((status>=0&&status!=503)||++failures>=2)return false;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
