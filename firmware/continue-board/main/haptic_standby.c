/* Business firmware containment: no playback registers or drive amplitudes
 * are sent in response to keys, recording, or network events. */
#include "peripherals.h"
#include "freertos/task.h"

enum { ADDRESS=0x5a, STATUS=0, MODE=1, RTP=2, GO=0x0c, STANDBY=0x40 };
enum { UNPROBED, READY, UNAVAILABLE, FAULT };
static atomic_int state;
static atomic_bool sampling;

static bool read_reg(uint8_t reg,uint8_t *value){
    return cb_aux_read(ADDRESS,reg,value,1);
}
static bool write_reg(uint8_t reg,uint8_t value){
    return cb_aux_write(ADDRESS,reg,&value,1);
}
static bool standby_mode(uint8_t mode){return (mode&0xc7)==STANDBY;}

static bool verify_standby(void){
    uint8_t mode,go,rtp;
    if(!read_reg(MODE,&mode)||!standby_mode(mode)){
        /* Even after an ambiguous write, read the chip before touching RTP. */
        (void)write_reg(MODE,STANDBY);
        if(!read_reg(MODE,&mode)||!standby_mode(mode))return false;
    }
    if(!read_reg(GO,&go)||(go&1))(void)write_reg(GO,0);
    if(!read_reg(RTP,&rtp)||rtp)(void)write_reg(RTP,0);
    return read_reg(MODE,&mode)&&standby_mode(mode)&&read_reg(GO,&go)&&
           !(go&1)&&read_reg(RTP,&rtp)&&rtp==0;
}

bool cb_haptic_start(void){
    int result=UNAVAILABLE;
    for(unsigned attempt=0;attempt<3;attempt++){
        if(cb_aux_take()){
            uint8_t status;
            if(read_reg(STATUS,&status)&&((status>>5)&7)==7){
                result=verify_standby()?READY:FAULT;
            }
            cb_aux_give();
        }
        if(result==READY)break;
        if(attempt<2)vTaskDelay(pdMS_TO_TICKS(5));
    }
    state=result;
    if(result==FAULT)cb_error("Haptic standby unverified; turn off device if vibrating");
    return true; /* Recording remains available regardless of motor presence. */
}

/* Sampling is also the Always On microphone indicator, independent of motor output. */
bool cb_haptic_sampling(void){return sampling;}
void cb_haptic_recording(bool on){sampling=on;}
void cb_haptic_finished(bool fault){(void)fault;sampling=false;}
void cb_haptic_rejected(void){}
void cb_haptic_continuous(bool enabled){(void)enabled;}
void cb_review_haptic(void){}

void cb_haptic_status(cJSON *out){
    static const char *const names[]={"unprobed","ready","unavailable","fault"};
    int actual=state;
    cJSON_AddStringToObject(out,"hapticState",names[actual]);
    cJSON_AddBoolToObject(out,"hapticFeedbackEnabled",false);
    cJSON_AddBoolToObject(out,"hapticStopVerified",actual==READY);
    cJSON_AddNumberToObject(out,"hapticLastPulseMs",0);
    cJSON_AddNumberToObject(out,"hapticLastPulseAtMs",0);
    cJSON_AddNumberToObject(out,"hapticStopMs",0);
}
