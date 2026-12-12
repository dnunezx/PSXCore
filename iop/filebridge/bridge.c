/* Original POPS pfs-path adapter. Disc images are read-only.
 * Uses the SDK filesystem rather than copied POPS/IOPCD implementation. */
#ifdef NP_HOST_TEST
#include "filebridge_stub.h"
#else
#include "irx_imports.h"
#endif
#include "psxcore_file.h"
#include "psxcore_cue.h"
#include "native.h"
#include "worker.h"
#include "disc_tail.h"
#if NP_MMCE_READONLY
#include "psxcore_boot.h"
#include "psxcore_mmce.h"
#include "card_commit.h"
#endif
#if NP_CD_SWAP
#include "psxcore_discset.h"
static NpFileDiscSet disc_set,disc_candidate;
static unsigned char disc_header[NP_FILE_HEADER_HASH_BYTES];
static unsigned disc_opened;
static int register_disc_set(const void *arg,unsigned n);
#endif
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#ifndef NP_HOST_TEST
#include <usbhdfsd-common.h>
#endif
IRX_ID("psxcore_file",1,0);
static char root[8],save_root[8],disc[NP_FILE_PATH_BYTES],cards[2][NP_FILE_PATH_BYTES];
static unsigned char disc_volume[16],save_volume[16];
static char expected_save_driver[8];static unsigned expected_save_device;
static int lock=-1;
static unsigned writers,flushes,replacements;
/* A failed save write/close cannot later become a successful replacement. */
static int save_failed;
#if NP_MMCE_READONLY
/* The upper bit marks a snapshot descriptor. Keep the low write-capability
 * bit clear and store the read position in the bridge. */
#define SNAPSHOT_HANDLE ((uintptr_t)1 << (sizeof(uintptr_t) * CHAR_BIT - 1))
static int snapshot_enabled, snapshot_ready;
static const char *snapshot_save_source;
static int snapshot_standard_card;
static char card_pending[NP_CARD_SAVE_PATH_BYTES], card_last[NP_CARD_SAVE_PATH_BYTES];
static unsigned snapshot_received;
static unsigned char *snapshot;
static struct {
    unsigned position;
    int open;
} snapshot_handles[4];

static int snapshot_path(unsigned unit, const char *name)
{
    return snapshot_enabled && unit == 1 && name && !strcmp(name, "/ps1emu/card0");
}

static int snapshot_backup(unsigned unit, const char *name)
{
    return snapshot_enabled && unit == 1 && name && !strcmp(name, "/ps1emu/card0.bak");
}

static int snapshot_handle(const iop_file_t *file)
{
    return ((uintptr_t)file->privdata & SNAPSHOT_HANDLE) != 0;
}

static unsigned snapshot_index(const iop_file_t *file)
{
    return (unsigned)(((uintptr_t)file->privdata & ~SNAPSHOT_HANDLE) >> 1);
}

static int snapshot_open(iop_file_t *file, int flags)
{
    if (!snapshot_ready)
        return -EIO;
    if (flags != FIO_O_RDONLY && flags != FIO_O_RDWR)
        return -EROFS;
    for (unsigned i = 0; i < sizeof(snapshot_handles) / sizeof(*snapshot_handles); ++i) {
        if (!snapshot_handles[i].open) {
            snapshot_handles[i].open = 1;
            snapshot_handles[i].position = 0;
            file->privdata = (void *)(SNAPSHOT_HANDLE | ((uintptr_t)i << 1));
            return 0;
        }
    }
    return -EMFILE;
}

static int snapshot_upload(unsigned command, const void *arg, unsigned size)
{
    if (!snapshot_enabled || snapshot_ready || !arg)
        return -EINVAL;
    if (command == NP_FILE_CTL_MMCE_FINISH) {
        if (size != 32 || snapshot_received != NP_FILE_CARD_BYTES ||
            !np_file_card_header_valid(snapshot, 128))
            return -EINVAL;
        unsigned char digest[32];
        np_boot_sha256(snapshot, NP_FILE_CARD_BYTES, digest);
        if (memcmp(digest, arg, sizeof(digest)))
            return -EIO;
        snapshot_ready = 1;
        return 0;
    }

    const NpMmceSnapshotChunk *chunk = arg;
    if (size != sizeof(*chunk) || snapshot_received > NP_FILE_CARD_BYTES - sizeof(chunk->data) ||
        chunk->offset != snapshot_received)
        return -EINVAL;
    if (!snapshot) {
        int state;
        CpuSuspendIntr(&state);
        snapshot = AllocSysMemory(ALLOC_FIRST, NP_FILE_CARD_BYTES, NULL);
        CpuResumeIntr(state);
        if (!snapshot)
            return -ENOMEM;
    }
    memcpy(snapshot + snapshot_received, chunk->data, sizeof(chunk->data));
    snapshot_received += sizeof(chunk->data);
    return 0;
}
#endif
typedef struct {
    struct block_device *drive;
    u64 sectors,offset;
    char driver[8];unsigned device;
} DiskBinding;
static DiskBinding bindings[2];
static volatile int removed;
/* BDM's callback has no device identity. Conservatively latch every unmount;
 * reconnection requires a fresh launch and bounded image verification. */
static void storage_event(int mounted){if(!mounted)removed=1;}

/* Never reuse an unrelated disk after removal. Filesystem handles additionally
 * reject a disconnected/reconnected volume. Bind using the selected file's
 * metadata, never mass enumeration or the first physical drive. */
static int connected(void) {
    if(removed)return 0;
    struct block_device *list[20]={0};
    bdm_get_bd(list,20);
    for(unsigned unit=0;unit<2;++unit) {
        DiskBinding *b=&bindings[unit];int found=0;
        for(unsigned i=0;i<20;++i) {
            struct block_device *d=list[i];
            if(d && d==b->drive && d->name && !strcmp(d->name,b->driver) && d->devNr==b->device &&
               !d->parNr && d->sectorOffset==b->offset && d->sectorCount==b->sectors && d->sectorSize==512){found=1;break;}
        }
        if(!found)return 0;
    }
    return 1;
}
static int enter(void) {
    if(lock<0 || WaitSema(lock)<0)return -EIO;
    if(!connected()){SignalSema(lock);return -ENODEV;}
    return 0;
}
static int leave(int result){SignalSema(lock);return result;}
#if NP_STATE_MENU
static int state_writer=-1;
enum { LEGACY_STATE_PAIRS=8, STATE_PATHS=LEGACY_STATE_PAIRS+2*NP_FILE_STATE_SLOTS };
static char state_paths[STATE_PATHS][88];

