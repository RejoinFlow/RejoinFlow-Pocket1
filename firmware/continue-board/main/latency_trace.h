#pragma once
#include "app.h"
#include <stdio.h>
/* USB-only counters. No user content, URL or credential may enter this trace. */
typedef struct {uint64_t started,changed,ms[7];unsigned phase;} cb_http_trace_t;
static inline cb_http_trace_t cb_http_trace_begin(void){uint64_t now=cb_now();return (cb_http_trace_t){.started=now,.changed=now};}
static inline void cb_http_trace_phase(cb_http_trace_t *t,unsigned phase){uint64_t now=cb_now();t->ms[t->phase]+=now-t->changed;t->changed=now;t->phase=phase;}
static inline void cb_http_trace_end(cb_http_trace_t *t,const char *request,const char *stage,int status,int error){
 cb_http_trace_phase(t,6);
 printf("CB_METRIC {\"v\":1,\"kind\":\"http\",\"uptimeMs\":%llu,\"request\":\"%s\",\"stage\":\"%s\",\"httpStatus\":%d,\"espError\":%d,\"queueMs\":%llu,\"prepareMs\":%llu,\"connectMs\":%llu,\"writeMs\":%llu,\"headersMs\":%llu,\"bodyMs\":%llu,\"cleanupMs\":%llu,\"totalMs\":%llu}\n",
  (unsigned long long)t->changed,request,stage,status,error,(unsigned long long)t->ms[0],(unsigned long long)t->ms[1],(unsigned long long)t->ms[2],(unsigned long long)t->ms[3],(unsigned long long)t->ms[4],(unsigned long long)t->ms[5],(unsigned long long)t->ms[6],(unsigned long long)(t->changed-t->started));
}
static inline void cb_live_trace(const char *id,const char *event,uint64_t ms,unsigned revision){printf("CB_METRIC {\"v\":1,\"kind\":\"live\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"event\":\"%s\",\"elapsedMs\":%llu,\"revision\":%u}\n",(unsigned long long)cb_now(),id,event,(unsigned long long)ms,revision);}
