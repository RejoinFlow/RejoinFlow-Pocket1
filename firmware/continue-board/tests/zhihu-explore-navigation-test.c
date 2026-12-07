#include "connection_feedback.h"
#include <assert.h>
#include <stdio.h>

int main(void){
    const uint32_t layout=CB_SECTIONS_CACHE|CB_INSPIRATION|(CB_THINKING<<4)|(CB_AI<<8)|(CB_CUSTOM1<<12);
    cb_workspace_layout_set(layout);
    assert(cb_builtin_request(CB_BUILTIN_EXPLORE));
    assert(cb_reading_column(NULL,CB_BUILTIN_AI,"right",true)==CB_BUILTIN_EXPLORE);
    assert(cb_reading_column(NULL,CB_BUILTIN_EXPLORE,"right",true)==CB_READING);
    assert(cb_reading_column(NULL,CB_READING,"left",true)==CB_BUILTIN_EXPLORE);
    assert(cb_navigate(NULL,CB_BUILTIN_EXPLORE,"back",false)==CB_BUILTIN_HOME);

    cb_bundle_t cache={.count=5,.home_id="home"};
    cache.pages[0]=(cb_page_t){.id="home",.page=CB_HOME,.detail=-1};
    cache.pages[1]=(cb_page_t){.id="action-list",.page=CB_THINKING,.detail=-1,.thread_id="pushed-question"};
    cache.pages[2]=(cb_page_t){.id="action-detail",.page=CB_THINKING,.detail=0,.thread_id="pushed-question"};
    cache.pages[3]=(cb_page_t){.id="zhihu-list",.page=CB_CUSTOM1,.detail=-1};
    cache.pages[4]=(cb_page_t){.id="zhihu-detail",.page=CB_CUSTOM1,.detail=0,.thread_id="zhx_2111846080329543938"};
    assert(cb_reading_column(&cache,1,"right",true)==CB_BUILTIN_AI);
    assert(cb_reading_column(&cache,CB_BUILTIN_AI,"right",true)==CB_BUILTIN_EXPLORE);
    assert(cb_reading_column(&cache,CB_BUILTIN_EXPLORE,"left",true)==CB_BUILTIN_AI);
    assert(cb_navigate(&cache,1,"action",false)==2);
    strcpy(cache.pages[3].thread_id,cache.pages[4].thread_id);
    assert(cb_reading_column(&cache,CB_BUILTIN_AI,"right",true)==3);
    assert(cb_navigate(&cache,3,"action",false)==4);
    assert(cb_navigate(&cache,4,"back",false)==3);
    cb_workspace_layout_set(CB_SECTIONS_CACHE|CB_INSPIRATION|(CB_THINKING<<4)|(CB_AI<<8));
    assert(cb_reading_column(&cache,CB_BUILTIN_AI,"right",true)==CB_READING);
    puts("PASS Explore route with no cache, an empty list, or verified cards. Action stays separate.");
    return 0;
}