static int state_slot(unsigned unit,const char *name) {
    if(unit!=1 || !name)return -1;
    size_t n=sizeof(NP_FILE_STATE_SLOT0)-2;
    if(!strncmp(name,NP_FILE_STATE_SLOT0,n))
        return name[n]>='0' && name[n]<='7' && !name[n+1]?name[n]-'0':-1;
    n=sizeof(NP_FILE_STATE_SLOT_PAIR)-3;
    if(strncmp(name,NP_FILE_STATE_SLOT_PAIR,n) || name[n]<'0' || name[n]>='0'+(int)NP_FILE_STATE_SLOTS ||
       (name[n+1]!='0' && name[n+1]!='1') || name[n+2])return -1;
    return LEGACY_STATE_PAIRS+2*(name[n]-'0')+name[n+1]-'0';
}

static void state_path(char *path,const unsigned char *identity,unsigned slot,unsigned copy) {
    static const char prefix[]="/POPS/STATE-";
    static const char hex[]="0123456789abcdef";
    const size_t root_bytes=strlen(save_root);
    memcpy(path,save_root,root_bytes);path+=root_bytes;
    memcpy(path,prefix,sizeof(prefix)-1);path+=sizeof(prefix)-1;
    for(unsigned i=0;i<32;++i) {
        *path++=hex[identity[i]>>4];*path++=hex[identity[i]&15];
    }
    if(slot<NP_FILE_STATE_SLOTS){*path++='-';*path++=(char)('1'+slot);}
    *path++='.';*path++=(char)('0'+copy);*path=0;
}

static int state_bind(const NpFileStateBinding *binding) {
    if(state_paths[0][0])return -EBUSY;
    if(!binding->count || binding->count>4)return -EINVAL;
    if(strlen(save_root)+sizeof("/POPS/STATE-")+64+4>sizeof(state_paths[0]))return -ENAMETOOLONG;
    for(unsigned i=0;i<binding->count*2;++i)
        state_path(state_paths[i],binding->discs[i/2],NP_FILE_STATE_SLOTS,i%2);
    for(unsigned i=0;i<2*NP_FILE_STATE_SLOTS;++i)
        state_path(state_paths[LEGACY_STATE_PAIRS+i],binding->game,i/2,i%2);
    return 0;
}

/* An interrupted append is invisible to the picker. Load checks the full
 * checksum on the EE before changing guest state. */
static int state_committed(int fd) {
    uint32_t commit;
    s64 end=iomanX_lseek64(fd,0,2);
    if(end<0)return (int)end;
    if(end<4)return -EINVAL;
    s64 position=iomanX_lseek64(fd,end-4,0);
    if(position<0)return (int)position;
    if(position!=end-4)return -EIO;
    int read=iomanX_read(fd,&commit,sizeof(commit));
    if(read<0)return read;
    if(read!=sizeof(commit))return -EINVAL;
    position=iomanX_lseek64(fd,0,0);
    if(position!=0)return position<0?(int)position:-EIO;
    return commit==NP_FILE_STATE_COMMIT?0:-EINVAL;
}
#endif
static int path(unsigned unit,const char *name,char out[NP_FILE_PATH_BYTES+8]) {
#if NP_STATE_MENU
    const int slot=state_slot(unit,name);
    if(slot>=0) {
        if(!state_paths[slot][0])return -EACCES;
        strcpy(out,state_paths[slot]);
        return 0;
    }
#endif
    char relative[NP_FILE_PATH_BYTES];
#if NP_CD_SWAP
    if(disc_set.count) {
        if(np_file_disc_set_route(&disc_set,unit,name,cards,relative,sizeof(relative)))return -EACCES;
    } else
#endif
    if(np_file_route(unit,name,disc,cards,relative,sizeof(relative)))return -EACCES;
    const char *selected=unit==1?save_root:root;
    size_t r=strlen(selected),n=strlen(relative);
    if(r+n>=NP_FILE_PATH_BYTES+8)return -ENAMETOOLONG;
    memcpy(out,selected,r);memcpy(out+r,relative,n+1);return 0;
}
static int valid_card(const char *name) {
    iox_stat_t st;unsigned char h[128];
    int result=iomanX_getstat(name,&st);
    if(result<0)return result;
    if(!FIO_S_ISREG(st.mode) || st.hisize || st.size!=NP_FILE_CARD_BYTES)return -EINVAL;
    int fd=iomanX_open(name,FIO_O_RDONLY,0);
    if(fd<0)return fd;
    result=iomanX_read(fd,h,sizeof(h));
    int closed=iomanX_close(fd);
    if(result!=sizeof(h) || closed<0)return -EIO;
    return np_file_card_header_valid(h,sizeof(h))?0:-EINVAL;
}
static int missing(int error){return error==-ENOENT || error==-4; /* FatFs FR_NO_FILE */}
/* f_close synchronizes modified file metadata. BDM flush callbacks return void;
 * completion does not prove device error reporting or power-loss durability. */
static int flush(void) {
    struct block_device *drive=bindings[1].drive;
    if(writers || save_failed || !connected() || !drive->flush)return -EIO;
    drive->flush(drive);
    if(!connected())return -ENODEV;
    ++flushes;return 0;
}
static int init(iop_device_t *d){(void)d;return 0;}
static int deny(void){return -EACCES;}
static int deny64(void){return -EACCES;}
/* Track backing write capability per descriptor, independently of requested
 * native mode: POPS initializes existing canonical cards with O_RDWR but only
 * reads them. The backing handle remains read-only; saves use .bak instead. */
/* Unit 0 real files use even handles. Odd handles are virtual disc cursors. */
static NpCue *cue_image;
static int cue_verified;
static struct { uint32_t position; int used; } cue_handles[4];

static int cue_handle(const iop_file_t *f)
{
    return f->unit==0 && ((uintptr_t)f->privdata & 1);
}
static unsigned cue_index(const iop_file_t *f)
{
    return (uintptr_t)f->privdata >> 1;
}
static int open_cue_handle(iop_file_t *f)
{
    if(!cue_verified)return -EIO;
    for(unsigned i=0;i<sizeof(cue_handles)/sizeof(*cue_handles);++i) {
        if(!cue_handles[i].used) {
            cue_handles[i].position=0;
            cue_handles[i].used=1;
            f->privdata=(void *)((uintptr_t)i*2+1);
            return 0;
        }
    }
    return -EMFILE;
}

