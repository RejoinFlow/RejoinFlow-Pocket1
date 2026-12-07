#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

enum { CB_KNOCK_SAMPLE_GAP_MS=80, CB_KNOCK_QUIET_MS=400,
       CB_KNOCK_MIN_INTERVAL_MS=125, CB_KNOCK_MAX_INTERVAL_MS=350 };
typedef struct {
    double baseline[3];
    uint64_t sampled_at, quiet_since, last_tap;
    unsigned count;
    bool settled;
} cb_knock_t;

static inline void cb_knock_seed(cb_knock_t *gesture,const double a[3],uint64_t now){
    *gesture=(cb_knock_t){.baseline={a[0],a[1],a[2]},.sampled_at=now,.quiet_since=now};
}

/* Count distinct impulses normal to the enclosure, with quiet samples between
   them. Give a fourth impulse in the same cadence time to cancel the sequence. */
static inline bool cb_knock_sample(cb_knock_t *gesture,const double a[3],const double gyro[3],uint64_t now){
    for(unsigned i=0;i<3;i++)if(!isfinite(a[i])||!isfinite(gyro[i])){
        *gesture=(cb_knock_t){0};return false;
    }
    if(!gesture->sampled_at||now<=gesture->sampled_at||now-gesture->sampled_at>CB_KNOCK_SAMPLE_GAP_MS){
        cb_knock_seed(gesture,a,now);return false;
    }
    gesture->sampled_at=now;
    const double dx=a[0]-gesture->baseline[0],dy=a[1]-gesture->baseline[1];
    const double dz=fabs(a[2]-gesture->baseline[2]);
    const double lateral=dx*dx+dy*dy;
    const bool moving=lateral>.28*.28||fabs(gyro[0])>40||fabs(gyro[1])>40||fabs(gyro[2])>40;
    if(moving){cb_knock_seed(gesture,a,now);return false;}
    const uint64_t since_tap=now-gesture->last_tap;
    const bool quiet=dz<.16&&lateral<.13*.13;
    if(quiet){
        const double norm=a[0]*a[0]+a[1]*a[1]+a[2]*a[2];
        if(norm<.8*.8||norm>1.2*1.2){cb_knock_seed(gesture,a,now);return false;}
    }
    if(gesture->count&&since_tap>CB_KNOCK_MAX_INTERVAL_MS){
        const bool complete=gesture->count==3&&quiet;
        cb_knock_seed(gesture,a,now);return complete;
    }
    if(quiet){
        if(!gesture->settled&&since_tap>=CB_KNOCK_MIN_INTERVAL_MS/2)gesture->settled=true;
        if(!gesture->count)for(unsigned i=0;i<3;i++)gesture->baseline[i]+=(a[i]-gesture->baseline[i])*.1;
        return false;
    }
    if(dz>=.38&&gesture->settled){
        if((!gesture->count&&now-gesture->quiet_since<CB_KNOCK_QUIET_MS)||
           (gesture->count&&(since_tap<CB_KNOCK_MIN_INTERVAL_MS||gesture->count==3))){
            cb_knock_seed(gesture,a,now);return false;
        }
        gesture->count++;gesture->last_tap=now;gesture->settled=false;
    }else if(!gesture->count||since_tap>=CB_KNOCK_MIN_INTERVAL_MS){
        cb_knock_seed(gesture,a,now);
    }
    return false;
}
