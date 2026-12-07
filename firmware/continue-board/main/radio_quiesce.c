#include "radio_quiesce.h"
#include "app.h"
#include "live_pcm.h"
#include "cloud_transport.h"
#include "power_control.h"
#include "freertos/task.h"
static bool cancelled(void){return cb_record_active||cb_reconfiguring||cb_power_shutting_down();}
bool cb_radio_quiesce(atomic_uint *requests,uint64_t deadline){
 while(atomic_load(requests)&&cb_now()<deadline&&!cancelled())vTaskDelay(pdMS_TO_TICKS(10));
 if(atomic_load(requests)||cancelled())return false;
 unsigned remaining=cb_now()<deadline?(unsigned)(deadline-cb_now()):0;
 if(!cb_cloud_transport_quiesce(remaining))return false;
 while(cb_live_busy()&&cb_now()<deadline&&!cancelled())vTaskDelay(pdMS_TO_TICKS(10));
 return !cb_live_busy()&&!cancelled();
}
