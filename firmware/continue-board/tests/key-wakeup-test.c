#include "../main/key_wakeup.c"
#include <assert.h>
#include <stdio.h>
/* Model the actual S3 register sharing and immediate level reassertion. The
   old unmasked ISR consumes the entire service budget while a key is held. */
static bool enabled,level=true,flip_on_arm;static int trigger,fail,interrupts;
int gpio_intr_disable(int pin){assert(pin==4);enabled=false;return ESP_OK;}
int gpio_intr_enable(int pin){assert(pin==4);if(fail==3)return ESP_FAIL;enabled=true;return ESP_OK;}
int gpio_set_intr_type(int pin,gpio_int_type_t t){assert(pin==4&&!enabled);if(fail==1)return ESP_FAIL;trigger=t;return ESP_OK;}
int gpio_wakeup_enable(int pin,gpio_int_type_t t){assert(pin==4&&!enabled);if(fail==2)return ESP_FAIL;trigger=t;if(flip_on_arm){level=!level;flip_on_arm=false;}return ESP_OK;}
static bool asserted(void){return enabled&&((trigger==GPIO_INTR_LOW_LEVEL&&!level)||(trigger==GPIO_INTR_HIGH_LEVEL&&level));}
static unsigned service(bool fixed){unsigned n=0;while(asserted()&&n<1000){if(fixed)cb_key_wakeup_mask(4);interrupts++;n++;}return n;}
int main(void){
 assert(cb_key_wakeup_arm(4,false));level=false;assert(service(false)==1000);
 assert(service(true)==1&&!enabled);assert(service(true)==0);
 for(unsigned cycle=0;cycle<100;cycle++){
  level=false;assert(cb_key_wakeup_arm(4,true));assert(service(true)==0);
  level=true;assert(service(true)==1);assert(service(true)==0);
  assert(cb_key_wakeup_arm(4,false));assert(service(true)==0);
  level=false;assert(service(true)==1);assert(service(true)==0);
 }
 /* Edge arriving during re-arm is not lost, even with a retained switch. */
 level=true;flip_on_arm=true;assert(cb_key_wakeup_arm(4,false));assert(service(true)==1);
 for(fail=1;fail<=3;fail++){assert(!cb_key_wakeup_arm(4,true));assert(!enabled);}
 puts("S3 shared wake trigger: held keys, release, rearm races and failure masking passed");return 0;
}
