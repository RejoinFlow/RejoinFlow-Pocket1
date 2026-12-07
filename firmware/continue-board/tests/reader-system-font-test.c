#include "app.h"
#include "media.h"
#include "reader_system_font.h"
#include "reader_system_font.generated.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *font_pack;
static int64_t installed_size=-1,stage_size=CB_READER_SYSTEM_FONT_BYTES;
static bool foreground,tf_present;
static unsigned generation=1;
static const cb_reader_font_target_t internal={CB_MEDIA_INTERNAL,0};
static unsigned released_reads,publish_count;
static const char staged[]="tmp/net-reader-system-v1.part";
extern bool host_fs_locked,host_fs_contended;
extern uint64_t host_time;

bool cb_books_foreground_pending(void){
    assert(!host_fs_locked);
    return foreground;
}
void cb_books_sharp_atlas_published(void){
    assert(!host_fs_locked&&cb_system_reader_font_ready()&&!cb_system_reader_font_verifying());
    publish_count++;
}
unsigned cb_spi_card_generation(void){return generation;}
bool cb_media_ready(cb_media_t volume){return volume==CB_MEDIA_INTERNAL||tf_present;}
static int64_t mock_size(cb_media_t volume,const char *path){
    if(!strcmp(path,CB_SYSTEM_READER_FONT_PATH))return volume==CB_MEDIA_INTERNAL?installed_size:CB_READER_SYSTEM_FONT_BYTES;
    assert(!strcmp(path,staged));
    return stage_size;
}
int64_t cb_media_size_locked(cb_media_t volume,const char *path){
    assert(cb_media_ready(volume)&&host_fs_locked);
    return mock_size(volume,path);
}
bool cb_media_read_locked(cb_media_t volume,const char *path,size_t offset,void *dst,size_t size){
    assert(cb_media_ready(volume)&&host_fs_locked&&mock_size(volume,path)==CB_READER_SYSTEM_FONT_BYTES);
    assert(offset<=CB_READER_SYSTEM_FONT_BYTES&&size<=CB_READER_SYSTEM_FONT_BYTES-offset);
    memcpy(dst,font_pack+offset,size);
    released_reads++;
    return true;
}
static uint8_t *load(const char *path,size_t length){
    FILE *file=fopen(path,"rb");
    uint8_t *bytes=malloc(length);
    assert(file&&bytes&&fread(bytes,1,length,file)==length&&fgetc(file)==EOF&&!fclose(file));
    return bytes;
}
static void verify_until_ready(void){
    for(unsigned i=0;i<24&&!cb_system_reader_font_ready();i++)cb_system_reader_font_verify();
    assert(cb_system_reader_font_ready()&&!cb_system_reader_font_verifying()&&!host_fs_locked);
}
static bool checked_glyph(uint32_t cp,uint8_t glyph[112]){
    assert(xSemaphoreTake(cb_fs_lock,0)==pdTRUE);
    bool ok=cb_system_reader_font_glyph_locked(cp,glyph);
    xSemaphoreGive(cb_fs_lock);
    return ok;
}

