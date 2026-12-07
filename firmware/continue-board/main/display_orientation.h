#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CB_ORIENTATION_PORTRAIT, CB_ORIENTATION_LEFT, CB_ORIENTATION_RIGHT
} cb_orientation_t;

/* The V3 QMI8658A is mounted sideways. Convert chip vectors to the
 * portrait panel frame (right, down, inward) before interpreting gestures. */
static inline void cb_orientation_case_vector(const double chip[3],double panel[3]){
    panel[0]=-chip[1];
    panel[1]=chip[0];
    panel[2]=chip[2];
}

/* Convert portrait-panel vectors to the axes of the frame on the glass. */
static inline void cb_orientation_motion_vector(cb_orientation_t orientation,
                     const double input[3],double out[3]){
    if(orientation==CB_ORIENTATION_PORTRAIT){out[0]=input[0];out[1]=input[1];}
    else if(orientation==CB_ORIENTATION_LEFT){out[0]=input[1];out[1]=-input[0];}
    else{out[0]=-input[1];out[1]=input[0];}
    out[2]=input[2];
}

/* The caller owns cb_lock. The frame has completed its physical refresh. */
cb_orientation_t cb_display_motion_orientation_locked(void);

typedef struct {
    cb_orientation_t stable, candidate;
    uint32_t since, sampled_at;
    bool tracking;
} cb_orientation_pose_t;

static inline double cb_orientation_abs(double value){
    return value<0?-value:value;
}

static inline void cb_orientation_pose_interrupt(cb_orientation_pose_t *pose){
    pose->tracking=false;
}

/* Compare the two screen-plane components after rejecting near-flat holds.
 * A tilted device can still have an unambiguous sideways axis even when the
 * normal component is larger than both screen-plane components. */
static inline bool cb_orientation_pose_step(cb_orientation_pose_t *pose,const double a[3],
                                           const double g[3],uint32_t now){
    const double x=cb_orientation_abs(a[0]),y=cb_orientation_abs(a[1]);
    const double plane2=x*x+y*y,length2=plane2+a[2]*a[2];
    if(length2<0.66||length2>1.38||plane2<length2*.17||
       cb_orientation_abs(g[0])>28||cb_orientation_abs(g[1])>28||cb_orientation_abs(g[2])>28){
        cb_orientation_pose_interrupt(pose);
        return false;
    }
    cb_orientation_t wanted=pose->stable;
    if(x>y*1.35+.07)
        wanted=a[0]>0?CB_ORIENTATION_LEFT:CB_ORIENTATION_RIGHT;
    else if(y>x*1.30+.06)
        /* Both vertical holds use the native portrait frame. */
        wanted=CB_ORIENTATION_PORTRAIT;
    if(wanted==pose->stable){
        cb_orientation_pose_interrupt(pose);
        return false;
    }
    const bool fresh=pose->tracking&&now-pose->sampled_at<=390;
    pose->sampled_at=now;
    if(!fresh||pose->candidate!=wanted){
        pose->tracking=true;
        pose->candidate=wanted;
        pose->since=now;
        return false;
    }
    if(now-pose->since<460)return false;
    pose->stable=wanted;
    cb_orientation_pose_interrupt(pose);
    return true;
}
