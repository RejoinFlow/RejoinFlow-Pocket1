#include "../main/clock.c"
#include <assert.h>
#include <stdio.h>
SemaphoreHandle_t cb_lock;
atomic_bool cb_record_active;
#ifdef CB_BOARD_V3_NON_TOUCH
atomic_bool cb_safe,cb_rec_pressed,cb_audio_unsaved,cb_reconfiguring;
static bool phone_setup_active;
bool cb_phone_setup_active(void){return phone_setup_active;}
#endif
bool cb_time_known,cb_utc_offset_known;int cb_utc_offset_minutes;uint64_t cb_unix_ms,cb_sync_ms;
static uint64_t now=1000;static uint8_t registers[18];static bool absent,fail_write,standby,shutting_down;static unsigned writes;
uint64_t cb_now(void){return now;}
bool cb_power_shutting_down(void){return shutting_down;}
bool cb_pm_standby(void){return standby;}
void cb_pm_work_begin(void){}void cb_pm_work_end(void){}
void vTaskDelay(uint32_t t){now+=t;}
int xTaskCreate(void (*f)(void *),const char *n,uint32_t z,void *a,unsigned p,void **h){(void)f;(void)n;(void)z;(void)a;(void)p;(void)h;return 1;}
bool cb_read(uint8_t a,uint8_t r,uint8_t *v,size_t n){assert(a==0x51&&r+n<=18);if(absent)return false;memcpy(v,registers+r,n);return true;}
bool cb_write_bytes(uint8_t a,uint8_t r,const uint8_t *v,size_t n){assert(a==0x51&&r+n<=18);writes++;if(fail_write&&r==4){registers[4]=v[0];return false;}memcpy(registers+r,v,n);return true;}
bool cb_write(uint8_t a,uint8_t r,uint8_t v){return cb_write_bytes(a,r,&v,1);}
int nvs_open(const char *s,int m,int *n){(void)s;(void)m;*n=1;return 0;}
int nvs_get_i32(int n,const char *s,int32_t *v){(void)n;(void)s;*v=480;return 0;}
int nvs_set_i32(int n,const char *s,int32_t v){(void)n;(void)s;assert(v==480);return 0;}
int nvs_commit(int n){(void)n;return 0;}void nvs_close(int n){(void)n;}
#ifdef CB_BOARD_V3_NON_TOUCH
static void usb_clock_cases(void){
 cb_safe=true;
 cb_record_active=false;
 standby=false;
 unsigned initial_writes=writes;
 uint64_t initial_time=cb_unix_ms;
 const char *invalid[]={
  "", " 1577836800 0", "-2500000000 0", "1577836799 0", "4102444800 0",
  "99999999999999999999999 0", "1577836800", "1577836800  0",
  "1577836800 +", "1577836800 -841", "1577836800 841", "1577836800 0 junk",
  "1577836800 +99999999999999999999999", "1577836800 -99999999999999999999999",
 };
 for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++)assert(!strcmp(cb_clock_usb(invalid[i]),"Clock invalid"));
 assert(cb_unix_ms==initial_time&&writes==initial_writes);

 cb_safe=false;assert(!strcmp(cb_clock_usb("1792368000 480"),"Clock busy"));cb_safe=true;
 atomic_bool *busy[]={&cb_record_active,&cb_rec_pressed,&cb_audio_unsaved,&cb_reconfiguring};
 for(size_t i=0;i<sizeof(busy)/sizeof(*busy);i++){
  atomic_store(busy[i],true);assert(!strcmp(cb_clock_usb("1792368000 480"),"Clock busy"));atomic_store(busy[i],false);
 }
 shutting_down=true;assert(!strcmp(cb_clock_usb("1792368000 480"),"Clock busy"));shutting_down=false;
 phone_setup_active=true;assert(!strcmp(cb_clock_usb("1792368000 480"),"Clock busy"));phone_setup_active=false;
 assert(cb_unix_ms==initial_time&&writes==initial_writes);

 assert(!strcmp(cb_clock_usb("1577836800 -840"),"Clock accepted"));
 assert(cb_time_known&&cb_unix_ms==1577836800000ULL&&cb_utc_offset_known&&cb_utc_offset_minutes==-840);
 assert(!strcmp(clock_source,"desktop")&&writes==initial_writes);
 cb_clock_sync_source(1792368000000ULL,0,false,"cloud");
 assert(cb_unix_ms==1792368000000ULL&&cb_utc_offset_known&&cb_utc_offset_minutes==-840);
 assert(!strcmp(cb_clock_usb("4102444799 +840"),"Clock accepted"));
 assert(cb_unix_ms==4102444799000ULL&&cb_utc_offset_known&&cb_utc_offset_minutes==840&&writes==initial_writes);
 cb_utc_offset_known=false;
 cb_clock_sync_source(1792368000000ULL,0,false,"cloud");
 assert(!cb_utc_offset_known);
 puts("PASS V3 USB clock: exact integer limits, busy guards, preserved UTC offset and deferred RTC I/O");
}
#endif
int main(void){
 char stamp[25];
 assert(cb_clock_format_utc(1709251199007ULL,true,stamp)&&!strcmp(stamp,"2024-02-29T23:59:59.007Z"));
 assert(cb_clock_format_utc(1709251200000ULL,false,stamp)&&!strcmp(stamp,"2024-03-01T00:00:00Z"));
 uint64_t epoch=0;uint8_t leap[]={0x59,0x59,0x23,0x29,4,2,0x24};assert(decode(leap,&epoch)&&epoch==1709251199000ULL);
 leap[6]=0x23;assert(!decode(leap,&epoch));leap[6]=0x24;leap[1]=0x6a;assert(!decode(leap,&epoch));
 assert(cb_clock_start()&&cb_utc_offset_minutes==480);absent=true;clock_step();assert(!strcmp(rtc_state,"no_response")&&!cb_time_known&&writes==0);
 absent=false;now+=5000;registers[4]=0x80;clock_step();assert(!strcmp(rtc_state,"oscillator_stopped")&&!cb_time_known);
 cb_clock_sync(1792368000000ULL,480,true);now+=5000;clock_step();assert(registers[3]==0xc7&&!(registers[0]&0x22)&&!strcmp(rtc_state,"checking"));
 cb_time_known=false;now+=5000;registers[4]=0x10;clock_step();assert(!strcmp(rtc_state,"ready")&&cb_time_known&&!strcmp(clock_source,"rtc"));
 now+=5000;clock_step();assert(!strcmp(rtc_state,"not_ticking"));
 // An interrupted calendar write invalidates provenance and still releases STOP.
 fail_write=true;assert(!set_calendar(1792368000000ULL));assert(registers[3]==0&&!(registers[0]&0x20));fail_write=false;
 assert(!read_calendar(&epoch)&&!strcmp(rtc_state,"uninitialized"));
 unsigned before=writes;cb_record_active=true;write_pending=true;now+=10000;clock_step();assert(writes==before);cb_record_active=false;standby=true;clock_step();assert(writes==before);
#ifdef CB_BOARD_V3_NON_TOUCH
 usb_clock_cases();
#endif
 puts("PASS RTC: leap day/BCD validation, absent and stopped diagnostics, authenticated UTC write/readback, ticking recovery, interrupted write provenance, recording/standby exclusion");return 0;
}
