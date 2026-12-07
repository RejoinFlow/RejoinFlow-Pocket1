#include "uc8279_driver.h"
#include <string.h>
#include "uc8279_lut.inc"
static const uc8279_window_t full_window={0,791,0,527};

static bool valid(const uc8279_driver_t *d) {
    return d && d->baseline && d->io.write && d->io.reset && d->io.busy && d->io.now_ms && d->io.delay_ms;
}
void uc8279_construct(uc8279_driver_t *d, uc8279_io_t io, uint8_t *baseline) {
    if (!d) return;
    memset(d, 0, sizeof(*d)); d->io = io; d->baseline = baseline;
}
void uc8279_invalidate(uc8279_driver_t *d) {
    if (!d) return;
    d->initialized = false; d->baseline_valid = false; d->du_since_gc = 0; d->analog_on = false; d->retained_ink = false; d->retained_prepared = false; d->window_dirty=false;
}
uc8279_plan_t uc8279_plan(const uc8279_driver_t *d,const uint8_t *p,size_t n) {
    uc8279_plan_t plan={.mode=UC8279_FAILED,.changed_bytes=-1,.window={0,791,0,527}};
    if(!valid(d)||d->fault||!p||n!=UC8279_FRAME_BYTES)return plan;
    plan.needs_init=!d->initialized;
    unsigned changed_pixels=0;
    const bool cropped_window=d->partial_window_updates&&!d->full_window_du;
    /* An unactivated NEW write can still differ from the ink outside the
       next frame's changes. Include that window before a new activation. */
    uc8279_window_t dirty=d->window_dirty?d->pending_window:(uc8279_window_t){791,0,527,0};
    if(d->initialized&&d->baseline_valid){
        plan.changed_bytes=0;
        for(size_t i=0;i<n;i++)if(p[i]!=d->baseline[i]){
            plan.changed_bytes++;
            if(cropped_window){
                unsigned x=(791-i/UC8279_STRIDE)&~7u,y=(i%UC8279_STRIDE)*8;
                if(x<dirty.x0)dirty.x0=x;
                if(x+7>dirty.x1)dirty.x1=x+7;
                if(y<dirty.y0)dirty.y0=y;
                if(y+7>dirty.y1)dirty.y1=y+7;
            }
            unsigned diff=p[i]^d->baseline[i];while(diff){changed_pixels++;diff&=diff-1;}
        }
        /* A validated identical physical image needs neither activation nor
         * budget turnover, including after the last permitted activation. */
        if(!plan.changed_bytes&&!d->force_full){plan.mode=UC8279_UNCHANGED;return plan;}
    }
    if(d->force_full)plan.gc_reason=UC8279_GC_EXPLICIT;
    else if(plan.changed_bytes<0)plan.gc_reason=d->retained_ink||d->retained_prepared?UC8279_GC_RETAINED:UC8279_GC_COLD;
    else if(d->clean_transition)plan.gc_reason=UC8279_GC_TRANSITION;
    else if(d->pixel_change_threshold?changed_pixels>n*8/4:(size_t)plan.changed_bytes>n/4)
        plan.gc_reason=UC8279_GC_LARGE_CHANGE;
    else if(d->du_since_gc>=UC8279_MAX_DU)plan.gc_reason=UC8279_GC_PERIODIC;
    bool full=plan.gc_reason!=UC8279_GC_NONE;
    plan.mode=full?UC8279_FULL:UC8279_DU;
    if(!full&&cropped_window){
        /* Use distinct start and end source banks, including at panel edges. */
        if(dirty.x1-dirty.x0==7){
            if(dirty.x0)dirty.x0-=8;
            else dirty.x1+=8;
        }
        plan.window=dirty;
    }
    if(d->continuous_session)return plan;
    if(plan.needs_init){
        /* Preserve the supplier's two white GCs plus first content GC. */
        plan.turnover_required=d->activations>UC8279_MAX_ACTIVATIONS-3||
            d->full_activations>UC8279_MAX_FULL-3;
    }else{
        plan.turnover_required=d->activations>=UC8279_MAX_ACTIVATIONS||
            (full&&d->full_activations>=UC8279_MAX_FULL);
    }
    return plan;
}
static bool fail(uc8279_driver_t *d) {
    uc8279_invalidate(d); d->fault = true; return false;
}
static bool cmd(uc8279_driver_t *d, uint8_t c, const uint8_t *data, size_t n) {
    return d->io.write(d->io.context, false, &c, 1) &&
        (!n || d->io.write(d->io.context, true, data, n));
}
static bool one(uc8279_driver_t *d, uint8_t c, uint8_t data) { return cmd(d,c,&data,1); }
static bool wait_level(uc8279_driver_t *d, int level, unsigned timeout) {
    uint64_t start = d->io.now_ms(d->io.context);
    for (;;) {
        int current = d->io.busy(d->io.context);
        if (current < 0) return false;
        if (current == level) return true;
        if (d->io.now_ms(d->io.context) - start >= timeout) return false;
        d->io.delay_ms(d->io.context,1);
    }
}
static bool idle(uc8279_driver_t *d) { return wait_level(d,1,30000); }
/* POF differs from deep sleep: logic supply/reset/RAM remain intact. Business
 * firmware opts in; diagnostic sequences retain their previous command order.
 * No voltages, LUTs, initialization clears or refresh budgets change here. */
