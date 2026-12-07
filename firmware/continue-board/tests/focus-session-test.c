#include "focus_session.h"
#include "zhihu_explore.h"
#include <assert.h>
#include <stdio.h>

int main(void){
    cb_focus_session_t focus={0};
    assert(cb_focus_duration(&focus)==25);
    cb_focus_toggle(&focus,1000);
    assert(cb_focus_remaining(&focus,61000)==24*60000u);
    cb_focus_toggle(&focus,61000);
    assert(!focus.ends&&cb_focus_remaining(&focus,180000)==24*60000u);
    cb_focus_toggle(&focus,180000);
    cb_focus_update(&focus,focus.ends);
    assert(focus.completed&&!cb_focus_remaining(&focus,180000));
    cb_focus_stop(&focus);
    assert(!focus.completed);
    cb_page_t page={.id="zhihu-explore-detail",.message_id="2111846080329543938",.page=CB_CUSTOM1,.detail=0};
    assert(!strcmp(cb_zhihu_explore_detail_id(&page),page.message_id));
    strcpy(page.id,"zhihu-explore-qr");
    assert(!cb_zhihu_explore_detail_id(&page));
    strcpy(page.id,"cache-detail");
    strcpy(page.thread_id,"zhx_2111846080329543938");
    assert(!strcmp(cb_zhihu_explore_detail_id(&page),page.message_id));
    assert(cb_zhihu_annotation_id("zhihu-question-2111846080329543938"));
    assert(!cb_zhihu_annotation_id("zhihu-question-01"));
    assert(!cb_zhihu_annotation_id("zhihu-question-1/answer/2"));
    puts("Focus timer and confirmed Explore source format passed.");
    return 0;
}
