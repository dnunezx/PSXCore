/* Original PSXCore direct-file validation and routing. No filesystem writes. */
#include "psxcore_file.h"
#include "psxcore_cue.h"
#include "psxcore_boot.h"
#include <limits.h>
#include <string.h>

int np_file_volume_id_present(const unsigned char id[16]) {
    unsigned any=0;for(unsigned i=0;i<16;++i)any|=id[i];return any!=0;
}
static int hex_digit(unsigned char c) {
    if(c>='0' && c<='9')return c-'0';
    if(c>='a' && c<='f')return c-'a'+10;
    if(c>='A' && c<='F')return c-'A'+10;
    return -1;
}
int np_file_volume_id_parse(const char *hex,unsigned char out[16]) {
    unsigned char id[16]={0};memset(out,0,16);
    if(!hex)return 0;
    for(unsigned i=0;i<16;++i) {
        int hi=hex_digit((unsigned char)hex[i*2]);if(hi<0)return 0;
        int lo=hex_digit((unsigned char)hex[i*2+1]);if(lo<0)return 0;
        id[i]=(unsigned char)(hi*16+lo);
    }
    if(hex[32] || !np_file_volume_id_present(id))return 0;
    memcpy(out,id,16);return 1;
}
void np_file_volume_id_text(const unsigned char id[16],char out[33]) {
    static const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<16;++i){out[i*2]=hex[id[i]>>4];out[i*2+1]=hex[id[i]&15];}out[32]=0;
}
void np_file_volume_marker_init(NpFileVolumeMarker *m,const unsigned char id[16]) {
    unsigned char copy[16];memcpy(copy,id,16);
    memset(m,0,sizeof(*m));m->magic=NP_FILE_VOLUME_MAGIC;m->version=1;
    memcpy(m->id,copy,16);np_boot_sha256(m,24,m->sha256);
}
const char *np_file_volume_marker_check(const void *bytes,size_t size,unsigned char id[16]) {
    NpFileVolumeMarker m;unsigned char hash[32];
    if(!bytes || size!=sizeof(m)){memset(id,0,16);return "file-volume-marker-size";}
    memcpy(&m,bytes,sizeof(m));memset(id,0,16);unsigned extra=0;
    for(unsigned i=0;i<sizeof(m.reserved);++i)extra|=m.reserved[i];
    if(m.magic!=NP_FILE_VOLUME_MAGIC || m.version!=1 || extra || !np_file_volume_id_present(m.id))return "file-volume-marker-format";
    np_boot_sha256(&m,24,hash);if(memcmp(hash,m.sha256,32))return "file-volume-marker-hash";
    memcpy(id,m.id,16);return NULL;
}
const char *np_file_backend_driver(uint32_t backend) {
    switch(backend) {
    case NP_FILE_BACKEND_ATA:return "ata";
    case NP_FILE_BACKEND_USB:return "usb";
    case NP_FILE_BACKEND_MX4SIO:return "mx4sio";
    case NP_FILE_BACKEND_MMCE:return "mmce";
    default:return NULL;
    }
}
const char *np_file_mmce_root(uint32_t device) {
    static const char *const roots[]={"mmce0:","mmce1:"};
    return device<sizeof(roots)/sizeof(roots[0])?roots[device]:NULL;
}
const char *np_file_endpoint_check(const NpFileEndpoint *e,int saves) {
    if(!e || !np_file_backend_driver(e->backend))return "file-endpoint-backend";
    if(e->reserved || (e->required&~NP_FILE_CAP_ALL))return "file-endpoint-reserved";
    if((e->backend==NP_FILE_BACKEND_ATA && e->device) ||
       (e->backend!=NP_FILE_BACKEND_ATA && e->device>1))return "file-endpoint-device";
    int read_only_mmce=e->backend==NP_FILE_BACKEND_MMCE && e->required==NP_FILE_DISC_CAPS;
    uint32_t needed=saves && !read_only_mmce?NP_FILE_SAVE_CAPS:NP_FILE_DISC_CAPS;
    if((e->required&needed)!=needed)return "file-endpoint-capabilities";
    return NULL;
}
int np_file_path_valid(const char *p,size_t capacity,int directory) {
    if(!p || !capacity)return 0;
    size_t length=0;
    while(length<capacity && p[length])++length;
    if(length==capacity || length<2 || p[0]!='/')return 0;
    const char *part=p+1;
    for(const unsigned char *s=(const unsigned char *)part;;++s) {
        if(!*s || *s=='/') {
            size_t n=(const char *)s-part;
            if(!n || (n==1&&part[0]=='.') || (n==2&&part[0]=='.'&&part[1]=='.'))return 0;
            if(!*s)break;
            part=(const char *)s+1;
        } else if(*s<32 || *s==127 || *s==':' || *s=='\\' || *s=='*' || *s=='?' || *s=='"' || *s=='<' || *s=='>' || *s=='|')return 0;
    }
    return directory || np_vcd_filename(p);
}
int np_file_image_path_valid(const char *path,size_t capacity) {
    return np_file_path_valid(path,capacity,1) &&
        (np_vcd_filename(path) || np_cue_filename(path));
}
static unsigned char lower(unsigned char c) {return c>='A' && c<='Z'?c+32:c;}
static int same_path(const char *a,const char *b) {
    while(*a && lower(*a)==lower(*b)){++a;++b;}
    return lower(*a)==lower(*b);
}
int np_file_card_path_valid(const char *p) {
    if(!np_file_path_valid(p,NP_FILE_PATH_BYTES,1))return 0;
    if(strlen(p)>NP_FILE_PATH_BYTES-6)return 0; /* Reserve .prev/.bak suffixes. */
    if(same_path(p,NP_FILE_CARD0) || same_path(p,NP_FILE_CARD1))return 1;
    const char prefix[]="/POPS/CARDS/";
    for(unsigned i=0;i<sizeof(prefix)-1;++i)if(lower(p[i])!=lower(prefix[i]))return 0;
    size_t n=strlen(p);
    return n>sizeof(prefix)+3 && same_path(p+n-4,".vmc");
}
int np_file_card_pair_valid(const char cards[2][NP_FILE_PATH_BYTES]) {
    return cards && np_file_card_path_valid(cards[0]) && np_file_card_path_valid(cards[1]) && !same_path(cards[0],cards[1]);
}
#ifndef NP_FILE_IO_ONLY
void np_file_launch_init(NpFileLaunchRequest *r) {
    if(!r)return;
    memset(r,0,sizeof(*r));r->magic=NP_FILE_MAGIC;r->version=NP_FILE_VERSION;r->size=sizeof(*r);
    r->runtime=NP_RUNTIME_KNOWN;r->environment=NP_ENV_PS2;r->options.diagnostics=1;
    memcpy(r->runtime_root,"/POPS",6);
    strcpy(r->cards[0],NP_FILE_CARD0);strcpy(r->cards[1],NP_FILE_CARD1);
    r->disc=(NpFileEndpoint){NP_FILE_BACKEND_ATA,0,NP_FILE_DISC_CAPS,0};
    r->saves=(NpFileEndpoint){NP_FILE_BACKEND_ATA,0,NP_FILE_SAVE_CAPS,0};
}
const char *np_file_launch_native(const NpFileLaunchRequest *f,NpLaunchRequest *r) {
    if(!f || !r)return "file-launch-output";
    np_launch_init(r);r->runtime=f->runtime;r->environment=f->environment;r->options=f->options;
    memcpy(r->disc_partition,"hdd0:PP.FILE",12);
    memcpy(r->serial,f->serial,sizeof(r->serial));
    memcpy(r->disc_sha256,f->disc_sha256,32);memcpy(r->header_sha1,f->header_sha1,20);
    return np_launch_check(r,sizeof(*r),NULL);
}
const char *np_file_launch_check(const void *bytes,size_t size,NpCompatResult *resolved) {
    NpFileLaunchRequest r;NpLaunchRequest native;
    if(resolved)memset(resolved,0,sizeof(*resolved));
    if(!bytes || size!=sizeof(r))return "file-launch-size";
    memcpy(&r,bytes,sizeof(r));
    if(r.magic!=NP_FILE_MAGIC || r.version!=NP_FILE_VERSION || r.size!=sizeof(r))return "file-launch-version";
    if(r.reserved)return "file-launch-reserved";
    const char *error=np_file_endpoint_check(&r.disc,0);
    if(!error)error=np_file_endpoint_check(&r.saves,1);
    if(error)return error;
    if(!np_file_image_path_valid(r.disc_path,sizeof(r.disc_path)) ||
       !np_file_path_valid(r.runtime_root,sizeof(r.runtime_root),1))return "file-launch-path";
    if(!np_file_card_pair_valid(r.cards))return "file-launch-card-paths";
    if(!memchr(r.serial,0,sizeof(r.serial)))return "file-launch-serial";
    if(r.image_bytes>INT32_MAX || r.image_bytes<NP_VCD_DATA_OFFSET+NP_VCD_SECTOR_BYTES ||
       (r.image_bytes-NP_VCD_DATA_OFFSET)%NP_VCD_SECTOR_BYTES)return "file-launch-image-size";
    int disc=np_file_volume_id_present(r.disc_volume),saves=np_file_volume_id_present(r.save_volume);
    int split=r.disc.backend!=r.saves.backend || r.disc.device!=r.saves.device;
    if(disc!=saves || (split && (!disc || !memcmp(r.disc_volume,r.save_volume,16))))return "file-launch-volume-identities";
    error=np_file_launch_native(&r,&native);
    return error?error:np_launch_check(&native,sizeof(native),resolved);
}
#endif
const char *np_file_route(unsigned unit,const char *name,const char *disc,const char cards[2][NP_FILE_PATH_BYTES],char *out,size_t capacity) {
    if(out&&capacity)out[0]=0;
    if(!out || !capacity || !name || !disc || !cards)return "file-route-input";
    const char *selected;const char *suffix="";
    if(unit==0 && !strcmp(name,"/disc/disc0")) {
        if(!np_file_image_path_valid(disc,NP_FILE_PATH_BYTES))return "file-route-disc";
        selected=disc;
    } else {
        if(unit!=1 || !np_file_card_pair_valid(cards))return "file-route-path";
        if(!strcmp(name,"/ps1emu/card0"))selected=cards[0];
        else if(!strcmp(name,"/ps1emu/card1"))selected=cards[1];
        else if(!strcmp(name,"/ps1emu/card0.bak")){selected=cards[0];suffix=".bak";}
        else if(!strcmp(name,"/ps1emu/card1.bak")){selected=cards[1];suffix=".bak";}
        else return "file-route-path";
    }
    size_t n=strlen(selected),extra=strlen(suffix);
    if(n+extra>=capacity)return "file-route-size";
    memcpy(out,selected,n);memcpy(out+n,suffix,extra+1);return NULL;
}
int np_file_card_header_valid(const unsigned char *p,size_t size) {
    if(!p || size<128 || p[0]!='M' || p[1]!='C')return 0;
    unsigned char checksum=0;for(unsigned i=0;i<127;++i)checksum^=p[i];
    return checksum==p[127];
}
const char *np_file_read_span(uint64_t size,uint32_t lba,uint32_t count,uint32_t *offset,uint32_t *length,uint32_t *alignment) {
    if(!offset || !length || !alignment)return "file-read-output";
    *offset=*length=*alignment=0;
    if(!count || count>16 || size>INT32_MAX)return "file-read-count";
    uint64_t start=NP_VCD_DATA_OFFSET+(uint64_t)lba*NP_VCD_SECTOR_BYTES;
    uint64_t total=(uint64_t)count*NP_VCD_SECTOR_BYTES;
    if(start>size || total>size-start)return "file-read-bounds";
    *alignment=(uint32_t)start&511;*offset=(uint32_t)start-*alignment;
    total+=*alignment;
    uint64_t padded=total+512-(total&511);
    *length=(uint32_t)(padded<=size-*offset?padded:total);
    return NULL;
}
