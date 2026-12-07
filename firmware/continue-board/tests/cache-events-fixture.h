/* Real cache generations; this fixture deliberately has no durable NVS. */
#include "../main/cloud_events.c"
atomic_bool cb_shutdown_requested;
SemaphoreHandle_t cb_fs_lock=(void *)2;
int nvs_open(const char *name,int mode,nvs_handle_t *out){(void)name;(void)mode;(void)out;return ESP_FAIL;}
void nvs_close(nvs_handle_t h){(void)h;}
int nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *n){(void)h;(void)key;(void)out;(void)n;return ESP_ERR_NVS_NOT_FOUND;}
int nvs_set_blob(nvs_handle_t h,const char *key,const void *in,size_t n){(void)h;(void)key;(void)in;(void)n;assert(!"cache hint must not write NVS");return ESP_FAIL;}
int nvs_commit(nvs_handle_t h){(void)h;assert(!"cache hint must not commit NVS");return ESP_FAIL;}
