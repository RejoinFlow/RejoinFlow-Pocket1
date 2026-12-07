#include "key_wakeup.h"
#include "driver/gpio.h"
#include "esp_attr.h"
void IRAM_ATTR cb_key_wakeup_mask(int pin){
    /* A held level must not re-enter the ISR until the scanner has run. */
    gpio_intr_disable(pin);
}
bool cb_key_wakeup_arm(int pin,bool low){
    gpio_intr_disable(pin);
    gpio_int_type_t next=low?GPIO_INTR_HIGH_LEVEL:GPIO_INTR_LOW_LEVEL;
    /* IDF wakeup_enable changes the shared hardware trigger. Set it through
       both APIs so the ISR clear-on-entry bookkeeping also stays level-based.
       Arm the opposite of the observed level: a transition during this sequence
       remains asserted and is delivered once as soon as interrupts are enabled. */
    if(gpio_set_intr_type(pin,next)!=ESP_OK||gpio_wakeup_enable(pin,next)!=ESP_OK)return false;
    return gpio_intr_enable(pin)==ESP_OK;
}
