/* Real dictation admission and real EPD composition/portable driver. The
 * menu callback deliberately covers the whole canvas, as the actual picker
 * does, so a missing idle cancel hides the rejection and fails pixel checks. */
#define CB_REJECTION_DISPLAY
#include "app.h"
bool test_live_text_expected(void);
bool test_live_preview_ready(void);
bool test_live_preview_frame(uint8_t *,const char *);
void test_live_preview_shown(bool);
unsigned test_live_feedback(void);
unsigned test_tools_view(void);
void test_tools_frame(uint8_t *,unsigned);
#define cb_action_dictation_cancel test_action_dictation_cancel
#define cb_action_dictation_config test_action_dictation_config
#include "../main/action_dictation.c"
#undef cb_action_dictation_cancel
#undef cb_action_dictation_config
#include "display-orientation-test.c"
