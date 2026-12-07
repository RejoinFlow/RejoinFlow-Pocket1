/* Keep all established adapter dependencies, replacing only the five picker
 * callbacks with the active/full-canvas picker exercised by this fixture. */
#define cb_panel_active unused_panel_active
#define cb_panel_revision unused_panel_revision
#define cb_panel_frame unused_panel_frame
#define cb_panel_shown_locked unused_panel_shown_locked
#define cb_panel_cancel unused_panel_cancel
#define cb_local_spark_recent_revision unused_local_spark_recent_revision
#define cb_live_prepare unused_live_prepare
#include "workflow-fakes.c"
void cb_network_dictation_status_wake(void){}
