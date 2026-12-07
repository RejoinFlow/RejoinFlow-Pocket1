#include "uc8279_driver.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>

typedef struct { uint64_t ms,busy_until; bool stuck_high,stuck_low,write_fail; uint8_t fail_command,busy_command; unsigned writes,resets,refreshes,write_ms; uint8_t command,commands[16384],ram[UC8279_FRAME_BYTES],old_ram[UC8279_FRAME_BYTES]; size_t old_used, command_count,ram_used,lut_bytes; uc8279_window_t window; } mock_t;
static mock_t m;
static unsigned bank_writes;
static uint8_t baseline[UC8279_FRAME_BYTES], frame[UC8279_FRAME_BYTES], rotated[UC8279_FRAME_BYTES];
static bool write_io(void *ctx,bool data,const uint8_t *b,size_t n) {
    mock_t *x=ctx; x->writes++; x->ms+=x->write_ms; if(x->write_fail) return false;
    if(!data) {
        assert(n==1); x->command=*b; assert(x->command_count<sizeof(x->commands)); x->commands[x->command_count++]=*b;
        if(x->fail_command&&*b==x->fail_command)return false;
        if(x->busy_command&&*b==x->busy_command)x->stuck_low=true;
        if(*b==0x13) x->ram_used=0;
        if(*b==0x10) x->old_used=0;
        if(*b==0x12) { x->refreshes++; x->busy_until=x->ms+3; }
    } else if(x->command==0x90){
        assert(n==9);x->window=(uc8279_window_t){b[0]*256+b[1],b[2]*256+b[3],b[4]*256+b[5],b[6]*256+b[7]};
        assert(!(x->window.x0%8)&&x->window.x1%8==7&&x->window.x1>=x->window.x0+15&&x->window.x1<792&&x->window.y1<528);
    }else if(x->command==0x13||x->command==0x10){
        bank_writes++;
        size_t *used=x->command==0x13?&x->ram_used:&x->old_used;uint8_t *ram=x->command==0x13?x->ram:x->old_ram;
        unsigned width=(x->window.x1-x->window.x0+1)/8;
        assert(*used+n<=width*(x->window.y1-x->window.y0+1));
        for(size_t i=0;i<n;i++){size_t at=(*used+i);ram[(x->window.y0+at/width)*99+x->window.x0/8+at%width]=b[i];}*used+=n;
    }
    else if(x->command>=0x20&&x->command<=0x24) { assert(n==49); x->lut_bytes+=n; }
    return true;
}
static bool reset_io(void *ctx,bool high) { (void)high; ((mock_t *)ctx)->resets++; return true; }
static int busy_io(void *ctx) { mock_t *x=ctx; return x->stuck_low?0:x->stuck_high?1:x->ms<x->busy_until?0:1; }
static uint64_t now_io(void *ctx) { return ((mock_t *)ctx)->ms; }
static void delay_io(void *ctx,unsigned ms) { ((mock_t *)ctx)->ms+=ms; }
static uc8279_driver_t fresh(void) { memset(&m,0,sizeof(m)); memset(frame,0xff,sizeof(frame)); uc8279_driver_t d; uc8279_io_t io={&m,write_io,reset_io,busy_io,now_io,delay_io}; uc8279_construct(&d,io,baseline); return d; }
static void black(unsigned x,unsigned y) { frame[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8)); }
static bool is_black(unsigned x,unsigned y) { return !(rotated[y*99+x/8]&(0x80u>>(x%8))); }
static void rotation(void) {
    memset(frame,0xff,sizeof(frame)); black(0,0); black(527,0); black(0,791); black(527,791); black(123,456);
    assert(uc8279_rotate_cw(frame,sizeof(frame),rotated,sizeof(rotated)));
    assert(is_black(791,0)&&is_black(791,527)&&is_black(0,0)&&is_black(0,527)&&is_black(335,123));
    size_t black_count=0; for(size_t i=0;i<sizeof(rotated);i++) for(unsigned b=0;b<8;b++) if(!(rotated[i]&(1u<<b))) black_count++;
    assert(black_count==5);
    assert(!uc8279_rotate_cw(frame,sizeof(frame)-1,rotated,sizeof(rotated)));
    assert(!uc8279_rotate_cw(frame,sizeof(frame),frame,sizeof(frame)));
}
static void init_and_stream(void) {
    uc8279_driver_t d=fresh(); black(0,0); black(250,601);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    const uint8_t prefix[]={0x00,0x91,0x90,0x03,0x01,0x06,0x82,0x30,0xe1,0x04,0x10,0x13};
    assert(!memcmp(m.commands,prefix,sizeof(prefix))&&m.resets==2&&m.refreshes==3&&m.lut_bytes==735);
    assert(d.full_activations==3&&d.activations==3&&d.baseline_valid);
    assert(uc8279_rotate_cw(frame,sizeof(frame),rotated,sizeof(rotated)));
    assert(m.ram_used==sizeof(frame)&&!memcmp(rotated,m.ram,sizeof(rotated)));
    unsigned writes=m.writes; assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_UNCHANGED&&m.writes==writes);
    for(unsigned i=0;i<10;i++) { frame[i]^=1; assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU); }
    frame[20]^=1; assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL&&d.du_since_gc==0);
    assert(uc8279_sleep(&d)&&!d.initialized&&!d.baseline_valid);
    assert(m.commands[m.command_count-2]==0x02&&m.commands[m.command_count-1]==0x07);
    unsigned before=m.writes;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED); /* reserve white clears + content before disturbing retained ink */
    assert(d.full_activations==4&&d.activations==14&&m.writes==before);
}
static void fail_closed(void) {
    uc8279_driver_t d=fresh(); m.stuck_high=true;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&d.fault&&!d.baseline_valid&&m.ms>=1115&&d.activations==1);
    unsigned writes=m.writes; assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&writes==m.writes);
    d=fresh(); m.stuck_low=true; assert(!uc8279_initialize(&d)&&d.fault&&m.ms>=30110&&m.command_count==0);
    d=fresh(); m.write_fail=true; assert(!uc8279_initialize(&d)&&d.fault&&d.activations==0);
    d=fresh(); assert(uc8279_display(&d,frame,5808)==UC8279_FAILED&&m.writes==0);
    d=fresh(); assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    frame[1]^=1; m.stuck_low=true; assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&!d.baseline_valid);
}
static void refresh_plan(void) {
    uc8279_driver_t d=fresh();
    uc8279_plan_t p=uc8279_plan(&d,frame,sizeof(frame));
    assert(p.mode==UC8279_FULL&&p.gc_reason==UC8279_GC_COLD&&p.needs_init&&!p.turnover_required&&p.changed_bytes==-1);
    assert(m.writes==0&&m.resets==0&&d.activations==0&&d.full_activations==0);
    assert(uc8279_plan(NULL,frame,sizeof(frame)).mode==UC8279_FAILED);
    assert(uc8279_plan(&d,NULL,sizeof(frame)).mode==UC8279_FAILED);
    assert(uc8279_plan(&d,frame,5808).mode==UC8279_FAILED);
    d.fault=true;assert(uc8279_plan(&d,frame,sizeof(frame)).mode==UC8279_FAILED);d.fault=false;
    d.baseline=NULL;assert(uc8279_plan(&d,frame,sizeof(frame)).mode==UC8279_FAILED);
    puts("PASS UC8279 plan: invalid input never reports success; cold plan has no diff or I/O");

    d=fresh();assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    d.full_activations=6;unsigned before=m.writes;
    p=uc8279_plan(&d,frame,sizeof(frame));
    assert(p.mode==UC8279_UNCHANGED&&!p.turnover_required&&!p.needs_init&&p.changed_bytes==0);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_UNCHANGED&&m.writes==before);
    frame[0]^=1;p=uc8279_plan(&d,frame,sizeof(frame));
    assert(p.mode==UC8279_DU&&!p.turnover_required&&!p.needs_init&&p.changed_bytes==1);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU&&d.full_activations==6&&d.activations==4);
    assert(m.refreshes==4&&m.resets==2);
    d.du_since_gc=10;frame[1]^=1;p=uc8279_plan(&d,frame,sizeof(frame));
    assert(p.mode==UC8279_FULL&&p.gc_reason==UC8279_GC_PERIODIC&&p.turnover_required&&p.changed_bytes==1);
    before=m.writes;assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED);
    assert(m.writes==before&&d.activations==4&&d.full_activations==6&&d.fault);
    puts("PASS UC8279 plan: six GCs still permit unchanged/DU; actual next GC requires safe turnover");

    d=fresh();assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    d.activations=24;before=m.writes;p=uc8279_plan(&d,frame,sizeof(frame));
    assert(p.mode==UC8279_UNCHANGED&&!p.turnover_required);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_UNCHANGED&&m.writes==before);
    frame[0]^=1;p=uc8279_plan(&d,frame,sizeof(frame));assert(p.mode==UC8279_DU&&p.turnover_required);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&m.writes==before&&d.activations==24);
    puts("PASS UC8279 plan: total limit permits skip but blocks another DU without live counter reset");

    d=fresh();assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    memset(frame,0,UC8279_FRAME_BYTES/4);p=uc8279_plan(&d,frame,sizeof(frame));
    assert(p.mode==UC8279_DU&&p.changed_bytes==UC8279_FRAME_BYTES/4);
    frame[UC8279_FRAME_BYTES/4]=0;p=uc8279_plan(&d,frame,sizeof(frame));
    assert(p.mode==UC8279_FULL&&p.gc_reason==UC8279_GC_LARGE_CHANGE&&p.changed_bytes==UC8279_FRAME_BYTES/4+1);
    d.clean_transition=true;assert(uc8279_plan(&d,frame,sizeof(frame)).gc_reason==UC8279_GC_TRANSITION);
    d.force_full=true;assert(uc8279_plan(&d,frame,sizeof(frame)).gc_reason==UC8279_GC_EXPLICIT);
    d.clean_transition=d.force_full=false;
    d.full_activations=6;p=uc8279_plan(&d,frame,sizeof(frame));assert(p.turnover_required);
    d=fresh();d.activations=21;d.full_activations=3;p=uc8279_plan(&d,frame,sizeof(frame));assert(!p.turnover_required);
    d.activations=22;assert(uc8279_plan(&d,frame,sizeof(frame)).turnover_required);
    d.activations=21;d.full_activations=4;assert(uc8279_plan(&d,frame,sizeof(frame)).turnover_required);
    d.activations=d.full_activations=UINT_MAX;assert(uc8279_plan(&d,frame,sizeof(frame)).turnover_required);
    assert(!uc8279_initialize(&d)&&m.writes==0&&m.resets==0);
    puts("PASS UC8279 plan: exact 25 percent byte threshold and cold three-activation reserve preserved");
}
static void pixel_threshold(void){
 uc8279_driver_t d=fresh();assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
 for(unsigned i=0;i<sizeof(frame)/4+1;i++)frame[i]^=1;
 assert(uc8279_plan(&d,frame,sizeof(frame)).mode==UC8279_FULL);
 d.pixel_change_threshold=true;assert(uc8279_plan(&d,frame,sizeof(frame)).mode==UC8279_DU);
 memset(frame,0,sizeof(frame)/4);frame[sizeof(frame)/4]=0xff;
 assert(uc8279_plan(&d,frame,sizeof(frame)).mode==UC8279_DU);
 frame[sizeof(frame)/4]^=1;assert(uc8279_plan(&d,frame,sizeof(frame)).mode==UC8279_FULL);
 puts("PASS UC8279: business pixel threshold permits sparse text changes; diagnostic byte threshold and exact 25 percent boundary preserved");
}
static unsigned commands(uint8_t command){
    unsigned count=0;for(size_t i=0;i<m.command_count;i++)if(m.commands[i]==command)count++;return count;
}
static void analog_parking(void){
    uc8279_driver_t d=fresh();d.power_off_after_update=true;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    assert(d.initialized&&d.baseline_valid&&!d.analog_on&&commands(0x02)==1&&commands(0x04)==1&&m.refreshes==3);
    unsigned writes=m.writes;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_UNCHANGED&&m.writes==writes);
    frame[10000]^=1;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU);
    assert(d.initialized&&d.baseline_valid&&!d.analog_on&&commands(0x02)==2&&commands(0x04)==2&&m.refreshes==4&&m.resets==2);
    assert(!memcmp(frame,d.baseline,sizeof(frame))&&d.du_since_gc==1);
    assert(uc8279_sleep(&d)&&commands(0x02)==2&&commands(0x07)==1&&!d.initialized&&!d.baseline_valid);
    puts("PASS UC8279 parking: POF after each completed update; unchanged no I/O; warm DU uses PON without reset or extra activation; deep sleep invalidates");

    d=fresh();d.power_off_after_update=true;m.fail_command=0x02;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&d.fault&&!d.baseline_valid&&m.refreshes==3);
    writes=m.writes;assert(!uc8279_sleep(&d)&&m.writes==writes);
    puts("PASS UC8279 parking: failed POF never commits baseline and never sends later sleep");

    d=fresh();d.power_off_after_update=true;m.busy_command=0x02;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&d.fault&&!d.baseline_valid&&m.ms>=30000);
    puts("PASS UC8279 parking: stuck BUSY after POF fails closed");

    d=fresh();d.power_off_after_update=true;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    frame[10000]^=1;m.fail_command=0x04;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&d.fault&&!d.baseline_valid&&m.refreshes==3);
    puts("PASS UC8279 parking: failed warm PON prevents activation and invalidates baseline");

    d=fresh();d.power_off_after_update=true;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    frame[10000]^=1;m.busy_command=0x04;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&d.fault&&!d.baseline_valid&&m.refreshes==3);
    puts("PASS UC8279 parking: stuck BUSY after warm PON prevents activation");
}
static void continuous_reading(void){
 uc8279_driver_t d=fresh();d.continuous_session=true;d.power_off_after_update=true;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
 unsigned cleaned=0;
 for(unsigned i=0;i<120;i++){
  frame[10000+i]^=1;
  uc8279_result_t result=uc8279_display(&d,frame,sizeof(frame));
  if((i+1)%11==0){assert(result==UC8279_FULL);cleaned++;}else assert(result==UC8279_DU);
  assert(d.initialized&&d.baseline_valid&&!d.fault&&!d.analog_on&&!uc8279_plan(&d,frame,sizeof(frame)).turnover_required);
 }
 assert(cleaned==10&&m.refreshes==123&&d.full_activations==13);
 puts("PASS business reading: 120 page updates keep one cold init, clean after ten DU, one activation per warm page, analog power parked");
}
static void retained_resume(void) {
    uc8279_driver_t d=fresh();d.continuous_session=true;d.power_off_after_update=true;black(41,73);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    assert(uc8279_rotate_cw(frame,sizeof(frame),rotated,sizeof(rotated)));
    assert(uc8279_sleep(&d));unsigned before=m.refreshes;
    d.retained_ink=true;black(122,244);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    assert(m.refreshes==before+1&&d.timings.gc_reason==UC8279_GC_RETAINED&&d.baseline_valid&&!d.retained_ink&&!d.analog_on);
    assert(m.old_used==sizeof(rotated)&&!memcmp(m.old_ram,rotated,sizeof(rotated)));
    assert(uc8279_sleep(&d));before=m.refreshes;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL&&m.refreshes==before+3);
    assert(uc8279_sleep(&d));d.retained_ink=true;m.fail_command=0x10;before=m.refreshes;
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&d.fault&&!d.retained_ink&&m.refreshes==before);
    puts("PASS verified standby resume: reload old ink, one GC, no white activations; cold/invalid still three; failed RAM load stops before activation");
}
static void retained_prepare(void) {
    uc8279_driver_t d=fresh();d.continuous_session=true;d.power_off_after_update=true;
    assert(!uc8279_prepare_retained(&d)&&!d.fault&&!m.writes&&!m.resets);
    black(20,40);assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
    unsigned writes=m.writes;
    assert(!uc8279_prepare_retained(&d)&&m.writes==writes&&d.baseline_valid);
    assert(uc8279_rotate_cw(frame,sizeof(frame),rotated,sizeof(rotated)));
    assert(uc8279_sleep(&d));d.retained_ink=true;
    unsigned activations=d.activations,before=m.refreshes;m.write_ms=1;
    assert(uc8279_prepare_retained(&d));
    assert(d.initialized&&d.retained_prepared&&!d.baseline_valid&&!d.analog_on&&!d.retained_ink);
    assert(d.activations==activations&&m.refreshes==before);
    assert(d.timings.reset_registers_ms>=110&&d.timings.baseline_write_ms>1000&&d.timings.frame_write_ms==0);
    assert(d.timings.power_on_ms>=5&&d.timings.power_off_ms>=5&&d.timings.waveform_busy_ms==0);
    assert(m.old_used==sizeof(rotated)&&m.ram_used==sizeof(rotated));
    assert(!memcmp(m.old_ram,rotated,sizeof(rotated))&&!memcmp(m.ram,rotated,sizeof(rotated)));
    writes=m.writes;assert(uc8279_prepare_retained(&d)&&writes==m.writes);
    /* Even identical first content requires GC: loading RAM is not display confirmation. */
    uc8279_plan_t plan=uc8279_plan(&d,frame,sizeof(frame));
    assert(plan.mode==UC8279_FULL&&!plan.needs_init&&plan.changed_bytes==-1);
    assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL&&m.refreshes==before+1);
    assert(d.baseline_valid&&!d.retained_prepared&&!d.analog_on);
    assert(d.timings.reset_registers_ms==0&&d.timings.baseline_write_ms==0&&d.timings.frame_write_ms>500);
    assert(d.timings.power_on_ms>=5&&d.timings.power_off_ms>=5&&d.timings.waveform_busy_ms>=3);
    assert(uc8279_sleep(&d));d.retained_ink=true;assert(uc8279_prepare_retained(&d));
    before=m.refreshes;assert(uc8279_sleep(&d));
    assert(m.refreshes==before&&!d.initialized&&!d.retained_prepared&&!d.baseline_valid);
    puts("PASS REC prepare: unknown/warm refused without I/O, retained banks restored with zero activation, analog parked, first content GC, cancel sleep has no refresh");
    const uint8_t failed_commands[]={0x04,0x10,0x13,0x02};
    for(unsigned i=0;i<sizeof(failed_commands);i++){
        d=fresh();d.continuous_session=true;d.retained_ink=true;m.fail_command=failed_commands[i];
        assert(!uc8279_prepare_retained(&d)&&d.fault&&!d.initialized&&!d.baseline_valid&&!d.retained_prepared&&!m.refreshes);
        writes=m.writes;assert(!uc8279_prepare_retained(&d)&&!uc8279_sleep(&d)&&writes==m.writes);
    }
    d=fresh();d.continuous_session=true;d.retained_ink=true;m.busy_command=0x02;
    assert(!uc8279_prepare_retained(&d)&&d.fault&&!d.baseline_valid&&!m.refreshes&&m.ms>=30000);
    puts("PASS REC prepare failures: PON/bank/POF transport and POF BUSY fail closed, zero activation or late commands");
}
static bool deny_refresh(void *ctx){assert(ctx==&m);return false;}
static unsigned refresh_checks;
static bool deny_before_activation(void *ctx){assert(ctx==&m);return ++refresh_checks==1;}
static void superseded_frame(void){
 uc8279_driver_t d=fresh();d.power_off_after_update=true;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
 uint8_t previous[UC8279_FRAME_BYTES];memcpy(previous,baseline,sizeof(previous));
 unsigned count=m.refreshes,activations=d.activations;frame[10]^=1;
 d.refresh_current=deny_refresh;d.refresh_context=&m;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_SUPERSEDED);
 assert(m.refreshes==count&&d.activations==activations&&!d.fault&&!d.analog_on&&d.baseline_valid);
 assert(!memcmp(previous,baseline,sizeof(previous)));
 d.refresh_current=NULL;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU&&m.refreshes==count+1);
 assert(!memcmp(frame,baseline,sizeof(frame)));
 puts("PASS superseded RAM write never activates or confirms ink, next frame succeeds");
}
static void dirty_windows(void){
 uc8279_driver_t d=fresh();d.partial_window_updates=true;d.power_off_after_update=true;
 uint8_t scratch[1024];d.row_buffer=scratch;d.row_buffer_bytes=sizeof(scratch);
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL&&d.timings.frame_write_bytes==104544);
 const unsigned points[][2]={{123,456},{527,791},{0,0},{527,0},{0,791}};
 for(unsigned i=0;i<5;i++){
  black(points[i][0],points[i][1]);uc8279_plan_t p=uc8279_plan(&d,frame,sizeof(frame));
  assert(p.mode==UC8279_DU&&p.window.x1-p.window.x0==15&&p.window.y1-p.window.y0==7);
  unsigned writes_before=bank_writes;
  assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU&&d.timings.frame_write_bytes==32);
  assert(bank_writes-writes_before==2);
  assert(uc8279_rotate_cw(frame,sizeof(frame),rotated,sizeof(rotated)));
  assert(!memcmp(m.ram,rotated,sizeof(rotated))&&!memcmp(m.old_ram,rotated,sizeof(rotated)));
 }
 d.refresh_current=deny_before_activation;d.refresh_context=&m;refresh_checks=0;black(40,400);
 unsigned activations=d.activations;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_SUPERSEDED&&d.window_dirty&&d.activations==activations&&refresh_checks==2);
 assert(memcmp(m.ram,m.old_ram,sizeof(m.ram))); /* Only NEW lost the baseline. */
 unsigned writes=m.writes;
 memcpy(frame,baseline,sizeof(frame));d.refresh_current=deny_refresh;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_UNCHANGED&&d.window_dirty&&m.writes==writes);
 black(56,417);
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_SUPERSEDED&&d.window_dirty&&m.writes==writes);
 d.refresh_current=NULL;
 uc8279_plan_t p=uc8279_plan(&d,frame,sizeof(frame));
 assert(p.mode==UC8279_DU&&p.window.x0==368&&p.window.x1==391&&p.window.y0==40&&p.window.y1==63);
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU&&!d.window_dirty&&d.timings.frame_write_bytes==144&&d.activations==activations+1);
 assert(uc8279_rotate_cw(frame,sizeof(frame),rotated,sizeof(rotated))&&!memcmp(m.ram,rotated,sizeof(rotated))&&!memcmp(m.old_ram,rotated,sizeof(rotated)));
 d.du_since_gc=10;black(70,80);assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL&&d.timings.frame_write_bytes==104544);
 black(80,90);m.fail_command=0x10;assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FAILED&&d.fault&&!d.baseline_valid);
 puts("PASS dirty windows: two source banks at corners, stale request uses no SPI, canceled NEW repaired in 144 bytes, periodic GC and OLD failure preserved");
}
static void full_window_du(void){
 uc8279_driver_t d=fresh();
 d.partial_window_updates=true;d.full_window_du=true;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_FULL);
 unsigned activations=d.activations;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_UNCHANGED&&d.activations==activations);

 black(70,100);
 uc8279_plan_t plan=uc8279_plan(&d,frame,sizeof(frame));
 assert(plan.mode==UC8279_DU&&plan.gc_reason==UC8279_GC_NONE);
 assert(plan.window.x0==0&&plan.window.x1==791&&plan.window.y0==0&&plan.window.y1==527);
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU);
 assert(d.timings.frame_write_bytes==2*UC8279_FRAME_BYTES&&d.activations==activations+1);

 black(124,131);refresh_checks=0;
 d.refresh_current=deny_before_activation;d.refresh_context=&m;
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_SUPERSEDED&&d.window_dirty);
 assert(d.activations==activations+1);
 d.refresh_current=NULL;d.full_window_du=false;
 memcpy(frame,baseline,sizeof(frame));
 black(15,1);
 /* A cropped update cannot inherit unactivated pixels from the complete
    NEW bank. Both banks are repaired over the canceled full window. */
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU&&!d.window_dirty);
 assert(d.timings.frame_write_bytes==2*UC8279_FRAME_BYTES);
 assert(uc8279_rotate_cw(frame,sizeof(frame),rotated,sizeof(rotated)));
 assert(!memcmp(m.ram,rotated,sizeof(rotated))&&!memcmp(m.old_ram,rotated,sizeof(rotated)));

 black(100,753);
 assert(uc8279_display(&d,frame,sizeof(frame))==UC8279_DU&&d.timings.frame_write_bytes==32);
 puts("PASS full-window DU: full dual bank write, cancellation recovery, then narrow updates");
}
int main(void) { dirty_windows(); full_window_du(); superseded_frame(); retained_prepare(); retained_resume(); continuous_reading(); analog_parking(); pixel_threshold(); rotation(); init_and_stream(); fail_closed(); refresh_plan(); puts("PASS UC8279: full rotation, streamed bytes, supplier init/LUT/clear, GC/DU budget, idle reset, BUSY polarity/timeouts, no late ACK"); return 0; }