static int backing_fd(const iop_file_t *f){return (int)((uintptr_t)f->privdata>>1)-1;}
static int writable_handle(const iop_file_t *f){return ((uintptr_t)f->privdata&1)!=0;}
/* Native USB seeks backward across a cluster can be expensive.
 * Replay only the final sector already read from this read-only descriptor.
 * Media validation and serialization still precede every cached operation. */
#define NP_DISC_TAIL_SLOTS 8
typedef struct {int used,fd;NpDiscTail tail;} DiscReadState;
static DiscReadState disc_reads[NP_DISC_TAIL_SLOTS];
static DiscReadState *disc_read_state(int fd) {
    for(unsigned i=0;i<NP_DISC_TAIL_SLOTS;++i)
        if(disc_reads[i].used && disc_reads[i].fd==fd)return &disc_reads[i];
    return NULL;
}
static void disc_read_open(int fd) {
    for(unsigned i=0;i<NP_DISC_TAIL_SLOTS;++i)if(!disc_reads[i].used) {
        disc_reads[i].used=1;disc_reads[i].fd=fd;
        np_disc_tail_position(&disc_reads[i].tail,0);return;
    }
    /* A full table preserves the original uncached descriptor behavior. */
}

static int execute_bridge_open(iop_file_t *f,const char *name,int flags,int mode) {
    char target[NP_FILE_PATH_BYTES+8];int e;
#if NP_MMCE_READONLY
    if (snapshot_path(f->unit, name)) {
        int error = enter();
        return error ? error : leave(snapshot_open(f, flags));
    }
    int card_backup = snapshot_backup(f->unit, name);
    if (card_backup) {
        if (!snapshot_save_source || !snapshot_ready ||
            (flags != (FIO_O_WRONLY | FIO_O_CREAT | FIO_O_TRUNC) &&
             flags != (FIO_O_RDWR | FIO_O_CREAT | FIO_O_TRUNC)))
            return -EROFS;
        strcpy(target, card_pending);
    } else
#endif
    {
        e=path(f->unit,name,target);
        if(e)return e;
    }
    int writing=(flags&FIO_O_RDWR)!=FIO_O_RDONLY;
    int canonical=f->unit==1 && (!strcmp(name,"/ps1emu/card0") || !strcmp(name,"/ps1emu/card1"));
    if(canonical && flags==FIO_O_RDWR) {
        writing=0;flags=FIO_O_RDONLY;
    } else if(writing) {
        /* The pinned native save worker uses O_RDWR|O_CREAT|O_TRUNC (0x603)
         * for its backup, although it only writes. Keep the backing descriptor
         * write-only and admit this exact mode only for the two backups. */
        int backup_flags=FIO_O_WRONLY|FIO_O_CREAT|FIO_O_TRUNC;
        if(f->unit!=1 || (
#if NP_STATE_MENU
           state_slot(f->unit,name)<LEGACY_STATE_PAIRS &&
#endif
           strcmp(name,"/ps1emu/card0.bak") && strcmp(name,"/ps1emu/card1.bak")) ||
           (flags!=backup_flags && flags!=(FIO_O_RDWR|FIO_O_CREAT|FIO_O_TRUNC)))return -EROFS;
        flags=backup_flags;
    } else if(flags!=FIO_O_RDONLY)return -EROFS;
    e=enter();if(e)return e;
    if(writing && save_failed)return leave(-EIO);
    if(writing && writers)return leave(-EBUSY);
#if NP_MMCE_READONLY
    if (card_backup) {
        iox_stat_t st;
        e = iomanX_getstat(target, &st);
        if (!missing(e))
            return leave(e < 0 ? e : -EEXIST);
        flags |= FIO_O_EXCL;
    }
#endif
    if(f->unit==0 && cue_image)return leave(open_cue_handle(f));
    int fd=iomanX_open(target,flags,mode);
    if(fd>=0) {
        if(fd>INT_MAX/2-1){iomanX_close(fd);return leave(-EOVERFLOW);}
#if NP_STATE_MENU
        if(!writing && state_slot(f->unit,name)>=LEGACY_STATE_PAIRS) {
            e=state_committed(fd);
            if(e<0){iomanX_close(fd);return leave(e);}
        }
#endif
#if NP_CD_SWAP
        if(f->unit==0 && disc_set.count) {
            unsigned slot;const NpFileDiscEntry *entry=NULL;iox_stat_t st;
            if(!np_file_disc_slot(name,&slot))entry=np_file_disc_entry(&disc_set,slot);
            if(!entry || iomanX_getstat(target,&st)<0 || !FIO_S_ISREG(st.mode) || st.hisize ||
               st.size!=entry->image_bytes || iomanX_read(fd,disc_header,sizeof(disc_header))!=sizeof(disc_header) ||
               np_file_disc_entry_check(entry,disc_header,sizeof(disc_header)) || iomanX_lseek64(fd,0,0)!=0) {
                iomanX_close(fd);return leave(-EIO);
            }
        }
        if(f->unit==0)disc_opened=1;
#endif
        f->privdata=(void *)(((uintptr_t)(fd+1)<<1)|(unsigned)writing);
        if(f->unit==0 && !strcmp(bindings[0].driver,"usb"))disc_read_open(fd);
        if(writing)++writers;
#if NP_STATE_MENU
        if(writing && state_slot(f->unit,name)>=0)state_writer=fd;
#endif
    }
    return leave(fd<0?fd:0);
}
static int execute_bridge_close(iop_file_t *f) {
    /* Close even if removed, so the underlying filesystem releases its handle. */
    if(lock<0 || WaitSema(lock)<0)return -EIO;
#if NP_MMCE_READONLY
    if (snapshot_handle(f)) {
        snapshot_handles[snapshot_index(f)].open = 0;
        f->privdata = NULL;
        return leave(0);
    }
#endif
    if(cue_handle(f)) {
        cue_handles[cue_index(f)].used=0;
        f->privdata=NULL;
        for(unsigned i=0;i<sizeof(cue_handles)/sizeof(*cue_handles);++i)
            if(cue_handles[i].used)return leave(0);
        return leave(np_cue_close(cue_image));
    }
    int writing=writable_handle(f);
#if NP_STATE_MENU
    int state_write=writing && backing_fd(f)==state_writer;
#endif
    DiscReadState *state=disc_read_state(backing_fd(f));
    int result=iomanX_close(backing_fd(f));
    if(state)state->used=0;
    f->privdata=NULL;
    if(writing && writers)--writers;
#if NP_STATE_MENU
    if(state_write) {
        state_writer=-1;
        return leave(result<0?result:flush());
    }
#endif
    if(writing && result<0)save_failed=1;
    if(!connected() && result>=0)result=-ENODEV;
    return leave(result);
}
static int execute_bridge_read(iop_file_t *f,void *p,int n) {
    if(n<0)return -EINVAL;
    int e=enter();if(e)return e;
#if NP_MMCE_READONLY
    if (snapshot_handle(f)) {
        unsigned *position = &snapshot_handles[snapshot_index(f)].position;
        unsigned available = NP_FILE_CARD_BYTES - *position;
        unsigned count = (unsigned)n < available ? (unsigned)n : available;
        memcpy(p, snapshot + *position, count);
        *position += count;
        return leave((int)count);
    }
#endif
    if(cue_handle(f)) {
        uint32_t *position=&cue_handles[cue_index(f)].position;
        int result=np_cue_read(cue_image,*position,p,(unsigned)n);
        if(result>0)*position+=(uint32_t)result;
        return leave(result<0 ? -EIO : result);
    }
    DiscReadState *state=f->unit==0?disc_read_state(backing_fd(f)):NULL;
    int result=state?np_disc_tail_read(&state->tail,backing_fd(f),p,n,iomanX_read):
        iomanX_read(backing_fd(f),p,n);
    return leave(result);
}
static int execute_bridge_write(iop_file_t *f,void *p,int n) {
    if(f->unit!=1 || !writable_handle(f) || n<0)return -EROFS;
    int e=enter();if(e)return e;
    if(save_failed)return leave(-EIO);
    int result=iomanX_write(backing_fd(f),p,n);
    if(result!=n
#if NP_STATE_MENU
       && backing_fd(f)!=state_writer
#endif
       )save_failed=1;
    if((n && !result) || result>n)result=-EIO;
    return leave(result);
}
static s64 execute_bridge_seek64(iop_file_t *f,s64 offset,int whence) {
    if(whence<0 || whence>2)return -EINVAL;
    int e=enter();if(e)return e;
#if NP_MMCE_READONLY
    if (snapshot_handle(f)) {
        unsigned *position = &snapshot_handles[snapshot_index(f)].position;
        s64 base = whence == 0 ? 0 : whence == 1 ? *position : NP_FILE_CARD_BYTES;
        if (offset < -base || offset > NP_FILE_CARD_BYTES - base)
            return leave(-EINVAL);
        *position = (unsigned)(base + offset);
        return leave((int)*position);
    }
#endif
    if(cue_handle(f)) {
        uint32_t *position=&cue_handles[cue_index(f)].position;
        s64 base=whence==0 ? 0 : whence==1 ? *position : cue_image->image_bytes;
        if(offset < -base || offset > (s64)cue_image->image_bytes-base)
            return leave(-EINVAL);
        *position=(uint32_t)(base+offset);
        return leave((int)*position);
    }
    DiscReadState *state=f->unit==0?disc_read_state(backing_fd(f)):NULL;
    s64 result;
    int64_t cached;
    if(state && np_disc_tail_seek(&state->tail,offset,whence,&cached))result=cached;
    else {
        s64 backing_offset=offset;int backing_whence=whence;
        if(state && state->tail.valid && whence==1) {
            uint32_t logical=state->tail.logical;
            if(offset<-(int64_t)logical || offset>INT64_MAX-logical) {
                SignalSema(lock);return -EINVAL;
            }
            backing_offset=logical+offset;backing_whence=0;
        }
        result=iomanX_lseek64(backing_fd(f),backing_offset,backing_whence);
        if(state && result>=0 && (uint64_t)result<=UINT32_MAX)
            np_disc_tail_position(&state->tail,(uint32_t)result);
        else if(state && result>=0)state->tail.valid=0;
    }
    SignalSema(lock);return result;
}
static int execute_bridge_seek(iop_file_t *f,int offset,int whence){return (int)execute_bridge_seek64(f,offset,whence);}
static int execute_bridge_stat(iop_file_t *f,const char *name,iox_stat_t *st) {
    if(!st)return -EINVAL;
#if NP_MMCE_READONLY
    if (snapshot_path(f->unit, name)) {
        int error = enter();
        if (error)
            return error;
        if (!snapshot_ready)
            return leave(-EIO);
        memset(st, 0, sizeof(*st));
        st->mode = FIO_S_IFREG | FIO_S_IRUSR;
        st->size = NP_FILE_CARD_BYTES;
        return leave(0);
    }
    int card_backup = snapshot_backup(f->unit, name);
    if (card_backup && !snapshot_save_source)
        return -ENOENT;
#endif
    char target[NP_FILE_PATH_BYTES+8];
    int directory=f->unit==1 && name && !strcmp(name,"/ps1emu");
    int e;
    if(directory) {
        /* Route through a validated card name, then stat its actual parent.
         * The bootstrap has already verified both selected cards.
         * No other directory alias or mkdir operation is admitted. */
#if NP_MMCE_READONLY
        e=path(1,snapshot_enabled?"/ps1emu/card1":"/ps1emu/card0",target);
#else
        e=path(1,"/ps1emu/card0",target);
#endif
        if(!e) {
            size_t n=strlen(target);
            while(n && target[n-1]!='/')--n;
            target[n-1]=0;
        }
    }
#if NP_MMCE_READONLY
    else if (card_backup) {
        strcpy(target, card_pending);
        e = 0;
    }
#endif
    else e=path(f->unit,name,target);
    if(e)return e;
    e=enter();if(e)return e;
    iox_stat_t result;memset(&result,0,sizeof(result));
    e=iomanX_getstat(target,&result);
    if(e>=0 && directory && !FIO_S_ISDIR(result.mode))e=-ENOTDIR;
    if(e>=0 && f->unit==0 && cue_image) {
        if(!cue_verified)return leave(-EIO);
        result.size=cue_image->image_bytes;
        result.hisize=0;
    }
    if(e>=0)memcpy(st,&result,sizeof(result));
    return leave(e);
}
static int execute_bridge_mount(iop_file_t *f,const char *name,const char *device,int flags,void *args,int length) {
    (void)flags;(void)args;(void)length;
    if(!name || *name || !device || f->unit<0 || f->unit>1 ||
       strcmp(device,f->unit?NP_SONY_SAVE_PARTITION:"hdd0:PP.FILE"))return -EINVAL;
    return connected()?0:-ENODEV;
}
static int execute_bridge_sync(iop_file_t *f,const char *name,int flags) {
    if(f->unit!=1 || !name || *name || flags)return -EINVAL;
    int e=enter();if(e)return e;return leave(flush());
}
#if NP_MMCE_READONLY
static int replace_physical_card(void)
{
    int error = enter();
    if (error)
        return error;
    if (writers)
        return leave(-EBUSY);
    if (save_failed || !snapshot_ready)
        return leave(-EIO);

    error = valid_card(card_last);
    int has_last = !error;
    if (has_last || missing(error))
        error = valid_card(card_pending);
    if (!error)
        error = flush();
    int changed = error ? error : np_commit_physical_card(card_pending, snapshot, snapshot_standard_card);
    error = changed < 0 ? changed : 0;
    if (!error && has_last)
        error = iomanX_remove(card_last);
    if (!error)
        error = iomanX_rename(card_pending, card_last);
    if (!error)
        error = flush();
    if (error) {
        save_failed = 1;
        printf("PSXCORE %s save failed result=%d recovery=%s or %s\n",
            snapshot_save_source, error, card_pending, card_last);
        return leave(error);
    }

    ++replacements;
    printf("PSXCORE %s save verified changed-pages=%d recovery=%s\n",
        snapshot_save_source, changed, card_last);
    return leave(0);
}
#endif
static int execute_bridge_rename(iop_file_t *f,const char *old,const char *newname) {
    char source[NP_FILE_PATH_BYTES+8],target[NP_FILE_PATH_BYTES+8],previous[NP_FILE_PATH_BYTES+16];
#if NP_MMCE_READONLY
    if (snapshot_path(f->unit, newname) || snapshot_backup(f->unit, old)) {
        if (!snapshot_save_source || !snapshot_path(f->unit, newname) ||
            !snapshot_backup(f->unit, old))
            return -EROFS;
        return replace_physical_card();
    }
#endif
    if(f->unit!=1 || !old || !newname ||
       !((!strcmp(old,"/ps1emu/card0.bak") && !strcmp(newname,"/ps1emu/card0")) ||
         (!strcmp(old,"/ps1emu/card1.bak") && !strcmp(newname,"/ps1emu/card1"))))return -EACCES;
    if(path(1,old,source) || path(1,newname,target))return -EACCES;
    size_t n=strlen(target);memcpy(previous,target,n);memcpy(previous+n,".prev",6);
    int e=enter();if(e)return e;
    if(writers)return leave(-EBUSY);
    if(save_failed)return leave(-EIO);
    e=valid_card(source);if(e)return leave(e);
    e=valid_card(target);if(e)return leave(e);
    /* FatFs cannot replace an existing destination. Retain the last complete
     * canonical card; never delete it to emulate POSIX replacement. */
    e=valid_card(previous);
    if(!e){e=iomanX_remove(previous);if(e<0)return leave(e);}
    else if(!missing(e))return leave(e);
    e=iomanX_rename(target,previous);if(e<0)return leave(e);
    e=flush();if(!e)e=iomanX_rename(source,target);
    if(e<0) {
        int restored=iomanX_rename(previous,target);
        printf("PSXCORE file-save=replace-failed result=%d rollback=%d\n",e,restored);
        return leave(e);
    }
    ++replacements;return leave(0);
}
#if NP_IGR_DISPLAY_MENU
#include "display_profile.h"
#endif
static int execute_bridge_devctl(iop_file_t *f,const char *name,int cmd,void *arg,unsigned arglen,void *buffer,unsigned size) {
#if NP_STATE_MENU
    if((unsigned)cmd==NP_FILE_CTL_STATE_BIND) {
        if(f->unit!=1 || !name || *name || !arg || arglen!=sizeof(NpFileStateBinding) || size)return -EINVAL;
        int error=enter();
        return error?error:leave(state_bind(arg));
    }
#endif
#if NP_IGR_DISPLAY_MENU
    if((unsigned)cmd>=NP_FILE_CTL_DISPLAY_LOAD && (unsigned)cmd<=NP_FILE_CTL_DISPLAY_USE_LIBRARY) {
        if(f->unit!=1 || !name || *name)return -EINVAL;
        return display_profile((unsigned)cmd,arg,arglen,buffer,size);
    }
#endif
#if NP_MMCE_READONLY
    if ((unsigned)cmd == NP_FILE_CTL_MMCE_CHUNK || (unsigned)cmd == NP_FILE_CTL_MMCE_FINISH) {
        if (f->unit != 1 || !name || *name || size)
            return -EINVAL;
        int error = enter();
        return error ? error : leave(snapshot_upload((unsigned)cmd, arg, arglen));
    }
#endif
#if NP_CD_SWAP
    if((unsigned)cmd==NP_FILE_CTL_DISC_SET) {
        /* fileXio's server may supply its scratch output pointer even when
         * the requested output length is zero. Only the length matters. */
        if(f->unit || !name || *name || size)return -EINVAL;
        return register_disc_set(arg,arglen);
    }
#endif
    if((unsigned)cmd==NP_FILE_CTL_CUE_CHECK) {
        if(f->unit || !name || *name || size || !arg || !cue_image ||
           arglen!=sizeof(cue_image->identity))return -EINVAL;
        int error=enter();if(error)return error;
        if(memcmp(arg,cue_image->identity,sizeof(cue_image->identity)))return leave(-EIO);
        cue_verified=1;
        return leave(0);
    }
    if(f->unit!=1 || !name || *name || arglen)return -EINVAL;
    if((unsigned)cmd==NP_FILE_CTL_FLUSH)return execute_bridge_sync(f,name,0);
    if((unsigned)cmd!=NP_FILE_CTL_STATUS || !buffer || size!=16)return -EINVAL;
    int e=enter();if(e)return e;
    uint32_t status[4]={save_failed?0u:1u,writers,flushes,replacements};memcpy(buffer,status,sizeof(status));
    return leave(0);
}
/* Native IOMAN remains responsible for IOPCD's imports. Queue both published
 * device ABIs; reaching the private SDK registry must not consume a
 * native caller's small stack in path routing or backing filesystem work. */
