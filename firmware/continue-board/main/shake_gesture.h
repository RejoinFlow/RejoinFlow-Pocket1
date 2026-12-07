#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <math.h>
enum { CB_SHAKE_SAMPLE_GAP_MS=80, CB_SHAKE_ARM_MS=100,
       CB_SHAKE_SETTLE_MS=35, CB_SHAKE_WINDOW_MS=700, CB_SHAKE_COOLDOWN_MS=1200 };
typedef struct {
    double baseline[3];
    uint64_t sampled_at, quiet_since, started_at, cooldown;
    int direction;
    bool recoiled;
} cb_shake_t;

static inline void cb_shake_reset(cb_shake_t *s){
    *s=(cb_shake_t){.cooldown=s->cooldown};
}

/* Look for a lateral excursion and recoil from a settled baseline. The
 * orthogonal axes and gyro reject impacts, lifts and changes in orientation. */
static inline int cb_shake_sample(cb_shake_t *s,const double a[3],const double g[3],uint64_t now){
    for(unsigned i=0;i<3;i++)if(!isfinite(a[i])||!isfinite(g[i])||fabs(g[i])>120){
        cb_shake_reset(s);
        return 0;
    }
    if(!s->sampled_at||now<=s->sampled_at||now-s->sampled_at>CB_SHAKE_SAMPLE_GAP_MS||
       (s->direction&&now-s->started_at>CB_SHAKE_WINDOW_MS)){
        cb_shake_reset(s);
        for(unsigned i=0;i<3;i++)s->baseline[i]=a[i];
    }
    s->sampled_at=now;
    if(now<s->cooldown)return 0;

    const double x=a[0]-s->baseline[0],y=a[1]-s->baseline[1],z=a[2]-s->baseline[2];
    if(y*y+z*z>.32*.32){cb_shake_reset(s);return 0;}
    const bool quiet=fabs(x)<.18&&y*y+z*z<.16*.16;
    if(!s->direction){
        if(quiet){
            if(!s->quiet_since)s->quiet_since=now;
            for(unsigned i=0;i<3;i++)s->baseline[i]+=(a[i]-s->baseline[i])*.1;
        }else if(s->quiet_since&&now-s->quiet_since>=CB_SHAKE_ARM_MS&&fabs(x)>.55){
            s->direction=x>0?1:-1;
            s->started_at=now;
        }else cb_shake_reset(s);
        if(!quiet)s->quiet_since=0;
        return 0;
    }
    if(x*s->direction<-.4)s->recoiled=true;
    if(!s->recoiled||!quiet){s->quiet_since=0;return 0;}
    if(!s->quiet_since)s->quiet_since=now;
    if(now-s->quiet_since<CB_SHAKE_SETTLE_MS)return 0;
    const int direction=s->direction;
    s->cooldown=now+CB_SHAKE_COOLDOWN_MS;
    cb_shake_reset(s);
    return direction;
}
