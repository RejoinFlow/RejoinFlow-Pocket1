#include "app.h"
#include "network_profiles.h"
#include "network_config.h"
#include "wifi_ssid.h"
#include "wifi_json.h"
#include "nvs.h"
#include <string.h>
#include <stdint.h>
#define PROFILE_MAGIC UINT32_C(0x43575031)
_Static_assert(sizeof(cb_wifi_profiles_t)==404,"Versioned Wi-Fi profile storage ABI");
static uint32_t active_revision;static int active_index=-1;static unsigned switches;
static bool credential(const char *ssid,const char *password){
 if(!ssid||!password||!cb_wifi_ssid_valid((const unsigned char *)ssid,strlen(ssid))||strlen(password)>64)return false;
 cb_lan_config_t c={0};strcpy(c.host,"auto");strcpy(c.ssid,ssid);strcpy(c.password,password);return cb_lan_valid(&c);
}
bool cb_wifi_profiles_valid(const cb_wifi_profiles_t *p){
 if(p->magic!=PROFILE_MAGIC||p->version!=1||!p->revision||p->count<1||p->count>4||p->preferred>=p->count||p->reserved)return false;
 for(unsigned i=0;i<4;i++){
  const cb_wifi_profile_t *v=&p->profiles[i];
  if(!memchr(v->ssid,0,sizeof(v->ssid))||!memchr(v->password,0,sizeof(v->password)))return false;
  if(i<p->count){if(!credential(v->ssid,v->password))return false;for(unsigned j=0;j<i;j++)if(!strcmp(v->ssid,p->profiles[j].ssid))return false;}
  else if(v->ssid[0]||v->password[0])return false;
 }return true;
}
bool cb_wifi_profiles_load(cb_wifi_profiles_t *out){
 memset(out,0,sizeof(*out));nvs_handle_t h;
 if(nvs_open("lan",NVS_READONLY,&h)==ESP_OK){size_t n=sizeof(*out);bool ok=nvs_get_blob(h,"wifi_profiles",out,&n)==ESP_OK&&n==sizeof(*out)&&cb_wifi_profiles_valid(out);nvs_close(h);if(ok)return true;}
 memset(out,0,sizeof(*out));out->magic=PROFILE_MAGIC;out->version=1;
 cb_lan_config_t legacy={0};bool loaded=cb_lan_load(&legacy)&&credential(legacy.ssid,legacy.password);
 if(loaded){out->count=1;strcpy(out->profiles[0].ssid,legacy.ssid);strcpy(out->profiles[0].password,legacy.password);}
 memset(&legacy,0,sizeof(legacy));return loaded;
}
static int find(const cb_wifi_profiles_t *p,const char *ssid){for(unsigned i=0;i<p->count;i++)if(!strcmp(p->profiles[i].ssid,ssid))return (int)i;return -1;}
static const char *put(cb_wifi_profiles_t *p,const char *ssid,const char *pw){
 if(!credential(ssid,pw))return "invalid_configuration";
 int i=find(p,ssid);if(i<0){if(p->count==4)return "wifi_profiles_full";i=p->count++;}
 memset(&p->profiles[i],0,sizeof(p->profiles[i]));strcpy(p->profiles[i].ssid,ssid);strcpy(p->profiles[i].password,pw);return NULL;
}
const char *cb_wifi_profiles_prepare(const char *ssid,const char *pw,uint32_t expected,cb_wifi_profiles_t *out){
 cb_wifi_profiles_load(out);if(out->revision!=expected)return "profile_revision_conflict";
 const char *error=put(out,ssid,pw);if(error)return error;
 if(expected==UINT32_MAX)return "profile_revision_conflict";
 out->preferred=(uint8_t)find(out,ssid);out->revision=expected+1;return NULL;
}
const char *cb_wifi_profiles_preflight(const char *ssid,const char *pw,uint32_t revision){cb_wifi_profiles_t p;const char *e=cb_wifi_profiles_prepare(ssid,pw,revision,&p);memset(&p,0,sizeof(p));return e;}
static bool fields(const cJSON *j,const char *const *names,unsigned count,unsigned required){
 if(!cJSON_IsObject(j))return false;
 unsigned seen=0;const cJSON *v=NULL;
 cJSON_ArrayForEach(v,j){unsigned i;for(i=0;i<count;i++)if(v->string&&!strcmp(v->string,names[i]))break;if(i==count||(seen&(1u<<i)))return false;seen|=1u<<i;}
 return (seen&required)==required;
}
const char *cb_wifi_profiles_merge_json(const char *text,cb_wifi_profiles_t *out){
 if(!text||strlen(text)>2048||!cb_wifi_json_valid(text))return "invalid_configuration";
 cJSON *j=cJSON_ParseWithOpts(text,NULL,true);const char *error="invalid_configuration";
 static const char *keys[]={"version","expectedRevision","profiles","preferredSsid","replace"},*entry[]={"ssid","password"};
 if(!fields(j,keys,5,7))goto done;
 const cJSON *version=cJSON_GetObjectItem(j,"version"),*rev=cJSON_GetObjectItem(j,"expectedRevision"),*list=cJSON_GetObjectItem(j,"profiles"),*replace=cJSON_GetObjectItem(j,"replace"),*pref=cJSON_GetObjectItem(j,"preferredSsid");
 if(!cJSON_IsNumber(version)||version->valuedouble!=1||!cJSON_IsNumber(rev)||rev->valuedouble<0||rev->valuedouble>=UINT32_MAX||rev->valuedouble!=(uint32_t)rev->valuedouble||!cJSON_IsArray(list)||cJSON_GetArraySize(list)<1||cJSON_GetArraySize(list)>4||(replace&&!cJSON_IsBool(replace))||(pref&&!cJSON_IsString(pref)))goto done;
 cb_wifi_profiles_load(out);if(out->revision!=(uint32_t)rev->valuedouble){error="profile_revision_conflict";goto done;}
 char preferred[33]={0};if(out->count)strcpy(preferred,out->profiles[out->preferred].ssid);
 if(cJSON_IsTrue(replace)){memset(out->profiles,0,sizeof(out->profiles));out->count=0;preferred[0]=0;}
 const cJSON *v=NULL;cJSON_ArrayForEach(v,list){
  if(!fields(v,entry,2,3))goto done;
  const char *ssid=cJSON_GetStringValue(cJSON_GetObjectItem(v,"ssid")),*pw=cJSON_GetStringValue(cJSON_GetObjectItem(v,"password"));
  const cJSON *before=NULL;for(before=list->child;before!=v;before=before->next){const char *s=cJSON_GetStringValue(cJSON_GetObjectItem(before,"ssid"));if(s&&ssid&&!strcmp(s,ssid))goto done;}
  error=put(out,ssid,pw);if(error)goto done;error="invalid_configuration";
 }
 if(pref){const char *s=cJSON_GetStringValue(pref);if(strlen(s)>32)goto invalid;strcpy(preferred,s);}
 if(!preferred[0])strcpy(preferred,out->profiles[0].ssid);
 int index=find(out,preferred);if(index<0)goto invalid;
 out->preferred=(uint8_t)index;out->revision=(uint32_t)rev->valuedouble+1;error=NULL;goto done;
invalid:error="invalid_configuration";
done:cJSON_Delete(j);return error;
}
bool cb_wifi_profiles_store(const cb_wifi_profiles_t *p){
 if(!cb_wifi_profiles_valid(p))return false;
 nvs_handle_t h;
 if(nvs_open("lan",NVS_READWRITE,&h)!=ESP_OK)return false;
 bool ok=nvs_set_blob(h,"wifi_profiles",p,sizeof(*p))==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);
 cb_wifi_profiles_t read={0};ok=ok&&cb_wifi_profiles_load(&read)&&!memcmp(p,&read,sizeof(read));memset(&read,0,sizeof(read));return ok;
}
bool cb_wifi_profiles_persisted_matches(const cb_wifi_profiles_t *p){
 nvs_handle_t h;if(nvs_open("lan",NVS_READONLY,&h)!=ESP_OK)return false;
 cb_wifi_profiles_t stored={0};size_t n=sizeof(stored);int result=nvs_get_blob(h,"wifi_profiles",&stored,&n);nvs_close(h);
 bool equal=p->revision?(result==ESP_OK&&n==sizeof(stored)&&!memcmp(p,&stored,n)):(result==ESP_ERR_NVS_NOT_FOUND);
 memset(&stored,0,sizeof(stored));return equal;
}
void cb_wifi_profiles_runtime(uint32_t revision,int index,unsigned changed){xSemaphoreTake(cb_lock,portMAX_DELAY);active_revision=revision;active_index=index;switches=changed;xSemaphoreGive(cb_lock);}
void cb_wifi_profiles_active(uint32_t *revision,int *index){xSemaphoreTake(cb_lock,portMAX_DELAY);if(revision)*revision=active_revision;if(index)*index=active_index;xSemaphoreGive(cb_lock);}
void cb_wifi_profiles_usb_status(cJSON *out){
 cb_wifi_profiles_t p;cb_wifi_profiles_load(&p);
 cJSON_AddNumberToObject(out,"wifiProfilesVersion",1);cJSON_AddNumberToObject(out,"wifiProfilesRevision",p.revision);cJSON_AddNumberToObject(out,"wifiProfileCount",p.count);
 xSemaphoreTake(cb_lock,portMAX_DELAY);cJSON_AddNumberToObject(out,"wifiProfileActiveIndex",active_index);cJSON_AddNumberToObject(out,"wifiProfileSwitches",switches);xSemaphoreGive(cb_lock);cJSON_AddBoolToObject(out,"wifiReady",cb_wifi_ready);memset(&p,0,sizeof(p));
}
cJSON *cb_wifi_profiles_read(void){
 cb_wifi_profiles_t p;cb_wifi_profiles_load(&p);cJSON *out=cJSON_CreateObject();cJSON_AddStringToObject(out,"type","wifi-profiles");cJSON_AddNumberToObject(out,"version",1);cJSON_AddStringToObject(out,"hardwareId",cb_hardware_id);cJSON_AddNumberToObject(out,"revision",p.revision);
 if(p.count)cJSON_AddStringToObject(out,"preferredSsid",p.profiles[p.preferred].ssid);
 cJSON *rows=cJSON_AddArrayToObject(out,"profiles");
 for(unsigned i=0;i<p.count;i++){cJSON *v=cJSON_CreateObject();cJSON_AddStringToObject(v,"ssid",p.profiles[i].ssid);cJSON_AddNumberToObject(v,"index",i);cJSON_AddBoolToObject(v,"preferred",i==p.preferred);cJSON_AddItemToArray(rows,v);}memset(&p,0,sizeof(p));return out;
}
