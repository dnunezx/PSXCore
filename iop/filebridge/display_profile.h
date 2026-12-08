/* Included by the bridge. All operations run on its serialized I/O worker
 * with the selected save volume locked. Each title has two alternating slots
 * so an interrupted update leaves a complete prior record available. */
#include "psxcore_display.h"
#include "psxcore_hash.h"
#include "psxcore_boot.h"

#define DISPLAY_PATH_BYTES (sizeof(save_root)+sizeof("/POPS/DISPLAY-")+66)

#define DISPLAY_RECORD_V1 UINT32_C(0x3144504e)
#define DISPLAY_RECORD_V2 UINT32_C(0x3244504e)
#define DISPLAY_RECORD_V3 UINT32_C(0x3344504e)
#define DISPLAY_RECORD_BEAM UINT32_C(0x3444504e)
typedef struct {
    uint32_t magic,generation;
    NpDisplaySettings settings;
    unsigned char checksum[32];
} DisplayRecord;
enum {
    DISPLAY_V1_PAYLOAD=offsetof(DisplayRecord,settings.width),
    DISPLAY_PAYLOAD=offsetof(DisplayRecord,checksum)
};
_Static_assert(DISPLAY_V1_PAYLOAD==24 && DISPLAY_PAYLOAD==28,"display profile layout");

static void display_profile_path(char path[DISPLAY_PATH_BYTES]) {
    const char *paths[4]={disc};
    unsigned count=1;
#if NP_CD_SWAP
    if(disc_set.count) {
        count=disc_set.count;
        for(unsigned i=0;i<count;++i)paths[i]=disc_set.entries[i].path;
    }
#endif
    /* Hash each canonical path, then sort the fixed-length digests.
     * This ignores which disc started and the ordering of the playlist. */
    unsigned char keys[4][32];
    for(unsigned i=0;i<count;++i) {
        NpSha256 hash;
        np_sha256_init(&hash);
        for(const unsigned char *p=(const unsigned char *)paths[i];*p;++p) {
            unsigned char byte=*p>='A' && *p<='Z'?*p+32:*p;
            np_sha256_update(&hash,&byte,1);
        }
        np_sha256_final(&hash,keys[i]);
    }
    for(unsigned i=1;i<count;++i) {
        unsigned char key[32];
        memcpy(key,keys[i],sizeof(key));
        unsigned j=i;
        while(j && memcmp(keys[j-1],key,sizeof(key))>0) {
            memcpy(keys[j],keys[j-1],sizeof(key));
            --j;
        }
        memcpy(keys[j],key,sizeof(key));
    }
    NpSha256 hash;
    unsigned char digest[32];
    np_sha256_init(&hash);
    np_sha256_update(&hash,disc_volume,sizeof(disc_volume));
    np_sha256_update(&hash,keys,count*sizeof(keys[0]));
    np_sha256_final(&hash,digest);

    strcpy(path,save_root);
    char *suffix=path+strlen(path);
    const char prefix[]="/POPS/DISPLAY-";
    memcpy(suffix,prefix,sizeof(prefix)-1);
    suffix+=sizeof(prefix)-1;
    const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<sizeof(digest);++i) {
        *suffix++=hex[digest[i]>>4];
        *suffix++=hex[digest[i]&15];
    }
    memcpy(suffix,".0",3);
}