static int bind_device(const char *expected_driver,unsigned expected_device);
int64_t np_file_sdk_execute(const NpFileWork *r) {
    iop_file_t *f=r->file;
    switch((unsigned)r->operation&~NP_FILE_SDK) {
    case NP_FILE_OPEN:return execute_bridge_open(f,r->name,r->flags,r->mode);
    case NP_FILE_CLOSE:return execute_bridge_close(f);
    case NP_FILE_READ:return execute_bridge_read(f,r->buffer,r->count);
    case NP_FILE_WRITE:return execute_bridge_write(f,r->buffer,r->count);
    case NP_FILE_SEEK:return execute_bridge_seek(f,(int)r->offset,r->flags);
    case NP_FILE_SEEK64:return execute_bridge_seek64(f,r->offset,r->flags);
    case NP_FILE_STAT:return execute_bridge_stat(f,r->name,r->buffer);
    case NP_FILE_MOUNT:return execute_bridge_mount(f,r->name,r->other,r->flags,r->arg,r->count);
    case NP_FILE_SYNC:return execute_bridge_sync(f,r->name,r->flags);
    case NP_FILE_RENAME:return execute_bridge_rename(f,r->name,r->other);
    case NP_FILE_DEVCTL:return execute_bridge_devctl(f,r->name,r->flags,r->arg,r->arg_size,r->buffer,r->buffer_size);
    case NP_FILE_BIND:return bind_device(r->name,(unsigned)r->flags);
    default:return -EINVAL;
    }
}
static int bridge_open(iop_file_t *f,const char *name,int flags,int mode) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_OPEN,.file=f,.name=name,.flags=flags,.mode=mode};
    return (int)np_file_worker_call(&r);
}
static int bridge_close(iop_file_t *f) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_CLOSE,.file=f};return (int)np_file_worker_call(&r);
}
static int bridge_read(iop_file_t *f,void *p,int n) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_READ,.file=f,.buffer=p,.count=n};
    return (int)np_file_worker_call(&r);
}
static int bridge_write(iop_file_t *f,void *p,int n) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_WRITE,.file=f,.buffer=p,.count=n};
    return (int)np_file_worker_call(&r);
}
static int bridge_seek(iop_file_t *f,int offset,int whence) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_SEEK,.file=f,.offset=offset,.flags=whence};
    return (int)np_file_worker_call(&r);
}
static s64 bridge_seek64(iop_file_t *f,s64 offset,int whence) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_SEEK64,.file=f,.offset=offset,.flags=whence};
    return np_file_worker_call(&r);
}
static int bridge_stat(iop_file_t *f,const char *name,iox_stat_t *out) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_STAT,.file=f,.name=name,.buffer=out};
    return (int)np_file_worker_call(&r);
}
static int bridge_mount(iop_file_t *f,const char *name,const char *dev,int flags,void *args,int n) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_MOUNT,.file=f,.name=name,.other=dev,.flags=flags,.arg=args,.count=n};
    return (int)np_file_worker_call(&r);
}
static int bridge_sync(iop_file_t *f,const char *name,int flags) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_SYNC,.file=f,.name=name,.flags=flags};
    return (int)np_file_worker_call(&r);
}
static int bridge_rename(iop_file_t *f,const char *old,const char *newname) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_RENAME,.file=f,.name=old,.other=newname};
    return (int)np_file_worker_call(&r);
}
static int bridge_devctl(iop_file_t *f,const char *name,int cmd,void *arg,unsigned n,void *buf,unsigned size) {
    NpFileWork r={.operation=NP_FILE_SDK|NP_FILE_DEVCTL,.file=f,.name=name,.flags=cmd,
        .arg=arg,.arg_size=n,.buffer=buf,.buffer_size=size};
    return (int)np_file_worker_call(&r);
}
/* Explicitly deny every operation outside the disc/card whitelist. */
static iop_device_ops_t ops={
    .init=init,.deinit=init,.format=(void *)deny,.open=bridge_open,.close=bridge_close,
    .read=bridge_read,.write=bridge_write,.lseek=bridge_seek,.ioctl=(void *)deny,
    .remove=(void *)deny,.mkdir=(void *)deny,.rmdir=(void *)deny,
    .dopen=(void *)deny,.dclose=(void *)deny,.dread=(void *)deny,
    .getstat=bridge_stat,.chstat=(void *)deny,.rename=bridge_rename,.chdir=(void *)deny,
    .sync=bridge_sync,.mount=bridge_mount,.umount=(void *)deny,.lseek64=bridge_seek64,
    .devctl=bridge_devctl,.symlink=(void *)deny,.readlink=(void *)deny,.ioctl2=(void *)deny64,
};
static iop_device_t device={"pfs",IOP_DT_FS|IOP_DT_FSEXT,1,"PSXCore file bridge",&ops};
static int reject_start(int registered) {
    /* Keep code resident if a live device/thread could still reference it.
     * Return 2 so the EE loader rejects this incomplete startup. */
    if(registered && iomanX_DelDrv("pfs")<0)return MODULE_REMOVABLE_END;
    if(np_file_worker_stop()<0)return MODULE_REMOVABLE_END;
    if(cue_image) {
        FreeSysMemory(cue_image);
        cue_image=NULL;
    }
    if(lock>=0){DeleteSema(lock);lock=-1;}
    return MODULE_NO_RESIDENT_END;
}
/* Startup filesystem work also belongs on the dedicated worker stack. */
static int bind_fd(int fd,const char *native_driver,unsigned expected_device,DiskBinding *out) {
    char actual_driver[8]={0};unsigned actual_device=~0u;u64 lba=0;
    int identity=iomanX_ioctl2(fd,USBMASS_IOCTL_GET_DRIVERNAME,NULL,0,actual_driver,sizeof(actual_driver));
    if(identity>=0)identity=iomanX_ioctl2(fd,USBMASS_IOCTL_GET_DEVICE_NUMBER,NULL,0,&actual_device,sizeof(actual_device));
    if(identity>=0)identity=iomanX_ioctl2(fd,USBMASS_IOCTL_GET_LBA,NULL,0,&lba,sizeof(lba));
    if(identity<0 || !memchr(actual_driver,0,sizeof(actual_driver)) ||
       strcmp(actual_driver,native_driver) || actual_device!=expected_device)return -ENODEV;
    memset(out,0,sizeof(*out));
    struct block_device *list[20]={0};bdm_get_bd(list,20);
    for(unsigned i=0;i<20;++i)if(list[i] && list[i]->name && !strcmp(list[i]->name,actual_driver) &&
        list[i]->devNr==actual_device && !list[i]->parNr && lba>=list[i]->sectorOffset &&
        lba-list[i]->sectorOffset<list[i]->sectorCount) {
        if(out->drive)return -ENODEV;
        out->drive=list[i];out->sectors=list[i]->sectorCount;
    }
    struct block_device *drive=out->drive;
    if(!drive || !drive->flush || drive->sectorSize!=512)return -ENODEV;
    out->offset=drive->sectorOffset;memcpy(out->driver,actual_driver,sizeof(out->driver));out->device=actual_device;
    return 0;
}
static int bind_path(const char *target,const char *expected_driver,unsigned expected_device,DiskBinding *out)
{
    /* The native BDMA ATA target reports "mass". The frontend uses "ata". */
    const char *native_driver=!strcmp(expected_driver,"ata") ? "mass" : expected_driver;
    int fd=iomanX_open(target,FIO_O_RDONLY,0);
    if(fd<0)return fd;
    int result=bind_fd(fd,native_driver,expected_device,out);
    int closed=iomanX_close(fd);
    if(result<0)return result;
    return closed<0 ? -ENODEV : 0;
}
static int cue_open_backing(void *context,const char *path,uint32_t *bytes)
{
    const DiskBinding *expected=context;
    iox_stat_t st;
    if(iomanX_getstat(path,&st)<0 || !FIO_S_ISREG(st.mode) || st.hisize || !st.size ||
       st.size>INT32_MAX)return -EIO;
    int fd=iomanX_open(path,FIO_O_RDONLY,0);
    if(fd<0)return fd;
    DiskBinding actual;
    int result=bind_fd(fd,expected->driver,expected->device,&actual);
    if(result<0 || actual.drive!=expected->drive) {
        iomanX_close(fd);
        return -ENODEV;
    }
    *bytes=st.size;
    return fd;
}
static int cue_close_backing(void *context,int fd)
{
    (void)context;
    return iomanX_close(fd);
}
static int cue_seek_backing(void *context,int fd,uint32_t offset)
{
    (void)context;
    return iomanX_lseek64(fd,offset,0)==offset ? 0 : -EIO;
}
static int cue_read_backing(void *context,int fd,void *buffer,unsigned bytes)
{
    (void)context;
    return iomanX_read(fd,buffer,bytes);
}
static int marker_matches(const char *selected,const unsigned char expected[16]) {
    if(!np_file_volume_id_present(expected))return 0;
    char target[64];size_t n=strlen(selected);
    memcpy(target,selected,n);memcpy(target+n,NP_FILE_VOLUME_MARKER,sizeof(NP_FILE_VOLUME_MARKER));
    iox_stat_t st;if(iomanX_getstat(target,&st)<0 || !FIO_S_ISREG(st.mode) || st.hisize || st.size!=sizeof(NpFileVolumeMarker))return -ENODEV;
    int fd=iomanX_open(target,FIO_O_RDONLY,0);if(fd<0)return fd;
    NpFileVolumeMarker marker;unsigned char actual[16],extra;
    int nread=iomanX_read(fd,&marker,sizeof(marker));
    int trailing=nread==sizeof(marker)?iomanX_read(fd,&extra,1):-1;
    int closed=iomanX_close(fd);
    if(nread!=sizeof(marker) || trailing || closed<0 || np_file_volume_marker_check(&marker,sizeof(marker),actual) || memcmp(actual,expected,16))return -ENODEV;
    return 0;
}
static int bind_device(const char *expected_driver,unsigned expected_device) {
    if(marker_matches(root,disc_volume) || marker_matches(save_root,save_volume))return -ENODEV;
    char target[NP_FILE_PATH_BYTES+8];size_t rn=strlen(root),dn=strlen(disc);
    memcpy(target,root,rn);memcpy(target+rn,disc,dn+1);
    int e=bind_path(target,expected_driver,expected_device,&bindings[0]);if(e)return e;
    if(!strcmp(root,save_root))bindings[1]=bindings[0];
    else {
#if NP_MMCE_READONLY
        e=path(1,snapshot_enabled?"/ps1emu/card1":"/ps1emu/card0",target);if(e)return e;
#else
        e=path(1,"/ps1emu/card0",target);if(e)return e;
#endif
        e=bind_path(target,expected_save_driver,expected_save_device,&bindings[1]);if(e)return e;
    }
    if(np_cue_filename(disc)) {
        static const NpCueIo io={cue_open_backing,cue_close_backing,cue_seek_backing,cue_read_backing};
        cue_image=AllocSysMemory(ALLOC_FIRST,sizeof(*cue_image),NULL);
        if(!cue_image)return -ENOMEM;
        memcpy(target,root,rn);
        memcpy(target+rn,disc,dn+1);
        const char *error=np_cue_open(cue_image,target,&io,&bindings[0]);
        if(error) {
            printf("PSXCORE cue=refused reason=%s\n",error);
            return -EIO;
        }
    }
    removed=0;save_failed=0;return 0;
}
#if NP_CD_SWAP
/* Called only on the dedicated worker, before any disc handle is published.
 * Copy/validate the borrowed descriptor and every image before committing.
 * No backing file or save destination is modified. */
