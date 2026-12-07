#include "board_pins_v3_non_touch.h"
#include "key_scanner.h"
#include "policy.h"
#include <assert.h>
#include <stdio.h>

static const int pins[]={
    HT_GPIO_KEY_LEFT_N,HT_GPIO_KEY_RIGHT_N,HT_GPIO_KEY_ACTION_N,
    HT_GPIO_KEY_BACK_N,HT_GPIO_KEY_RECORD_N,HT_GPIO_PWR_IRQ_N,
};
enum { REC=HT_GPIO_KEY_RECORD_N, PMIC=HT_GPIO_PWR_IRQ_N };
typedef struct {
    bool low,enabled;
    gpio_int_type_t trigger,wake;
    gpio_isr_t handler;
    void *argument;
} pin_t;
static pin_t gpio[48];
static unsigned notifications;
static cb_key_scanner_t scanner;
static cb_rec_policy_t policy;

static void interrupt(void *argument)
{
    int pin=(int)(uintptr_t)argument;
    cb_key_wakeup_mask(pin);
    if(pin==REC)notifications++;
}

static void deliver(int pin)
{
    pin_t *state=&gpio[pin];
    if(state->enabled&&state->handler&&
       (state->low?state->trigger==GPIO_INTR_LOW_LEVEL:state->trigger==GPIO_INTR_HIGH_LEVEL))
        state->handler(state->argument);
}

int gpio_get_level(int pin){return !gpio[pin].low;}
int gpio_install_isr_service(int flags){assert(flags==ESP_INTR_FLAG_IRAM);return ESP_OK;}
int gpio_isr_handler_add(int pin,gpio_isr_t handler,void *argument)
{
    gpio[pin].handler=handler;gpio[pin].argument=argument;return ESP_OK;
}
int gpio_set_intr_type(int pin,gpio_int_type_t trigger){gpio[pin].trigger=trigger;return ESP_OK;}
int gpio_intr_disable(int pin){gpio[pin].enabled=false;return ESP_OK;}
int gpio_intr_enable(int pin){gpio[pin].enabled=true;deliver(pin);return ESP_OK;}
int gpio_wakeup_enable(int pin,gpio_int_type_t mode){gpio[pin].wake=mode;return ESP_OK;}

static void level(int pin,bool low){gpio[pin].low=low;deliver(pin);}

static void setup(bool boot_held)
{
    for(unsigned i=0;i<sizeof(gpio)/sizeof(*gpio);i++)gpio[i]=(pin_t){0};
    notifications=0;level(REC,boot_held);
    cb_key_scanner_init(&scanner,cb_key_scanner_raw(pins),0,CB_SIDE_LONG_MS,CB_LONG_MS);
    cb_key_scanner_install(&scanner,pins,interrupt);
    cb_rec_init(&policy,scanner.keys[4].stable_pressed);
    cb_key_scanner_arm(&scanner,pins);
}

static cb_rec_event_t sample(unsigned now)
{
    cb_key_scanner_observe(&scanner,cb_key_scanner_raw(pins),now,false);
    key_event_t edge=cb_key_scanner_update(&scanner,4,now);
    cb_key_scanner_arm(&scanner,pins);
    if(edge==KEY_EVENT_SWITCH_ON||edge==KEY_EVENT_SWITCH_OFF)
        return cb_rec_edge(&policy,edge==KEY_EVENT_SWITCH_ON,now);
    return cb_rec_tick(&policy,now);
}

static key_event_t navigation_sample(unsigned key, bool down, unsigned now)
{
    level(pins[key],down);
    cb_key_scanner_observe(&scanner,cb_key_scanner_raw(pins),now,true);
    return cb_key_scanner_update(&scanner,key,now);
}