static bool analog_power(uc8279_driver_t *d, bool on) {
    if (d->analog_on == on) return true;
    uint64_t started=d->io.now_ms(d->io.context);
    bool ok=idle(d) && cmd(d,on?0x04:0x02,NULL,0);
    if(ok){d->io.delay_ms(d->io.context,5);ok=idle(d);}
    uint64_t elapsed=d->io.now_ms(d->io.context)-started;
    if(on)d->timings.power_on_ms+=elapsed;else d->timings.power_off_ms+=elapsed;
    if(ok)d->analog_on=on;
    return ok;
}
static bool waveform(uc8279_driver_t *d, bool full) {
    const uint8_t *lut = full ? lut_gc : lut_du;
    for (unsigned bank=0;bank<5;bank++) if (!cmd(d,(uint8_t)(0x20+bank),lut+bank*49,49)) return false;
    return true;
}
static bool refresh(uc8279_driver_t *d, bool full) {
    if (!d->continuous_session && (d->activations >= UC8279_MAX_ACTIVATIONS || (full && d->full_activations >= UC8279_MAX_FULL))) return false;
    /* Consume the budget before the byte is attempted: failed transport may still reach the IC. */
    if(d->activations<UINT32_MAX)d->activations++;
    if (full&&d->full_activations<UINT32_MAX) d->full_activations++;
    uint64_t started=d->io.now_ms(d->io.context);
    bool ok=cmd(d,0x12,NULL,0) && wait_level(d,0,1000) && wait_level(d,1,30000);
    d->timings.waveform_busy_ms+=d->io.now_ms(d->io.context)-started;
    if(!ok)return false;
    if (full) d->du_since_gc=0; else d->du_since_gc++;
    return true;
}
static bool white(uc8279_driver_t *d, uint8_t c) {
    uint8_t row[99]; memset(row,0xff,sizeof(row));
    if (!cmd(d,c,NULL,0)) return false;
    for (unsigned y=0;y<UC8279_RAM_HEIGHT;y++) if (!d->io.write(d->io.context,true,row,sizeof(row))) return false;
    return true;
}
bool uc8279_rotate_cw(const uint8_t *p,size_t n,uint8_t *ram,size_t cap) {
    if (!p || !ram || p==ram || n!=UC8279_FRAME_BYTES || cap<UC8279_FRAME_BYTES) return false;
    memset(ram,0xff,UC8279_FRAME_BYTES);
    for (unsigned y=0;y<UC8279_HEIGHT;y++) for(unsigned x=0;x<UC8279_WIDTH;x++) {
        if ((p[y*UC8279_STRIDE+x/8] & (0x80u>>(x%8)))==0) {
            unsigned rx=UC8279_RAM_WIDTH-1-y, ry=x;
            ram[ry*(UC8279_RAM_WIDTH/8)+rx/8] &= (uint8_t)~(0x80u>>(rx%8));
        }
    }
    return true;
}
static bool write_portrait_bank(uc8279_driver_t *, const uint8_t *, uint8_t);
static bool write_window(uc8279_driver_t *d,const uint8_t *p,uint8_t bank,uc8279_window_t w){
    uint8_t fallback[UC8279_RAM_WIDTH/8];unsigned bytes=(w.x1-w.x0+1)/8;
    bool buffered=d->row_buffer&&d->row_buffer_bytes>=bytes;
    uint8_t *buffer=buffered?d->row_buffer:fallback;
    size_t capacity=buffered?d->row_buffer_bytes:bytes,used=0;
    if(!cmd(d,bank,NULL,0))return false;
    for(unsigned ry=w.y0;ry<=w.y1;ry++){
        uint8_t *row=buffer+used;
        memset(row,0xff,bytes);
        for(unsigned rx=w.x0;rx<=w.x1;rx++){
            unsigned y=791-rx;
            if(!(p[y*UC8279_STRIDE+ry/8]&(0x80u>>(ry%8))))row[(rx-w.x0)/8]&=(uint8_t)~(0x80u>>(rx%8));
        }
        used+=bytes;
        if(ry==w.y1||capacity-used<bytes){
            if(!d->io.write(d->io.context,true,buffer,used))return false;
            used=0;
        }
    }
    return true;
}
bool uc8279_initialize(uc8279_driver_t *d) {
    if (!valid(d) || d->fault) return false;
    /* Reserve both white clears and the first content GC before disturbing retained ink. */
    if (!d->continuous_session && (d->full_activations > UC8279_MAX_FULL-3 || d->activations > UC8279_MAX_ACTIVATIONS-3)) return fail(d);
    bool restore = d->retained_ink;
    uc8279_invalidate(d);
    uint64_t registers_at=d->io.now_ms(d->io.context);
    bool reset_ok=d->io.reset(d->io.context,false);
    if(reset_ok){d->io.delay_ms(d->io.context,10);reset_ok=d->io.reset(d->io.context,true);}
    if(reset_ok)d->io.delay_ms(d->io.context,100);
    if(!reset_ok){d->timings.reset_registers_ms+=d->io.now_ms(d->io.context)-registers_at;return fail(d);}
    const uint8_t panel[]={0x3f,0x4a}, range[]={0,0,3,0x17,0,0,2,0x0f,1};
    const uint8_t power[]={0x43,0,0x78,0x78,0x17}, boost[]={0x25,0x25,0x3c};
    bool registers_ok=idle(d) && cmd(d,0x00,panel,sizeof(panel)) && cmd(d,0x91,NULL,0) &&
        cmd(d,0x90,range,sizeof(range)) && one(d,0x03,0x10) &&
        cmd(d,0x01,power,sizeof(power)) && cmd(d,0x06,boost,sizeof(boost)) &&
        one(d,0x82,0x24) && one(d,0x30,0x0f) && one(d,0xe1,0x02);
    d->timings.reset_registers_ms+=d->io.now_ms(d->io.context)-registers_at;
    if(!registers_ok || !analog_power(d,true))return fail(d);
    uint64_t banks_at=d->io.now_ms(d->io.context);
    if (restore) {
        /* Restore known ink to BOTH RAM banks, never assume deep-sleep RAM survived.
         * The next display executes a full existing GC; no white activation here. */
        bool banks_ok=write_portrait_bank(d,d->baseline,0x10) && write_portrait_bank(d,d->baseline,0x13);
        d->timings.baseline_write_ms+=d->io.now_ms(d->io.context)-banks_at;
        if(!banks_ok)return fail(d);
        d->initialized=true; d->retained_prepared=true; return true;
    }
    bool banks_ok=white(d,0x10) && white(d,0x13);
    d->timings.baseline_write_ms+=d->io.now_ms(d->io.context)-banks_at;
    if (!banks_ok || !waveform(d,true) ||
        !one(d,0x50,0x97) || !refresh(d,true) || !waveform(d,true) ||
        !one(d,0x50,0xd7) || !refresh(d,true)) return fail(d);
    d->initialized=true; return true;
}
bool uc8279_prepare_retained(uc8279_driver_t *d) {
    /* This path cannot clear unknown ink or manufacture a valid DU baseline.
     * A prepared controller may be queried again without any additional I/O. */
    if (!valid(d) || d->fault) return false;
    if (d->initialized) return d->retained_prepared && !d->analog_on;
    if (!d->retained_ink) return false;
    memset(&d->timings,0,sizeof(d->timings));
    if (!uc8279_initialize(d)) return false;
    if (!analog_power(d,false)) return fail(d);
    return true;
}
static bool write_portrait_bank(uc8279_driver_t *d, const uint8_t *p, uint8_t bank) {
    return write_window(d,p,bank,full_window);
}
uc8279_result_t uc8279_display(uc8279_driver_t *d,const uint8_t *p,size_t n) {
    uc8279_plan_t plan=uc8279_plan(d,p,n);
    if(d)memset(&d->timings,0,sizeof(d->timings));
    if(plan.mode==UC8279_FAILED)return UC8279_FAILED;
    if(plan.mode==UC8279_UNCHANGED)return UC8279_UNCHANGED;
    if(!plan.needs_init&&d->partial_window_updates&&d->refresh_current&&!d->refresh_current(d->refresh_context))
        return UC8279_SUPERSEDED;
    /* This portable driver never resets live counters to make room. The board
     * adapter may perform a verified rail-off and construct a fresh session. */
    if(plan.turnover_required){fail(d);return UC8279_FAILED;}
    if(plan.needs_init&&!uc8279_initialize(d))return UC8279_FAILED;
    bool full=plan.mode==UC8279_FULL;
    if(d->partial_window_updates){
        uc8279_window_t w=plan.window;
        const uint8_t range[]={w.x0>>8,w.x0,w.x1>>8,w.x1,w.y0>>8,w.y0,w.y1>>8,w.y1,1};
        if(!cmd(d,0x90,range,sizeof(range))){fail(d);return UC8279_FAILED;}
        d->pending_window=w;
        d->window_dirty=true;
    }
    if (!idle(d) || !one(d,0x50,0xd7) || !waveform(d,full)) { fail(d); return UC8279_FAILED; }
    uint64_t frame_at=d->io.now_ms(d->io.context);
    bool written=write_window(d,p,0x13,plan.window);
    if(written)d->timings.frame_write_bytes=(plan.window.x1-plan.window.x0+1)/8*(plan.window.y1-plan.window.y0+1);
    d->timings.frame_write_ms+=d->io.now_ms(d->io.context)-frame_at;
    if (!written || !analog_power(d,true)) { fail(d); return UC8279_FAILED; }
    if(d->refresh_current&&!d->refresh_current(d->refresh_context)){
        if(!analog_power(d,false)){fail(d);return UC8279_FAILED;}
        return UC8279_SUPERSEDED;
    }
    if (!refresh(d,full)) {fail(d);return UC8279_FAILED;}
    if(d->partial_window_updates){
        frame_at=d->io.now_ms(d->io.context);
        if(!write_window(d,p,0x10,plan.window)){fail(d);return UC8279_FAILED;}
        d->timings.frame_write_ms+=d->io.now_ms(d->io.context)-frame_at;
        d->timings.frame_write_bytes*=2;d->window_dirty=false;
    }
    if(d->power_off_after_update && !analog_power(d,false)){fail(d);return UC8279_FAILED;}
    memcpy(d->baseline,p,n); d->baseline_valid=true; d->retained_prepared=false;
    d->timings.gc_reason=plan.gc_reason;
    return plan.mode;
}
bool uc8279_sleep(uc8279_driver_t *d) {
    if (!valid(d) || !d->initialized || d->fault) return false;
    bool okay=analog_power(d,false) && idle(d) && one(d,0x07,0xa5);
    uc8279_invalidate(d);
    if(!okay) d->fault=true;
    return okay;
}