/* A missing, truncated or invalid record is distinct from a read failure. */
static int read_display_record(const char *path,DisplayRecord *record) {
    iox_stat_t st;
    int result=iomanX_getstat(path,&st);
    if(result<0)return missing(result)?0:result;
    if(!FIO_S_ISREG(st.mode))return -EINVAL;
    unsigned char checksum[32];
    if(st.hisize || (st.size!=DISPLAY_V1_PAYLOAD+sizeof(checksum) &&
        st.size!=DISPLAY_PAYLOAD+sizeof(checksum)))return 0;

    int fd=iomanX_open(path,FIO_O_RDONLY,0);
    if(fd<0)return fd;
    int got=iomanX_read(fd,record,st.size);
    int closed=iomanX_close(fd);
    if(got!=(int)st.size || closed<0)return -EIO;

    unsigned payload=st.size-sizeof(checksum);
    unsigned char *stored=(unsigned char *)record+payload;
    np_boot_sha256(record,payload,checksum);
    if(memcmp(stored,checksum,sizeof(checksum)))return 0;

    switch(record->magic) {
    case DISPLAY_RECORD_V1:
        if(payload!=DISPLAY_V1_PAYLOAD)return 0;
        record->settings.width=0;
        break;
    case DISPLAY_RECORD_V2:
    case DISPLAY_RECORD_V3:
    case DISPLAY_RECORD_BEAM:
        if(payload!=DISPLAY_PAYLOAD)return 0;
        break;
    default:
        return 0;
    }
    if(record->magic==DISPLAY_RECORD_V1 || record->magic==DISPLAY_RECORD_V2) {
        if(record->settings.scanlines>1)return 0;
        if(record->settings.scanlines)record->settings.scanlines=NP_SCANLINES_MEDIUM;
    }
    if(record->magic==DISPLAY_RECORD_V3 && record->settings.scanlines>NP_SCANLINES_STRONG)return 0;
    return np_display_settings_valid(&record->settings);
}

static int display_profile(unsigned command,const void *arg,unsigned arglen,void *buffer,unsigned size) {
    if(command==NP_FILE_CTL_DISPLAY_LOAD) {
        if(arglen || !buffer || size!=sizeof(NpDisplaySettings))return -EINVAL;
    }else if(!arg || arglen!=sizeof(NpDisplaySettings) || size ||
            !np_display_settings_valid(arg))return -EINVAL;

    int result=enter();
    if(result)return result;

    char path[DISPLAY_PATH_BYTES];
    display_profile_path(path);
    char *slot=path+strlen(path)-1;
    DisplayRecord current[2];
    int first=read_display_record(path,&current[0]);
    *slot='1';
    int second=read_display_record(path,&current[1]);
    if(first<0 || second<0)return leave(first<0?first:second);

    unsigned newest=0;
    if(second) {
        uint32_t difference=first?current[1].generation-current[0].generation:1;
        newest=difference!=0 && difference<UINT32_C(0x80000000);
    }
    int found=first || second;
    if(command==NP_FILE_CTL_DISPLAY_LOAD) {
        NpDisplaySettings settings=found?current[newest].settings:(NpDisplaySettings){0};
        memcpy(buffer,&settings,sizeof(settings));
        return leave(found?NP_DISPLAY_RESTORED:NP_DISPLAY_READY);
    }

    if(writers)return leave(-EBUSY);
    if(save_failed || !bindings[1].drive->flush)return leave(-EIO);
    if(found && !memcmp(arg,&current[newest].settings,sizeof(NpDisplaySettings)))return leave(0);

    *slot=found && !newest?'1':'0';
    const NpDisplaySettings *settings=arg;
    uint32_t magic=settings->scanlines==NP_SCANLINES_BEAM?DISPLAY_RECORD_BEAM:DISPLAY_RECORD_V3;
    DisplayRecord next={.magic=magic,.generation=found?current[newest].generation+1:1,
        .settings=*settings};
    np_boot_sha256(&next,DISPLAY_PAYLOAD,next.checksum);
    int fd=iomanX_open(path,FIO_O_WRONLY|FIO_O_CREAT|FIO_O_TRUNC,0666);
    if(fd<0)return leave(fd);
    int wrote=iomanX_write(fd,&next,sizeof(next));
    int closed=iomanX_close(fd);
    if(wrote!=sizeof(next) || closed<0)return leave(-EIO);
    DisplayRecord check;
    if(read_display_record(path,&check)!=1 || memcmp(&next,&check,sizeof(next)))return leave(-EIO);
    return leave(flush());
}
