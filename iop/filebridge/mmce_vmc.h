/* Included by the file bridge. All operations run on its serialized worker. */
#ifndef NP_FILEBRIDGE_MMCE_VMC_H
#define NP_FILEBRIDGE_MMCE_VMC_H

enum { MMCE_VMC_PATH_BYTES = NP_FILE_PATH_BYTES + 16 };
enum { MMCE_VMC_MAGIC = 0x31434d56 }; /* VMC1 */

typedef struct {
    uint32_t magic, generation;
    unsigned char card_hash[32], record_hash[32];
} MmceVmcRecord;
_Static_assert(sizeof(MmceVmcRecord)==72,"MMCE VMC record layout");

static struct {
    uint32_t generation;
    unsigned copy;
} mmce_cards[2];

static struct {
    int card, ready;
    unsigned copy, bytes;
    NpSha256 hash;
    MmceVmcRecord record;
} mmce_pending={.card=-1};

static int mmce_vmc_access, mmce_vmc_writable;

static unsigned mmce_vmc_slot(unsigned unit,const char *name,int backup) {
    if(unit!=1 || !name)return 2;
    if(!strcmp(name,backup?"/ps1emu/card0.bak":"/ps1emu/card0"))return 0;
    if(!strcmp(name,backup?"/ps1emu/card1.bak":"/ps1emu/card1"))return 1;
    return 2;
}

static void mmce_vmc_path(char out[MMCE_VMC_PATH_BYTES],unsigned card,int copy,int receipt) {
    size_t length=strlen(cards[card]);
    memcpy(out,save_root,6);
    memcpy(out+6,cards[card],length+1);
    if(copy<0)return;
    char *suffix=out+6+length;
    memcpy(suffix,receipt?".np0.ok":".np0",receipt?sizeof(".np0.ok"):sizeof(".np0"));
    suffix[3]=(char)('0'+copy);
}

static int mmce_vmc_read_path(char out[MMCE_VMC_PATH_BYTES],unsigned unit,const char *name) {
    unsigned card=mmce_vmc_slot(unit,name,0);
    if(card<2) {
        if(mmce_cards[card].generation)mmce_vmc_path(out,card,mmce_cards[card].copy,0);
        return 0;
    }
    unsigned backup=mmce_vmc_slot(unit,name,1);
    if(backup==2)return 0;
    if(!mmce_pending.ready || mmce_pending.card!=(int)backup)return -ENOENT;
    mmce_vmc_path(out,backup,mmce_pending.copy,0);
    return 0;
}

static void mmce_vmc_record_hash(const MmceVmcRecord *record,unsigned char actual[32]) {
    NpSha256 hash;
    np_sha256_init(&hash);
    np_sha256_update(&hash,record,offsetof(MmceVmcRecord,record_hash));
    np_sha256_final(&hash,actual);
}

static int mmce_vmc_read_record(const char *path,MmceVmcRecord *record) {
    int fd=iomanX_open(path,FIO_O_RDONLY,0);
    if(fd<0) {
        /* MMCEMAN uses one open error for missing files and failed I/O. */
        return mmce_file_present(path)==0?-ENOENT:-EIO;
    }
    s64 size=iomanX_lseek64(fd,0,2);
    int result=-EIO;
    if(size>=0 && size!=sizeof(*record))result=-EINVAL;
    else if(size==sizeof(*record) && iomanX_lseek64(fd,0,0)==0 &&
            backing_read(fd,record,sizeof(*record))==sizeof(*record))result=0;
    if(backing_close(fd)<0)return -EIO;
    if(result)return result;

    unsigned char actual[32];
    mmce_vmc_record_hash(record,actual);
    return record->magic==MMCE_VMC_MAGIC && record->generation &&
           !memcmp(record->record_hash,actual,sizeof(actual))?0:-EINVAL;
}

