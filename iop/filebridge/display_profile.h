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
#define DISPLAY_RECORD_FIT UINT32_C(0x3544504e)
#define DISPLAY_RECORD_INHERIT UINT32_C(0x4944504e)
typedef struct {
    uint32_t magic,generation;
    NpDisplaySettings settings;
    unsigned char checksum[32];
} DisplayRecord;
enum {
    DISPLAY_V1_PAYLOAD=offsetof(DisplayRecord,settings.width),
    DISPLAY_V3_PAYLOAD=offsetof(DisplayRecord,settings.trim),
    DISPLAY_PAYLOAD=offsetof(DisplayRecord,checksum)
};
_Static_assert(DISPLAY_V1_PAYLOAD==24 && DISPLAY_V3_PAYLOAD==28 && DISPLAY_PAYLOAD==32,"display profile layout");

static void display_library_path(char path[DISPLAY_PATH_BYTES]) {
    strcpy(path,save_root);
    strcat(path,"/POPS/DISPLAY-DEFAULT.0");
}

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
    unsigned char checksum[32],encoded[sizeof(*record)];
    if(st.hisize || (st.size!=DISPLAY_V1_PAYLOAD+sizeof(checksum) &&
        st.size!=DISPLAY_V3_PAYLOAD+sizeof(checksum) &&
        st.size!=DISPLAY_PAYLOAD+sizeof(checksum)))return 0;

    int fd=iomanX_open(path,FIO_O_RDONLY,0);
    if(fd<0)return fd;
    int got=iomanX_read(fd,encoded,st.size);
    int closed=iomanX_close(fd);
    if(got!=(int)st.size || closed<0)return -EIO;

    unsigned payload=st.size-sizeof(checksum);
    np_boot_sha256(encoded,payload,checksum);
    if(memcmp(encoded+payload,checksum,sizeof(checksum)))return 0;

    memset(record,0,sizeof(*record));
    memcpy(record,encoded,payload);
    switch(record->magic) {
    case DISPLAY_RECORD_V1:
        if(payload!=DISPLAY_V1_PAYLOAD)return 0;
        break;
    case DISPLAY_RECORD_V2:
    case DISPLAY_RECORD_V3:
    case DISPLAY_RECORD_BEAM:
        if(payload!=DISPLAY_V3_PAYLOAD)return 0;
        break;
    case DISPLAY_RECORD_FIT:
    case DISPLAY_RECORD_INHERIT:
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

/* Read the newest complete record and leave the path pointing to the slot
 * that can be replaced while retaining that record. */
static int latest_display_record(char *path,DisplayRecord *record) {
    char *slot=path+strlen(path)-1;
    DisplayRecord current[2];
    int first=read_display_record(path,&current[0]);
    *slot='1';
    int second=read_display_record(path,&current[1]);
    if(first<0 || second<0)return first<0?first:second;

    unsigned newest=0;
    if(second) {
        uint32_t difference=first?current[1].generation-current[0].generation:1;
        newest=difference!=0 && difference<UINT32_C(0x80000000);
    }
    *slot=first && !newest?'1':'0';
    if(!first && !second)return 0;
    *record=current[newest];
    return 1;
}

static int write_display_record(char *path,const NpDisplaySettings *settings,int inherit) {
    if(writers)return -EBUSY;
    if(save_failed || !bindings[1].drive->flush)return -EIO;

    DisplayRecord current;
    int found=latest_display_record(path,&current);
    if(found<0)return found;
    if(!found && inherit)return 0;
    if(found && (current.magic==DISPLAY_RECORD_INHERIT)==inherit &&
       !memcmp(settings,&current.settings,sizeof(*settings)))return flush();

    static const uint8_t no_trim[NP_TRIM_COUNT];
    uint32_t magic=settings->scanlines==NP_SCANLINES_BEAM?DISPLAY_RECORD_BEAM:DISPLAY_RECORD_V3;
    unsigned payload=DISPLAY_V3_PAYLOAD;
    if(inherit || memcmp(settings->trim,no_trim,sizeof(no_trim))) {
        magic=inherit?DISPLAY_RECORD_INHERIT:DISPLAY_RECORD_FIT;
        payload=DISPLAY_PAYLOAD;
    }
    DisplayRecord next={.magic=magic,.generation=found?current.generation+1:1,.settings=*settings};
    unsigned char encoded[sizeof(next)];
    memcpy(encoded,&next,payload);
    np_boot_sha256(encoded,payload,encoded+payload);
    int bytes=(int)(payload+sizeof(next.checksum));
    int fd=iomanX_open(path,FIO_O_WRONLY|FIO_O_CREAT|FIO_O_TRUNC,0666);
    if(fd<0)return fd;
    int wrote=iomanX_write(fd,encoded,bytes);
    int closed=iomanX_close(fd);
    if(wrote!=bytes || closed<0)return -EIO;
    DisplayRecord check;
    if(read_display_record(path,&check)!=1 || memcmp(&next,&check,DISPLAY_PAYLOAD))return -EIO;
    return flush();
}

static int load_display_profile(NpDisplayProfile *profile) {
    char path[DISPLAY_PATH_BYTES];
    DisplayRecord record;
    display_library_path(path);
    int library=latest_display_record(path,&record);
    if(library<0)return library;
    NpDisplayProfile loaded={0};
    if(library) {
        loaded.library_preset=np_display_get_preset(&record.settings);
        if(loaded.library_preset==NP_DISPLAY_CUSTOM || record.magic==DISPLAY_RECORD_INHERIT)return -EINVAL;
        np_display_set_preset(&loaded.settings,loaded.library_preset);
    }
    display_profile_path(path);
    int game=latest_display_record(path,&record);
    if(game<0)return game;
    if(game && record.magic!=DISPLAY_RECORD_INHERIT)loaded.settings=record.settings;
    *profile=loaded;
    return game || library?NP_DISPLAY_RESTORED:NP_DISPLAY_READY;
}

static int display_profile(unsigned command,const void *arg,unsigned arglen,void *buffer,unsigned size) {
    NpDisplaySettings settings={0};
    switch(command) {
    case NP_FILE_CTL_DISPLAY_LOAD:
        if(arglen || !buffer || size!=sizeof(NpDisplayProfile))return -EINVAL;
        break;
    case NP_FILE_CTL_DISPLAY_SAVE:
        if(!arg || arglen!=sizeof(settings) || size)return -EINVAL;
        memcpy(&settings,arg,sizeof(settings));
        if(!np_display_settings_valid(&settings))return -EINVAL;
        break;
    case NP_FILE_CTL_DISPLAY_SAVE_LIBRARY: {
        uint32_t preset;
        if(!arg || arglen!=sizeof(preset) || size)return -EINVAL;
        memcpy(&preset,arg,sizeof(preset));
        if(preset>=NP_DISPLAY_CUSTOM)return -EINVAL;
        np_display_set_preset(&settings,preset);
        break;
    }
    case NP_FILE_CTL_DISPLAY_USE_LIBRARY:
        if(arglen || size)return -EINVAL;
        break;
    default:
        return -EINVAL;
    }

    int result=enter();
    if(result)return result;
    if(command==NP_FILE_CTL_DISPLAY_LOAD)return leave(load_display_profile(buffer));
    char path[DISPLAY_PATH_BYTES];
    if(command==NP_FILE_CTL_DISPLAY_SAVE_LIBRARY)display_library_path(path);
    else display_profile_path(path);
    return leave(write_display_record(path,&settings,command==NP_FILE_CTL_DISPLAY_USE_LIBRARY));
}