static int register_disc_set(const void *arg,unsigned n) {
    if(!arg || n!=sizeof(disc_candidate))return -EINVAL;
    int error=enter();if(error)return error;
    if(cue_image || disc_opened || disc_set.count || writers)return leave(-EBUSY);
    memcpy(&disc_candidate,arg,n);
    unsigned backend=!strcmp(expected_save_driver,"ata")?NP_FILE_BACKEND_ATA:NP_FILE_BACKEND_USB;
    unsigned char binding[32];
    np_file_disc_save_binding(cards,backend,expected_save_device,save_volume,binding);
    const char *invalid=np_file_disc_set_check(&disc_candidate,n,disc,disc_volume,binding);
    if(invalid){printf("PSXCORE disc-set=refused stage=%s\n",invalid);return leave(-EINVAL);}
    for(unsigned i=0;i<disc_candidate.count;++i) {
        const NpFileDiscEntry *entry=&disc_candidate.entries[i];
        char target[NP_FILE_PATH_BYTES+8];size_t rn=strlen(root),pn=strlen(entry->path);
        memcpy(target,root,rn);memcpy(target+rn,entry->path,pn+1);
        DiskBinding binding_check;
        error=bind_path(target,bindings[0].driver,bindings[0].device,&binding_check);
        if(error || binding_check.drive!=bindings[0].drive)return leave(-ENODEV);
        iox_stat_t before,after;
        error=iomanX_getstat(target,&before);
        if(error<0 || !FIO_S_ISREG(before.mode) || before.hisize || before.size!=entry->image_bytes){
            printf("PSXCORE disc-set=refused stage=stat slot=%u result=%d\n",i,error);return leave(-EINVAL);
        }
        int fd=iomanX_open(target,FIO_O_RDONLY,0);if(fd<0)return leave(fd);
        int got=iomanX_read(fd,disc_header,sizeof(disc_header));int closed=iomanX_close(fd);
        if(got!=sizeof(disc_header) || closed<0 || np_file_disc_entry_check(entry,disc_header,sizeof(disc_header)))return leave(-EIO);
        error=iomanX_getstat(target,&after);
        if(error<0 || after.size!=before.size || after.hisize!=before.hisize ||
           memcmp(after.mtime,before.mtime,sizeof(after.mtime)))return leave(-EIO);
    }
    memcpy(&disc_set,&disc_candidate,sizeof(disc_set));return leave(0);
}
#endif
static int root_valid(const char *selected) {
    return strlen(selected)==6 && !strncmp(selected,"mass",4) && selected[4]>='0' && selected[4]<='9' && selected[5]==':';
}
int _start(int argc,char **argv) {
#if NP_MMCE_READONLY
    const char *game_id = NULL;
    if (argc == 14 && argv[12] && !strcmp(argv[12], "card0-mmce-write") &&
        np_mmce_game_id_valid(argv[13])) {
        snapshot_enabled = 1;
        snapshot_save_source = "MMCE";
        game_id = argv[13];
    } else if (argc == 13 && argv[12] && !strcmp(argv[12], "card0-physical-write")) {
        snapshot_enabled = 1;
        snapshot_save_source = "PS1 card";
        snapshot_standard_card = 1;
    } else if (argc == 13 && argv[12] && !strcmp(argv[12], "card0-readonly"))
        snapshot_enabled = 1;
    else
#endif
    if(argc!=12)return MODULE_NO_RESIDENT_END;
    for(unsigned i=1;i<12;++i)if(!argv[i])return MODULE_NO_RESIDENT_END;
    if(!root_valid(argv[1]) || !root_valid(argv[7]) || strlen(argv[2])>=sizeof(disc) ||
       !np_file_card_path_valid(argv[3]) || !np_file_card_path_valid(argv[4]))return MODULE_NO_RESIDENT_END;
    memcpy(root,argv[1],7);strcpy(disc,argv[2]);strcpy(cards[0],argv[3]);strcpy(cards[1],argv[4]);
    char test[NP_FILE_PATH_BYTES];
    if(np_file_route(0,"/disc/disc0",disc,cards,test,sizeof(test)) ||
       np_file_route(1,"/ps1emu/card0",disc,cards,test,sizeof(test)) ||
       np_file_route(1,"/ps1emu/card1",disc,cards,test,sizeof(test)))return MODULE_NO_RESIDENT_END;
    const char *expected_driver=argv[5];
    if((strcmp(expected_driver,"ata") && strcmp(expected_driver,"usb")) ||
       (argv[6][0]!='0' && argv[6][0]!='1') || argv[6][1])return MODULE_NO_RESIDENT_END;
    unsigned expected_device=(unsigned)(argv[6][0]-'0');
    if(!strcmp(expected_driver,"ata") && expected_device)return MODULE_NO_RESIDENT_END;
    if((strcmp(argv[8],"ata") && strcmp(argv[8],"usb")) ||
       (argv[9][0]!='0' && argv[9][0]!='1') || argv[9][1])return MODULE_NO_RESIDENT_END;
    memcpy(save_root,argv[7],7);strcpy(expected_save_driver,argv[8]);expected_save_device=(unsigned)(argv[9][0]-'0');
#if NP_MMCE_READONLY
    if (snapshot_save_source) {
        np_card_save_path(card_pending, save_root, game_id, 1);
        np_card_save_path(card_last, save_root, game_id, 0);
    }
#endif
    if(!strcmp(expected_save_driver,"ata") && expected_save_device)return MODULE_NO_RESIDENT_END;
    memset(disc_volume,0,16);memset(save_volume,0,16);memset(bindings,0,sizeof(bindings));
    if(strcmp(argv[10],"-") || strcmp(argv[11],"-")) {
        if(!np_file_volume_id_parse(argv[10],disc_volume) || !np_file_volume_id_parse(argv[11],save_volume))return MODULE_NO_RESIDENT_END;
    }
    int same=!strcmp(root,save_root);
    if(same && (strcmp(expected_driver,expected_save_driver) || expected_device!=expected_save_device || memcmp(disc_volume,save_volume,16)))return MODULE_NO_RESIDENT_END;
    if(!same && (!np_file_volume_id_present(disc_volume) || !np_file_volume_id_present(save_volume) || !memcmp(disc_volume,save_volume,16)))return MODULE_NO_RESIDENT_END;
#if NP_CD_SWAP
    memset(&disc_set,0,sizeof(disc_set));disc_opened=0;
#endif
    iop_sema_t sema={0};sema.initial=1;sema.max=1;lock=CreateSema(&sema);
    if(lock<0)return MODULE_NO_RESIDENT_END;
    if(np_file_worker_start()<0)return reject_start(0);
    NpFileWork binding={.operation=NP_FILE_SDK|NP_FILE_BIND,.file=&device,.name=expected_driver,.flags=(int)expected_device};
    if(np_file_worker_call(&binding)<0)return reject_start(0);
    if(iomanX_AddDrv(&device)!=0)return reject_start(0);
    if(np_file_native_register(&device)!=0) {
        return reject_start(1);
    }
    bdm_RegisterCallback(storage_event);
    printf("PSXCORE file-bridge=ready root=%s disc=%s saves-root=%s card0=%s card1=%s native-ioman=1.4 flush-errors=limited\n",root,disc,save_root,cards[0],cards[1]);
    return MODULE_RESIDENT_END;
}