static void test_quick_navigation(void)
{
    for(unsigned key=0;key<3;key++){
        setup(false);
        assert(navigation_sample(key,true,10)==KEY_EVENT_NONE);
        assert(navigation_sample(key,false,19)==KEY_EVENT_NONE);
        assert(navigation_sample(key,false,40)==KEY_EVENT_NONE);
        assert(navigation_sample(key,true,50)==KEY_EVENT_NONE);
        assert(navigation_sample(key,true,69)==KEY_EVENT_NONE);
        assert(navigation_sample(key,true,70)==(key==2?KEY_EVENT_SWITCH_ON:KEY_EVENT_NONE));
        assert(navigation_sample(key,false,75)==KEY_EVENT_NONE);
        assert(navigation_sample(key,false,94)==KEY_EVENT_NONE);
        assert(navigation_sample(key,false,95)==(key==2?KEY_EVENT_SWITCH_OFF:KEY_EVENT_SHORT));
        assert(navigation_sample(key,false,120)==KEY_EVENT_NONE);
    }
    puts("PASS V3 page and Action contacts accept a 25 ms tap once and reject a 9 ms bounce");
}

int main(void)
{
    test_quick_navigation();
    setup(false);
    assert(gpio[REC].wake==GPIO_INTR_LOW_LEVEL&&!notifications);
    assert(cb_key_scanner_wait(&scanner,true,false,false,false)==2000);
    /* A press can happen after raw was sampled while its IRQ is masked. */
    cb_key_wakeup_mask(REC);
    level(REC,true);
    assert(!notifications);
    cb_key_scanner_arm(&scanner,pins);
    assert(gpio[REC].wake==GPIO_INTR_LOW_LEVEL&&notifications==1);
    assert(sample(110)==CB_REC_NONE);
    assert(cb_key_scanner_wait(&scanner,true,false,false,false)==10);
    /* V3 requires a hold after the debounced edge. The 30 ms wake debounce
       must not start a provisional recording as on the legacy board. */
    assert(sample(139)==CB_REC_NONE&&sample(140)==CB_REC_NONE);
    assert(gpio[REC].wake==GPIO_INTR_HIGH_LEVEL);
    assert(sample(140+CB_REC_HOLD_MS-1)==CB_REC_NONE&&sample(140+CB_REC_HOLD_MS)==CB_REC_START);
    assert(sample(400)==CB_REC_NONE);
    /* The paired release in the same gap must stop the same capture. */
    cb_key_wakeup_mask(REC);
    level(REC,false);
    cb_key_scanner_arm(&scanner,pins);
    assert(gpio[REC].wake==GPIO_INTR_HIGH_LEVEL&&notifications==2);
    assert(sample(410)==CB_REC_NONE&&sample(440)==CB_REC_STOP);
    assert(!policy.active&&gpio[REC].wake==GPIO_INTR_LOW_LEVEL);

    /* A release before the V3 PTT hold threshold must never start audio. */
    setup(false);
    level(REC,true);
    assert(sample(110)==CB_REC_NONE&&sample(140)==CB_REC_NONE);
    level(REC,false);
    assert(sample(200)==CB_REC_NONE&&sample(230)==CB_REC_NONE);
    assert(!policy.active&&!policy.hold_candidate&&sample(400)==CB_REC_NONE);
    assert(gpio[REC].wake==GPIO_INTR_LOW_LEVEL);

    setup(true);
    assert(gpio[REC].wake==GPIO_INTR_HIGH_LEVEL&&sample(500)==CB_REC_NONE&&!policy.active);
    level(REC,false);
    assert(sample(510)==CB_REC_NONE&&sample(540)==CB_REC_NONE&&!policy.active);
    level(REC,true);
    assert(sample(550)==CB_REC_NONE&&sample(580)==CB_REC_NONE);
    assert(sample(580+CB_REC_HOLD_MS-1)==CB_REC_NONE&&sample(580+CB_REC_HOLD_MS)==CB_REC_START);
    /* PMIC still follows its current independent asserted IRQ level. */
    cb_key_wakeup_mask(PMIC);level(PMIC,true);cb_key_scanner_arm(&scanner,pins);
    assert(gpio[PMIC].wake==GPIO_INTR_HIGH_LEVEL);
    puts("PASS V3 standby REC: masked sample/rearm press and release wake correctly, one start/stop, boot-held ignored until release, PMIC remains independent");
    return 0;
}
