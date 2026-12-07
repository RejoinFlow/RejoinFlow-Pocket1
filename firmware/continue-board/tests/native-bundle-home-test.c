#include "policy.h"
#include "connection_feedback.h"
#include <assert.h>
#include <stdio.h>

int main(void){
    const cb_page_kind_t kinds[]={CB_INSPIRATION,CB_THINKING,CB_AI,CB_OC};
    cb_bundle_t b={.version=CB_SECTIONS_CACHE,.count=CB_MAX_PAGES,.home_id=CB_NATIVE_HOME_FRAME_ID};
    for(unsigned i=0;i<4;i++){
        b.version|=(unsigned)kinds[i]<<(4*i);
        for(unsigned j=0;j<4;j++){
            unsigned at=8*i+2*j;
            cb_page_t *row=&b.pages[at],*detail=&b.pages[at+1];
            row->page=detail->page=kinds[i];row->detail=-1;detail->detail=0;
            snprintf(row->id,sizeof(row->id),"list-%u-%u",i,j);
            snprintf(detail->id,sizeof(detail->id),"detail-%u-%u",i,j);
            snprintf(row->thread_id,sizeof(row->thread_id),"thread-%u-%u",i,j);
            strcpy(detail->thread_id,row->thread_id);
        }
    }
    assert(cb_native_home_valid(&b));
    int home=cb_bundle_home(&b);
    assert(home==CB_BUILTIN_HOME);
    assert(cb_navigate(&b,home,"right",false)==home);
    assert(cb_navigate(&b,home,"action",false)==0);
    assert(cb_reading_column(&b,home,"left",true)==CB_READING);
    int first=cb_reading_column(&b,home,"right",true);
    for(unsigned i=0;i<4;i++){
        assert(first==(int)(8*i));
        int fourth=first;
        for(unsigned j=0;j<3;j++)fourth=cb_navigate(&b,fourth,"right",false);
        assert(fourth==first+6);
        assert(cb_navigate(&b,fourth,"action",false)==fourth+1);
        assert(cb_navigate(&b,fourth+1,"back",false)==fourth);
        assert(cb_navigate(&b,fourth,"back",false)==home);
        assert(cb_navigate(&b,fourth+1,"power",false)==home);
        first=cb_reading_column(&b,first,"right",true);
    }
    assert(first==CB_READING);
    b.pages[31].detail=1;assert(!cb_native_home_valid(&b));b.pages[31].detail=0;
    strcpy(b.pages[31].id,CB_NATIVE_HOME_FRAME_ID);assert(!cb_native_home_valid(&b));
    puts("PASS native V3 home, exact open/back for each fourth row, reading transition, invalid frame rejection");
    return 0;
}