static int mmce_vmc_check_image(const char *path,const unsigned char expected[32]) {
    int fd=iomanX_open(path,FIO_O_RDONLY,0);
    if(fd<0)return mmce_file_present(path)==0?-EINVAL:-EIO;
    s64 size=iomanX_lseek64(fd,0,2);
    int result=-EIO;
    if(size>=0 && size!=NP_FILE_CARD_BYTES)result=-EINVAL;
    else if(size==NP_FILE_CARD_BYTES && iomanX_lseek64(fd,0,0)==0) {
        NpSha256 hash;
        np_sha256_init(&hash);
        _Alignas(16) unsigned char chunk[4096];
        for(unsigned offset=0;offset<NP_FILE_CARD_BYTES;offset+=sizeof(chunk)) {
            if(backing_read(fd,chunk,sizeof(chunk))!=sizeof(chunk))break;
            if(!offset && !np_file_card_header_valid(chunk,sizeof(chunk))) {
                result=-EINVAL;
                break;
            }
            np_sha256_update(&hash,chunk,sizeof(chunk));
            if(offset+sizeof(chunk)==NP_FILE_CARD_BYTES) {
                unsigned char actual[32];
                np_sha256_final(&hash,actual);
                result=memcmp(expected,actual,sizeof(actual))?-EINVAL:0;
            }
        }
    }
    return backing_close(fd)<0?-EIO:result;
}

static int mmce_vmc_load(unsigned card) {
    if(strlen(cards[card])+sizeof(".np0.ok")>UINT8_MAX)return -ENAMETOOLONG;
    char target[MMCE_VMC_PATH_BYTES];
    int damaged=0;
    for(unsigned copy=0;copy<2;++copy) {
        MmceVmcRecord record;
        mmce_vmc_path(target,card,copy,1);
        int error=mmce_vmc_read_record(target,&record);
        if(error==-ENOENT || error==-EINVAL)continue;
        if(error)return error;
        mmce_vmc_path(target,card,copy,0);
        error=mmce_vmc_check_image(target,record.card_hash);
        if(error==-EINVAL) {
            damaged=1;
            continue;
        }
        if(error)return error;
        if(record.generation==mmce_cards[card].generation)return -EINVAL;
        if(record.generation>mmce_cards[card].generation) {
            mmce_cards[card].generation=record.generation;
            mmce_cards[card].copy=copy;
        }
    }
    return damaged && !mmce_cards[card].generation?-EIO:0;
}

static int mmce_vmc_close_image(int closed) {
    if(closed<0 || save_failed || removed || mmce_pending.bytes!=NP_FILE_CARD_BYTES)return -EIO;
    if(marker_matches(save_root,save_volume))return -ENODEV;
    char target[MMCE_VMC_PATH_BYTES];
    mmce_vmc_path(target,(unsigned)mmce_pending.card,mmce_pending.copy,0);
    np_sha256_final(&mmce_pending.hash,mmce_pending.record.card_hash);
    if(mmce_vmc_check_image(target,mmce_pending.record.card_hash))return -EIO;
    mmce_pending.ready=1;
    return 0;
}

/* POPS' backup rename is the commit request. The previous payload and its
 * receipt stay intact while we publish and verify this generation's receipt. */
static int mmce_vmc_commit(int card) {
    if(!mmce_vmc_writable)return -EROFS;
    if(writers || save_failed || !mmce_pending.ready || mmce_pending.card!=card)return -EIO;
    if(marker_matches(save_root,save_volume))return -ENODEV;
    char target[MMCE_VMC_PATH_BYTES];
    mmce_vmc_path(target,(unsigned)card,mmce_pending.copy,1);
    MmceVmcRecord *record=&mmce_pending.record;
    record->magic=MMCE_VMC_MAGIC;
    record->generation=mmce_cards[card].generation+1;
    mmce_vmc_record_hash(record,record->record_hash);
    int fd=iomanX_open(target,FIO_O_WRONLY|FIO_O_CREAT|FIO_O_TRUNC,0666);
    if(fd<0)return fd;
    int bytes=iomanX_write(fd,record,sizeof(*record));
    int closed=backing_close(fd);
    MmceVmcRecord observed;
    if(bytes!=sizeof(*record) || closed<0 || mmce_vmc_read_record(target,&observed) ||
       memcmp(record,&observed,sizeof(observed)) || marker_matches(save_root,save_volume))return -EIO;
    mmce_cards[card].generation=record->generation;
    mmce_cards[card].copy=mmce_pending.copy;
    mmce_pending.card=-1;
    mmce_pending.ready=0;
    ++replacements;
    return 0;
}
#endif
