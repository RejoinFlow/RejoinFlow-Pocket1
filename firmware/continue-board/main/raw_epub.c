/* Constrained, read-only EPUB text extraction. Archive names are looked up in
 * the central directory, never extracted as filesystem paths. */
#include "raw_epub.h"
#include "miniz.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>

typedef struct { const unsigned char *record; unsigned len; } member_t;
typedef struct {void *ctx;cb_epub_read_t read;size_t size;unsigned count;member_t *members;} zip_t;
static unsigned u16(const unsigned char *p){return p[0]|p[1]<<8;}
static uint32_t u32(const unsigned char *p){return u16(p)|((uint32_t)u16(p+2)<<16);}
static member_t *find(zip_t *z,const char *s){
    size_t n=strlen(s);
    for(unsigned i=0;i<z->count;i++)if(z->members[i].len==n&&!memcmp(z->members[i].record+46,s,n))return z->members+i;
    return NULL;
}
static char *content(zip_t *z,member_t *m,size_t *length){
    if(!m)return NULL;
    const unsigned char *p=m->record;unsigned method=u16(p+10),raw=u32(p+24),packed=u32(p+20);
    size_t pos=u32(p+42);unsigned char header[30];
    if(!raw||raw>1024*1024||!packed||packed>1024*1024||pos>z->size||z->size-pos<30||
        !z->read(z->ctx,pos,header,sizeof(header))||u32(header)!=0x04034b50||u16(header+8)!=method||
        u16(header+6)!=u16(p+8)||u16(header+26)!=m->len)return NULL;
    pos+=30u+u16(header+26)+u16(header+28);
    if(pos>z->size||packed>z->size-pos)return NULL;
    char *out=malloc(raw+1);if(!out)return NULL;
    bool ok=false;
    if(method==0&&raw==packed)ok=z->read(z->ctx,pos,out,raw);
    else if(method==8){
        unsigned char *input=malloc(packed);tinfl_decompressor *decoder=malloc(sizeof(*decoder));
        if(input&&decoder&&z->read(z->ctx,pos,input,packed)){
            size_t consumed=packed,produced=raw;tinfl_init(decoder);
            ok=tinfl_decompress(decoder,input,&consumed,(unsigned char *)out,(unsigned char *)out,&produced,TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF)==TINFL_STATUS_DONE&&consumed==packed&&produced==raw;
        }
        free(input);free(decoder);
    }
    if(!ok||mz_crc32(0,(unsigned char *)out,raw)!=u32(p+16)||memchr(out,0,raw)){free(out);return NULL;}
    *length=raw;out[raw]=0;return out;
}
static bool wordchar(char c){return isalnum((unsigned char)c)||c=='-'||c=='_'||c==':'||c=='.';}
/* Locate quoted attributes without matching values or partial names; NULL tests presence. */
static bool attr(const char *p,const char *end,const char *key,char *out,size_t cap){
    while(p<end&&wordchar(*p))p++;
    while(p<end){
        while(p<end&&isspace((unsigned char)*p))p++;
        const char *k=p;while(p<end&&wordchar(*p))p++;
        size_t n=(size_t)(p-k);if(!n)return false;
        while(p<end&&isspace((unsigned char)*p))p++;
        if(p>=end||*p++!='=')return false;
        while(p<end&&isspace((unsigned char)*p))p++;
        if(p>=end||(*p!='"'&&*p!='\''))return false;
        char quote=*p++;const char *v=p;
        while(p<end&&*p!=quote)p++;
        if(p>=end)return false;
        if(n==strlen(key)&&!memcmp(k,key,n)){
            if(!out)return true;
            size_t bytes=(size_t)(p-v);
            if(bytes>=cap||!bytes)return false;
            memcpy(out,v,bytes);out[bytes]=0;return true;
        }
        p++;
    }
    return false;
}
static const char *tag(const char *p,const char *key){
    size_t n=strlen(key);
    while((p=strchr(p,'<'))){p++;
        if(!strncmp(p,"!--",3)||!strncmp(p,"![CDATA[",8)){
            const char *end=strstr(p,p[1]=='-'?"-->":"]]>");if(!end)return NULL;p=end+3;continue;
        }
        if(!strncmp(p,key,n)&&(isspace((unsigned char)p[n])||p[n]=='/'||p[n]=='>'))return p;
    }
    return NULL;
}
static bool safe_path(const char *p){
    if(!*p||*p=='/'||strchr(p,':')||strchr(p,'\\')||strchr(p,'?')||strchr(p,'#'))return false;
    for(const char *q=p;*q;){size_t n=strcspn(q,"/");if(!n||(n==2&&q[0]=='.'&&q[1]=='.'))return false;q+=n;if(*q)q++;}
    return true;
}
static int encoded_char(char *out,unsigned cp){
    if(!cp||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return 0;
    if(cp<128){*out=(char)cp;return 1;}
    if(cp<2048){out[0]=(char)(192|(cp>>6));out[1]=(char)(128|(cp&63));return 2;}
    unsigned n=cp<65536?3:4;for(unsigned i=n-1;i;i--){out[i]=(char)(128|(cp&63));cp>>=6;}
    out[0]=(char)((n==3?224:240)|cp);return (int)n;
}
static size_t plaintext(char *s){
    char *p=s,*out=s;bool skip=false;
    while(*p){
        if(*p=='<'){
            if(!strncmp(p,"<!--",4)){char *end=strstr(p+4,"-->");if(!end)return 0;p=end+3;continue;}
            char *end=strchr(p+1,'>');if(!end)return 0;
            char *name=p+1;bool close=*name=='/';if(close)name++;
            char *q=name;while(q<end&&wordchar(*q))q++;
            size_t n=(size_t)(q-name);
            if((n==6&&!memcmp(name,"script",6))||(n==5&&!memcmp(name,"style",5))||(n==4&&!memcmp(name,"head",4)))skip=!close;
            if(!skip&&((n==1&&*name=='p')||(n==2&&(!memcmp(name,"br",2)||!memcmp(name,"li",2)||*name=='h'))||(n==3&&!memcmp(name,"div",3)))){
                if(out>s&&out[-1]!='\n')*out++='\n';
            }
            p=end+1;continue;
        }
        if(skip){p++;continue;}
        if(*p=='&'){
            struct {const char *from;char to;} fixed[]={{"&amp;",'&'},{"&lt;",'<'},{"&gt;",'>'},{"&apos;",'\''},{"&quot;",'"'},{"&nbsp;",' '}};
            bool matched=false;
            for(unsigned i=0;i<sizeof(fixed)/sizeof(*fixed);i++){size_t n=strlen(fixed[i].from);if(!strncmp(p,fixed[i].from,n)){*out++=fixed[i].to;p+=n;matched=true;break;}}
            if(matched)continue;
            if(p[1]=='#'){char *end;bool hex=p[2]=='x'||p[2]=='X';unsigned long cp=strtoul(p+(hex?3:2),&end,hex?16:10);
                if(*end==';'&&end>p+(hex?3:2)&&cp<=0x10ffff){int n=encoded_char(out,(unsigned)cp);if(n){out+=n;p=end+1;continue;}}}
        }
        *out++=*p++;
    }
    while(out>s&&isspace((unsigned char)out[-1]))out--;
    *out=0;return (size_t)(out-s);
}
static bool author_role(const char *metadata,const char *limit,const char *creator,const char *end){
    char role[24],reference[82]="#",target[82],property[12];
    const char *role_key=attr(creator,end,"opf:role",NULL,0)?"opf:role":"role";
    if(attr(creator,end,role_key,NULL,0)&&
       (!attr(creator,end,role_key,role,sizeof(role))||(strcmp(role,"aut")&&strcmp(role,"author"))))return false;
    if(attr(creator,end,"id",reference+1,sizeof(reference)-1)){
        const char *meta=metadata;
        while((meta=tag(meta,"meta"))&&meta<limit){
            end=strchr(meta,'>');if(!end||end>=limit)break;
            const bool match=attr(meta,end,"refines",target,sizeof(target))&&!strcmp(target,reference)&&
                attr(meta,end,"property",property,sizeof(property))&&!strcmp(property,"role");
            meta=end+1;
            if(match){
                while(meta<limit&&isspace((unsigned char)*meta))meta++;
                const char *value_end=strchr(meta,'<');if(!value_end||value_end>=limit)return false;
                while(value_end>meta&&isspace((unsigned char)value_end[-1]))value_end--;
                size_t n=(size_t)(value_end-meta);
                return (n==3&&!memcmp(meta,"aut",3))||(n==6&&!memcmp(meta,"author",6));
            }
        }
    }else if(attr(creator,end,"id",NULL,0)){
        return false;
    }
    return true;
}
static void declared_author(const char *opf,char out[CB_EPUB_AUTHOR_BYTES]){
    const char *metadata=tag(opf,"metadata"),*head=metadata?strchr(metadata,'>'):NULL;
    const char *limit=head?tag(head+1,"/metadata"):NULL;
    if(!limit||(size_t)(limit-head)>128*1024)return;
    char ns[48];
    if(!attr(metadata,head,"xmlns:dc",NULL,0)){
        metadata=tag(opf,"package");
        if(!metadata)return;
    }
    const char *namespace_end=strchr(metadata,'>');
    if(!namespace_end||!attr(metadata,namespace_end,"xmlns:dc",ns,sizeof(ns))||
       strcmp(ns,"http://purl.org/dc/elements/1.1/"))return;
    const char *creator=head+1;
    for(unsigned i=0;i<32&&(creator=tag(creator,"dc:creator"))&&creator<limit;i++){
        const char *end=strchr(creator,'>');if(!end||end>=limit)break;
        const char *body=end+1,*close=strchr(body,'<');
        const bool own_ns=attr(creator,end,"xmlns:dc",NULL,0);
        if(close&&close<limit&&!strncmp(close,"</dc:creator>",13)&&
           (!own_ns||(attr(creator,end,"xmlns:dc",ns,sizeof(ns))&&!strcmp(ns,"http://purl.org/dc/elements/1.1/")))&&
           author_role(head+1,limit,creator,end)){
            const size_t n=(size_t)(close-body);
            if(n&&n<CB_EPUB_AUTHOR_BYTES){
                memcpy(out,body,n);out[n]=0;plaintext(out);
                char *write=out;bool space=false;
                for(const unsigned char *p=(const unsigned char *)out;*p;p++){
                    if(isspace(*p)){space=write>out;continue;}
                    if(*p<32||*p==127){write=out;break;}
                    if(space)*write++=' ';
                    *write++=(char)*p;space=false;
                }
                *write=0;
                if(write!=out)return;
            }
        }
        creator=body;
    }
}
const char *cb_raw_epub(size_t bytes,void *context,cb_epub_read_t read_at,cb_epub_chapter_t chapter,
                        char author[CB_EPUB_AUTHOR_BYTES]){
    if(author)author[0]=0;
    zip_t z={.ctx=context,.read=read_at,.size=bytes};
    size_t tail=bytes<65557?bytes:65557,n,body=0;unsigned count=0;const char *error="epub_invalid";
    unsigned char *end=malloc(tail),*dir=NULL;
    char *container=NULL,*opf=NULL,*html=NULL;
    /* These fields outlive the chapter callback, which itself renders and
       compresses pages. Keep the parser's path workspace off the task stack. */
    struct {char path[384],id[128],other[128],type[96],href[384];} *paths=NULL;
    if(tail<22||!end||!read_at(context,bytes-tail,end,tail))goto done;
    size_t e=tail-22;
    while(u32(end+e)!=0x06054b50||u16(end+e+20)!=tail-e-22){if(!e)goto done;e--;}
    unsigned entries=u16(end+e+10);size_t len=u32(end+e+12),offset=u32(end+e+16);
    if(!entries||entries>2000||!len||len>512*1024||offset>bytes||len>bytes-offset||u32(end+e+4)||u16(end+e+8)!=entries)goto done;
    dir=malloc(len);z.members=calloc(entries,sizeof(*z.members));if(!dir||!z.members||!read_at(context,offset,dir,len))goto done;
    for(size_t at=0;z.count<entries;z.count++){
        if(at>len||len-at<46||u32(dir+at)!=0x02014b50)goto done;
        const unsigned char *record=dir+at;unsigned name=u16(record+28);
        size_t size=46u+name+u16(record+30)+u16(record+32);
        if(!name||size>len-at||(u16(record+8)&1)||memchr(record+46,0,name)||u32(record+24)>64*1024*1024-body)goto done;
        for(unsigned i=0;i<z.count;i++)if(z.members[i].len==name&&!memcmp(z.members[i].record+46,record+46,name))goto done;
        body+=u32(record+24);z.members[z.count]=(member_t){record,name};at+=size;
    }
    if(find(&z,"META-INF/encryption.xml")){error="epub_encrypted";goto done;}
    container=content(&z,find(&z,"META-INF/container.xml"),&n);
    if(!container||strstr(container,"<!ENTITY")||strstr(container,"<!DOCTYPE"))goto done;
    paths=malloc(sizeof(*paths));if(!paths)goto done;
    const char *root=tag(container,"rootfile"),*limit=root?strchr(root,'>'):NULL;
    if(!limit||!attr(root,limit,"full-path",paths->path,sizeof(paths->path))||!safe_path(paths->path))goto done;
    opf=content(&z,find(&z,paths->path),&n);if(!opf||strstr(opf,"<!ENTITY")||strstr(opf,"<!DOCTYPE"))goto done;
    if(author)declared_author(opf,author);
    if(!chapter){error=NULL;goto done;}
    char *slash=strrchr(paths->path,'/');size_t base=slash?(size_t)(slash-paths->path)+1:0;
    const char *ref=opf;
    while((ref=tag(ref,"itemref"))){
        const char *stop=strchr(ref,'>');if(!stop||!attr(ref,stop,"idref",paths->id,sizeof(paths->id)))goto done;
        const char *item=opf;bool found=false;
        while((item=tag(item,"item"))){limit=strchr(item,'>');if(!limit)goto done;
            if(attr(item,limit,"id",paths->other,sizeof(paths->other))&&!strcmp(paths->other,paths->id)){found=true;break;}item=limit+1;}
        if(!found||!attr(item,limit,"media-type",paths->type,sizeof(paths->type)))goto done;
        ref=stop+1;if(strcmp(paths->type,"application/xhtml+xml")&&strcmp(paths->type,"text/html"))continue;
        if(!attr(item,limit,"href",paths->href,sizeof(paths->href))||!safe_path(paths->href)||base+strlen(paths->href)>=sizeof(paths->path))goto done;
        strcpy(paths->path+base,paths->href);html=content(&z,find(&z,paths->path),&n);
        if(!html||strstr(html,"<!ENTITY"))goto done;
        size_t size=plaintext(html);if(size){count++;if(!chapter(context,html,size)){error="chapter_import_failed";goto done;}}
        free(html);html=NULL;
    }
    if(count)error=NULL;
done:
    free(paths);free(html);free(opf);free(container);free(dir);free(z.members);free(end);return error;
}