int main(int argc,char **argv){
    assert(argc==4);
    cb_fs_lock=xSemaphoreCreateMutex();
    font_pack=load(argv[1],CB_READER_SYSTEM_FONT_BYTES);
    uint8_t *raw_atlas=load(argv[2],8+65536*112);
    uint8_t glyph[112];

    if(!strcmp(argv[3],"tf")){
        tf_present=true;
        cb_reader_font_target_t tf={CB_MEDIA_TF,generation};
        assert(cb_system_reader_font_check_file(tf,staged));
        cb_system_reader_font_verify();
        assert(cb_system_reader_font_verifying()&&!cb_system_reader_font_ready());
        generation++; /* Removal and remount between verification slices. */
        cb_system_reader_font_verify();
        assert(!cb_system_reader_font_verifying()&&!cb_system_reader_font_ready()&&!publish_count);
        assert(!cb_system_reader_font_check_file(tf,staged));
        host_time+=5000;
        verify_until_ready();
        assert(publish_count==1&&!strcmp(cb_system_reader_font_state(),"tf_system_ready"));
        assert(checked_glyph(0x8bfb,glyph)&&!memcmp(glyph,raw_atlas+8+0x8bfb*112,112));
        tf_present=false;
        assert(!cb_system_reader_font_ready()&&!checked_glyph(0x8bfb,glyph));
        tf_present=true;
        generation++;
        assert(!cb_system_reader_font_ready()&&!checked_glyph(0x8bfb,glyph));
        verify_until_ready();
        assert(publish_count==2&&checked_glyph(0x8bfb,glyph));
        free(raw_atlas);
        free(font_pack);
        puts("PASS V3 TF system font: pin, mount generation, cache invalidation and revalidation.");
        return 0;
    }

    cb_system_reader_font_verify();
    assert(!cb_system_reader_font_ready()&&!cb_system_reader_font_verifying()&&!released_reads);
    assert(!checked_glyph(0x8bfb,glyph));
    assert(cb_system_reader_font_check_file(internal,staged)&&!cb_system_reader_font_ready()&&!publish_count);

    stage_size--;
    unsigned before=released_reads;
    assert(!cb_system_reader_font_check_file(internal,staged)&&released_reads==before);
    stage_size++;
    cb_rec_pressed=true;
    assert(!cb_system_reader_font_check_file(internal,staged)&&released_reads==before);
    cb_rec_pressed=false;
    font_pack[CB_READER_SYSTEM_FONT_BYTES-1]^=1;
    assert(!cb_system_reader_font_check_file(internal,staged));
    installed_size=CB_READER_SYSTEM_FONT_BYTES;
    host_time+=5000;
    for(unsigned i=0;i<24&&(i==0||cb_system_reader_font_verifying());i++)cb_system_reader_font_verify();
    assert(!cb_system_reader_font_ready()&&!cb_system_reader_font_verifying()&&!publish_count);
    assert(!checked_glyph(0x8bfb,glyph));
    font_pack[CB_READER_SYSTEM_FONT_BYTES-1]^=1;

    host_time+=5000;
    cb_system_reader_font_verify();
    assert(cb_system_reader_font_verifying()&&!cb_system_reader_font_ready()&&!publish_count);
    before=released_reads;
    cb_rec_pressed=true;
    cb_system_reader_font_verify();
    cb_rec_pressed=false;
    foreground=true;
    cb_system_reader_font_verify();
    foreground=false;
    host_fs_contended=true;
    cb_system_reader_font_verify();
    host_fs_contended=false;
    assert(!host_fs_locked&&released_reads==before&&cb_system_reader_font_verifying());
    verify_until_ready();
    assert(publish_count==1);

    before=released_reads;
    for(uint32_t cp=0;cp<65536;cp++){
        assert(checked_glyph(cp,glyph));
        assert(!memcmp(glyph,raw_atlas+8+cp*112,sizeof(glyph)));
    }
    assert(released_reads>before&&released_reads-before<=512);
    assert(!checked_glyph(65536,glyph));

    /* A later failed block leaves the full asset untrusted until reverified. */
    const unsigned first_block=8+4*513;
    font_pack[first_block]^=0xff;
    assert(!checked_glyph('A',glyph)&&!cb_system_reader_font_ready());
    font_pack[first_block]^=0xff;
    verify_until_ready();
    assert(publish_count==2&&checked_glyph('A',glyph));
    assert(!memcmp(glyph,raw_atlas+8+'A'*112,sizeof(glyph)));

    free(raw_atlas);
    free(font_pack);
    puts("PASS V3 system font: verified internal asset without TF, exact 65536 glyphs, staged readback, interruption and corruption.");
    return 0;
}
