/* Original standalone ATA/USB FAT32/exFAT backend. Frontend-independent. */
#include "file_storage.h"
#include "psxcore_cue.h"
#include "startup_diag.h"
#include "psxcore_hash.h"
#include "psxcore_boot.h"
#if NP_STATE_PROBE
#include "state_probe.h"
#endif
#if NP_MMCE_READONLY || NP_MMCE_FILE
#include "psxcore_mmce.h"
#endif
#include <limits.h>
#ifdef NP_HOST_TEST
#include "file_storage_stub.h"
#else
#include <kernel.h>
#include <iopcontrol.h>
#include <loadfile.h>
#include <sbv_patches.h>
#include <sifrpc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ee_regs.h>
#define NEWLIB_PORT_AWARE
#include <fileXio_rpc.h>
#include <io_common.h>
#include <usbhdfsd-common.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

/* Startup diagnostics must survive the POPS IOP reset. stdio may still use
 * the discarded FILEIO server before the replacement modules are ready. */
static void storage_trace(const char *format,...) {
    va_list args;va_start(args,format);
#ifdef NP_HOST_TEST
    vprintf(format,args);
#else
    char text[256];
    int n=vsnprintf(text,sizeof(text),format,args);
    if(n>=(int)sizeof(text))n=(int)sizeof(text)-1;
    for(int i=0;i<n;++i)*R_EE_SIO_TXFIFO=(unsigned char)text[i];
#endif
    va_end(args);
}

#define MODULE(name) extern unsigned char name##_irx[];extern unsigned int size_##name##_irx
MODULE(iomanX);MODULE(fileXio);MODULE(ps2dev9);MODULE(bdm);MODULE(bdmfs_fatfs);
MODULE(ata_bd);MODULE(usbd);MODULE(usbmass_bd);MODULE(psxcore_nativegate);MODULE(psxcore_filebridge);
MODULE(poweroff);
MODULE(psxcore_powerbutton);
MODULE(psxcore_iomanx);
MODULE(bdma_usb_fs);MODULE(bdma_usb_bd);MODULE(bdma_ata_fs);MODULE(bdma_ata_bd);MODULE(psxcore_massproxy);
#if NP_MMCE_READONLY || NP_MMCE_FILE
MODULE(sio2man);
#endif
#if NP_MMCE_FILE
MODULE(psxcore_mmce_file);
#endif
#if NP_MMCE_READONLY
MODULE(mmceman);MODULE(psxcore_cardread);
enum { CARD0_FILE, CARD0_PHYSICAL, CARD0_MMCE, CARD0_MMCE_WRITE, CARD0_PHYSICAL_WRITE };
static int card0_source;
static char mmce_game_id[11];
static unsigned char card_snapshot[NP_FILE_CARD_BYTES] __attribute__((aligned(64)));

static int card0_writable(void)
{
    return card0_source == CARD0_PHYSICAL_WRITE || card0_source == CARD0_MMCE_WRITE;
}

static int card0_uses_mmce_selection(void)
{
    return card0_source == CARD0_MMCE || card0_source == CARD0_MMCE_WRITE;
}
#endif
static char mounted[8],save_mounted[8];
static uint32_t selected_backend=NP_FILE_BACKEND_ATA;
/* Zero inherits the game backend, preserving initial/post-reset defaults. */
static uint32_t selected_save_backend;
static uint32_t selected_device;
static int mmce_save_states;
static int native_storage;
/* The POPS header digest stays in the request. The backing CUE layout has
 * its own identity, checked through remount and bridge initialization. */
static unsigned char cue_layout_identity[20];
static int cue_layout_measured;
int np_file_probe_only;
/* The POPSLoader ATA transport reports its BDM name as "mass". The
 * bootstrap SDK ATA transport reports "ata"; keep the two sessions apart. */
static const char *storage_driver(uint32_t backend) {
    return native_storage && backend==NP_FILE_BACKEND_ATA?"mass":np_file_backend_driver(backend);
}
static int load(const char *name,const unsigned char *bytes,unsigned size,const char *args,unsigned length) {
    int result=-1;
    np_startup_operationf("Load IOP module: %s",name);
    storage_trace("PSXCORE file-module=%s phase=begin\n",name);
    int id=SifExecModuleBuffer((void *)bytes,size,length,args,&result);
    storage_trace("PSXCORE file-module=%s id=%d result=%d\n",name,id,result);
    np_startup_context("Module %s: ID=%d result=%d",name,id,result);
    int resident=result==0 || (!strcmp(name,"mmceman") && result==2); /* MODULE_REMOVABLE_END */
    if(id<0 || !resident)np_startup_error("storage-module-load");else np_startup_done();
    return id<0 || !resident?-1:0;
}
#define LOAD(name) do { if(load(#name,name##_irx,size_##name##_irx,NULL,0))return -1; } while(0)
#if NP_MMCE_FILE
static int wait_for_mmce(uint32_t device) {
    const char *root=np_file_mmce_root(device);
    char path[8];
    snprintf(path,sizeof(path),"%s/",root);
    np_startup_operation("Open the requested MMCE slot");
    np_startup_context("%s physical slot %u",root,(unsigned)device+1);
    for(unsigned attempt=0;attempt<8;++attempt) {
        if(fileXioDevctl(root,NP_MMCEMAN_PING,NULL,0,NULL,0)>=0) {
            int fd=fileXioDopen(path);
            if(fd>=0 && fileXioDclose(fd)>=0){np_startup_done();return 0;}
        }
        if(attempt+1<8)usleep(100000);
    }
    storage_trace("PSXCORE mmce-slot-unavailable root=%s\n",root);
    np_startup_error("mmce-slot-unavailable");
    return -1;
}
#endif
static int storage_init(int reset,int pops);
int np_file_storage_init_pops(void) {
    /* Called only after the final, verified POPS IOP reset. The initial
     * storage environment is discarded and must not supply this pointer. */
    LOAD(psxcore_nativegate);
    return storage_init(0,1);
}
int np_file_storage_init(int reset) {
    return storage_init(reset,0);
}
static int storage_init(int reset,int pops) {
    native_storage=pops;
    uint32_t save_backend=selected_save_backend?selected_save_backend:selected_backend;
    int mmce=NP_MMCE_FILE && selected_backend==NP_FILE_BACKEND_MMCE && save_backend==NP_FILE_BACKEND_MMCE;
    if(!mmce && ((selected_backend!=NP_FILE_BACKEND_ATA && selected_backend!=NP_FILE_BACKEND_USB) ||
       (save_backend!=NP_FILE_BACKEND_ATA && save_backend!=NP_FILE_BACKEND_USB)))return -1;
    if(reset) {
        unsigned i;
        np_startup_begin(3,"Submit initial IOP reset");
        for(i=0;i<300 && !SifIopReset("",0);++i)usleep(10000);
        if(i==300){np_startup_error("storage-iop-reset-submit-timeout");return -1;}
        np_startup_done();np_startup_operation("Synchronize initial IOP reset");
        for(i=0;i<300 && !SifIopSync();++i)usleep(10000);
        if(i==300){np_startup_error("storage-iop-reset-sync-timeout");return -1;}
        np_startup_done();np_startup_operation("Reinitialize RPC after initial reset");
        SifInitRpc(0);
        np_startup_done();
    }
    if(reset) {
        np_startup_begin(4,"Enable initial IOP module loading");
        int patched=sbv_patch_enable_lmb();
        storage_trace("PSXCORE file-storage=lmb-patch result=%d\n",patched);
        np_startup_context("sbv_patch_enable_lmb result=%d",patched);
        if(patched<0){np_startup_error("storage-lmb-patch");return -1;}
        np_startup_done();
    }
#if NP_MMCE_FILE
    if(mmce) {
        if(pops) {
            LOAD(poweroff);
            LOAD(psxcore_iomanx);
            /* The shared bridge imports BDM for ATA/USB; MMCE mounts no BDM device. */
            LOAD(bdm);
        } else LOAD(iomanX);
        LOAD(fileXio);
        LOAD(sio2man);
        if(load("mmceman",psxcore_mmce_file_irx,size_psxcore_mmce_file_irx,NULL,0))return -1;
    } else
#endif
    if(pops) {
        /* The POPS image reset discards the launcher's power-button module.
         * Install its CDVD interrupt chain before native storage is exposed. */
        LOAD(poweroff);
        /* Unchanged POPSLoader BDMA pairs: native mass registration first,
         * backend second. Never apply the SDK legacy-IOMAN takeover here. */
        if(selected_backend!=save_backend) {
            np_startup_error("native-storage-mixed-backend-unimplemented");return -1;
        }
        if(selected_backend==NP_FILE_BACKEND_USB){LOAD(bdma_usb_fs);LOAD(bdma_usb_bd);}
        else {LOAD(bdma_ata_fs);LOAD(bdma_ata_bd);LOAD(psxcore_powerbutton);}
        LOAD(psxcore_iomanx);LOAD(psxcore_massproxy);LOAD(fileXio);
    } else {
        LOAD(iomanX);LOAD(fileXio);LOAD(bdm);LOAD(bdmfs_fatfs);
        if(selected_backend==NP_FILE_BACKEND_ATA || save_backend==NP_FILE_BACKEND_ATA){LOAD(ps2dev9);LOAD(ata_bd);}
        if(selected_backend==NP_FILE_BACKEND_USB || save_backend==NP_FILE_BACKEND_USB){LOAD(usbd);LOAD(usbmass_bd);}
    }
    storage_trace("PSXCORE file-storage=filexio-init-begin\n");
    if(reset)np_startup_begin(5,"Initialize fileXio storage service");
    else np_startup_operation("Initialize fileXio after POPS reset");
    int initialized=fileXioInit();
    storage_trace("PSXCORE file-storage=filexio-init result=%d\n",initialized);
    np_startup_context("fileXioInit result=%d",initialized);
    if(initialized<0){np_startup_error("storage-filexio-init");return -1;}
    np_startup_done();
#if NP_MMCE_FILE
    if(mmce)return wait_for_mmce(selected_device);
#endif
    np_startup_operation("Discover mounted storage volumes");
    for(unsigned i=0;i<50;++i) {
        for(unsigned unit=0;unit<10;++unit) {
            char root[9];snprintf(root,sizeof(root),"mass%u:/",unit);
            int fd=fileXioDopen(root);
            if(fd>=0){int e=fileXioDclose(fd);storage_trace("PSXCORE file-storage=mounted unit=%u close=%d\n",unit,e);
                np_startup_context("Mounted mass%u: close=%d",unit,e);
                if(e<0)np_startup_error("storage-volume-close");else np_startup_done();return e<0?-1:0;}
        }
        usleep(100000);
    }
    np_startup_error("storage-volume-discovery-timeout");return -1;
}
void np_file_storage_exit(void){fileXioExit();}
static int join(char *out,size_t size,const char *root,const char *relative) {
    int n=snprintf(out,size,"%s%s",root,relative);
    return n<0 || (size_t)n>=size?-1:0;
}
static int absent(int result){return result==-2 || result==-4;}
static int read_all(int fd,void *buffer,unsigned count) {
    unsigned done=0;
    while(done<count) {
        int n=fileXioRead(fd,(unsigned char *)buffer+done,count-done);
        if(n<=0 || (unsigned)n>count-done)return -1;
        done+=(unsigned)n;
    }
    return 0;
}
static int read_at(int fd,uint32_t offset,void *buffer,unsigned count) {
    return fileXioLseek64(fd,offset,SEEK_SET)!=offset || read_all(fd,buffer,count)?-1:0;
}
static int serial_read_at(void *context,uint32_t offset,void *buffer,unsigned count)
{
    return read_at(*(const int *)context,offset,buffer,count);
}
static int image_device(int fd,const NpFileLaunchRequest *request)
{
    /* A validated mmceN: path addresses the SIO2 slot directly. CUE backing
     * paths are relative to that same root. BDM ioctls only apply to massN:. */
    if(NP_MMCE_FILE && request->disc.backend==NP_FILE_BACKEND_MMCE)return 0;
    char driver[8]={0};
    uint32_t device=UINT32_MAX;
    return fileXioIoctl2(fd,USBMASS_IOCTL_GET_DRIVERNAME,NULL,0,driver,sizeof(driver))<0 ||
        fileXioIoctl2(fd,USBMASS_IOCTL_GET_DEVICE_NUMBER,NULL,0,&device,sizeof(device))<0 ||
        !memchr(driver,0,sizeof(driver)) || strcmp(driver,storage_driver(request->disc.backend)) ||
        device!=request->disc.device;
}
static int mmce_open_sized(const char *path,uint32_t *bytes) {
    int fd=fileXioOpen(path,FIO_O_RDONLY,0);
    if(fd>=0) {
        int64_t size=fileXioLseek64(fd,0,SEEK_END);
        if(size>0 && size<=INT32_MAX && fileXioLseek64(fd,0,SEEK_SET)==0) {
            *bytes=(uint32_t)size;
            return fd;
        }
        fileXioClose(fd);
    }
    char error[137];
    snprintf(error,sizeof(error),"%s\n%.105s",fd<0?"mmce-file-open":"mmce-file-size-or-seek",path);
    np_startup_error(error);
    return fd<0?fd:-1;
}
static int cue_open_backing(void *context,const char *path,uint32_t *bytes)
{
    const NpFileLaunchRequest *request=context;
    if(NP_MMCE_FILE && request->disc.backend==NP_FILE_BACKEND_MMCE)return mmce_open_sized(path,bytes);
    iox_stat_t st;
    if(fileXioGetStat(path,&st)<0 || !FIO_S_ISREG(st.mode) || st.hisize || !st.size ||
       st.size>INT32_MAX)return -1;
    int fd=fileXioOpen(path,FIO_O_RDONLY,0);
    if(fd<0)return fd;
    if(image_device(fd,context)) {
        fileXioClose(fd);
        return -1;
    }
    *bytes=st.size;
    return fd;
}
static int cue_close_backing(void *context,int fd)
{
    (void)context;
    return fileXioClose(fd);
}
static int cue_seek_backing(void *context,int fd,uint32_t offset)
{
    (void)context;
    return fileXioLseek64(fd,offset,SEEK_SET)==offset ? 0 : -1;
}
static int cue_read_backing(void *context,int fd,void *buffer,unsigned bytes)
{
    (void)context;
    return fileXioRead(fd,buffer,bytes);
}
static int mmce_cue_size(void *context,int fd,uint32_t bytes) {
    (void)context;
    return fileXioLseek64(fd,0,SEEK_END)!=bytes;
}
static const char *inspect_cue(const char *path,NpFileLaunchRequest *request,int initial,
    unsigned char header[NP_FILE_HEADER_HASH_BYTES])
{
    static const NpCueIo io={cue_open_backing,cue_close_backing,cue_seek_backing,cue_read_backing};
    NpCue *cue=malloc(sizeof(*cue));
    if(!cue)return "cue-memory";
    int mmce=NP_MMCE_FILE && request->disc.backend==NP_FILE_BACKEND_MMCE;
    const char *error=np_cue_open_with_size_check(cue,path,&io,request,mmce?mmce_cue_size:NULL);
    if(!error && np_cue_read(cue,0,header,NP_FILE_HEADER_HASH_BYTES)!=NP_FILE_HEADER_HASH_BYTES)
        error="cue-header-read";
    if(!error) {
        char serial[16]={0};
        unsigned char header_sha1[20];
        NpSha1 hash;
        np_sha1_init(&hash);
        np_sha1_update(&hash,header,NP_FILE_HEADER_HASH_BYTES);
        np_sha1_final(&hash,header_sha1);
        int dashed;
        np_cue_serial(cue,serial,&dashed);
        if(np_cue_close(cue)<0)error="cue-bin-close";
        if(!error && !initial && (request->image_bytes!=cue->image_bytes ||
            memcmp(request->header_sha1,header_sha1,sizeof(header_sha1)) ||
            strcmp(request->serial,serial) ||
            (cue_layout_measured && memcmp(cue_layout_identity,cue->identity,sizeof(cue_layout_identity)))))
            error="file-image-changed";
        if(!error && initial) {
            request->image_bytes=cue->image_bytes;
            memcpy(request->header_sha1,header_sha1,sizeof(request->header_sha1));
            memcpy(request->serial,serial,sizeof(request->serial));
        }
        if(!error) {
            memcpy(cue_layout_identity,cue->identity,sizeof(cue_layout_identity));
            cue_layout_measured=1;
        }
    }
    free(cue);
    return error;
}
/* Fixed-size header and bounded ISO metadata only. No full-image hash or
 * per-game metadata sidecar is required before or after the IOP reset. */
#if NP_STARTUP_DIAGNOSTICS
static char inspect_context[137];
#endif
static const char *inspect(const char *path,NpFileLaunchRequest *r,int initial) {
    iox_stat_t before,after;unsigned char head[NP_FILE_HEADER_HASH_BYTES];
    const int mmce=NP_MMCE_FILE && r->disc.backend==NP_FILE_BACKEND_MMCE;
    const int cue=np_cue_filename(path);
    uint64_t bytes;
    int fd;
    if(mmce) {
        if(cue)return inspect_cue(path,r,initial,head);
        uint32_t size;
        fd=mmce_open_sized(path,&size);
        if(fd<0)return "file-image-open";
        bytes=size;
        if(!initial && bytes!=r->image_bytes) {
            fileXioClose(fd);
            return "file-image-changed";
        }
    } else {
        memset(&before,0,sizeof(before));
#if NP_STARTUP_DIAGNOSTICS
        snprintf(inspect_context,sizeof(inspect_context),"%.68s",path);
#endif
        np_startup_context("%.68s",path);
        int status=fileXioGetStat(path,&before);
        if(status<0 || !FIO_S_ISREG(before.mode)) {
#if NP_STARTUP_DIAGNOSTICS
            snprintf(inspect_context,sizeof(inspect_context),"%.68s\nGetStat=%d mode=%08x",path,status,(unsigned)before.mode);
#endif
            np_startup_context("%s",inspect_context);
            return status<0?"file-image-stat":"file-image-not-regular";
        }
        if(cue)return inspect_cue(path,r,initial,head);
        bytes=((uint64_t)before.hisize<<32)|before.size;
        if(bytes>INT32_MAX)return "file-image-size";
        if(!initial && bytes!=r->image_bytes)return "file-image-changed";
        fd=fileXioOpen(path,FIO_O_RDONLY,0);
        if(fd<0)return "file-image-open";
    }
    const char *error=NULL;
    if(read_all(fd,head,sizeof(head)))error="file-image-header-read";
    if(!error)error=np_vcd_check(head,sizeof(head),bytes,NULL);
    if(!error && image_device(fd,r))error="file-image-device";
    char actual_serial[16]={0};unsigned char actual_header[20];
    if(!error) {
        NpSha1 header;np_sha1_init(&header);np_sha1_update(&header,head,sizeof(head));np_sha1_final(&header,actual_header);
        int dashed;
        np_disc_serial(serial_read_at,&fd,bytes,actual_serial,&dashed);
        /* Older requests left the serial empty for dashed boot filenames. */
        int serial_differs=strcmp(actual_serial,r->serial) && (r->serial[0] || !dashed);
        if(!initial && (memcmp(actual_header,r->header_sha1,20) || serial_differs))error="file-image-changed";
    }
    if(mmce && !error && fileXioLseek64(fd,0,SEEK_END)!=(int64_t)bytes)error="file-image-changed";
    if(fileXioClose(fd)<0 && !error)error="file-image-close";
    if(!mmce && !error && (fileXioGetStat(path,&after)<0 || after.size!=before.size || after.hisize!=before.hisize ||
        memcmp(after.mtime,before.mtime,sizeof(before.mtime))))error="file-image-changed";
    if(!error && initial) {
        r->image_bytes=bytes;memcpy(r->header_sha1,actual_header,20);memcpy(r->serial,actual_serial,16);
    }
    return error;
}
static int card(const char *path) {
    unsigned char head[128];
    int fd;
    if(NP_MMCE_FILE && selected_backend==NP_FILE_BACKEND_MMCE) {
        uint32_t size;
        fd=mmce_open_sized(path,&size);
        if(fd>=0 && size!=NP_FILE_CARD_BYTES){fileXioClose(fd);return -1;}
    } else {
        iox_stat_t st;int e=fileXioGetStat(path,&st);
        if(e<0)return e;
        if(!FIO_S_ISREG(st.mode) || st.hisize || st.size!=NP_FILE_CARD_BYTES)return -1;
        fd=fileXioOpen(path,FIO_O_RDONLY,0);
    }
    if(fd<0)return fd;
    int e=read_all(fd,head,sizeof(head));int closed=fileXioClose(fd);
    return e || closed<0 || !np_file_card_header_valid(head,sizeof(head))?-1:0;
}
static int root_valid(const char *root) {
    return root && strlen(root)==6 && !strncmp(root,"mass",4) && root[4]>='0' && root[4]<='9' && root[5]==':';
}
/* The pinned SDK supports these two metadata ioctls on directory handles:
 * FIL and DIR start with FFOBJID, and only obj.fs->pdrv is consulted. */
static const char *root_metadata(const char *root,NpFileEndpoint *endpoint) {
    if(!root_valid(root))return "file-volume-root";
    char path[9],driver[8]={0};uint32_t device=UINT32_MAX;
    snprintf(path,sizeof(path),"%s/",root);
    int fd=fileXioDopen(path);if(fd<0)return "file-volume-open";
    int e=fileXioIoctl2(fd,USBMASS_IOCTL_GET_DRIVERNAME,NULL,0,driver,sizeof(driver));
    if(e>=0)e=fileXioIoctl2(fd,USBMASS_IOCTL_GET_DEVICE_NUMBER,NULL,0,&device,sizeof(device));
    int closed=fileXioDclose(fd);
    np_startup_context("%s: driver=%.7s device=%u; wanted %s device=%u",root,driver,
        (unsigned)device,storage_driver(endpoint->backend),(unsigned)endpoint->device);
    if(e<0 || closed<0 || !memchr(driver,0,sizeof(driver)) ||
       strcmp(driver,storage_driver(endpoint->backend)) || device>1)return "file-volume-device";
    endpoint->device=device;
    return NULL;
}
static const char *root_check(const char *root,const NpFileEndpoint *endpoint) {
    NpFileEndpoint actual=*endpoint;
    const char *error=root_metadata(root,&actual);
    return error?error:actual.device!=endpoint->device?"file-volume-device":NULL;
}
#if NP_MMCE_FILE
static const char *mmce_volume_read(const char *root,unsigned char id[16]) {
    char path[64];
    NpFileVolumeMarker marker;
    if(join(path,sizeof(path),root,NP_FILE_VOLUME_MARKER))return "file-volume-path";

    /* Check the open file directly. MMCE metadata can fail independently of
     * read/seek, and some firmware reports an error on a read at EOF. */
    int fd=fileXioOpen(path,FIO_O_RDONLY,0);
    if(fd<0) {
        storage_trace("PSXCORE marker open path=%s result=%d\n",path,fd);
        return "mmce-marker-open: check /POPS/PSXCORE.VOLUME on the MMCE SD";
    }
    const char *error=NULL;
    int64_t bytes=fileXioLseek64(fd,0,SEEK_END);
    if(bytes<0)error="mmce-marker-seek-end";
    else if(bytes!=(int64_t)sizeof(marker))error="mmce-marker-size: PSXCORE.VOLUME must be 64 bytes";
    else if(fileXioLseek64(fd,0,SEEK_SET)!=0)error="mmce-marker-seek-start";
    else if(read_all(fd,&marker,sizeof(marker)))error="mmce-marker-read";
    int closed=fileXioClose(fd);
    if(!error && closed<0)error="mmce-marker-close";
    if(error)return error;
    return np_file_volume_marker_check(&marker,sizeof(marker),id);
}
#endif
static const char *volume_read(const char *root,unsigned char id[16]) {
#if NP_MMCE_FILE
    if(selected_backend==NP_FILE_BACKEND_MMCE)return mmce_volume_read(root,id);
#endif
    char path[64];iox_stat_t st;NpFileVolumeMarker marker;unsigned char extra;
    memset(id,0,16);snprintf(path,sizeof(path),"%s/POPS",root);
    int parent=fileXioGetStat(path,&st);
    if(absent(parent))return "file-volume-id-missing";
    if(parent<0 || !FIO_S_ISDIR(st.mode))return "file-volume-directory";
    if(join(path,sizeof(path),root,NP_FILE_VOLUME_MARKER))return "file-volume-path";
    int e=fileXioGetStat(path,&st);
    if(absent(e))return "file-volume-id-missing";
    if(e<0 || !FIO_S_ISREG(st.mode) || st.hisize || st.size!=sizeof(marker))return "file-volume-marker-stat";
    int fd=fileXioOpen(path,FIO_O_RDONLY,0);if(fd<0)return "file-volume-marker-open";
    e=read_all(fd,&marker,sizeof(marker));if(!e && fileXioRead(fd,&extra,1)!=0)e=-1;
    int closed=fileXioClose(fd);if(e || closed<0)return "file-volume-marker-read";
    return np_file_volume_marker_check(&marker,sizeof(marker),id);
}
static const char *volume_check(const char *root,unsigned char id[16]) {
    unsigned char actual[16];const char *error=volume_read(root,actual);
    if(error) {
        if(!strcmp(error,"file-volume-id-missing") && !np_file_volume_id_present(id))return NULL;
        return error;
    }
    if(np_file_volume_id_present(id) && memcmp(id,actual,16))return "file-volume-id-mismatch";
    memcpy(id,actual,16);return NULL;
}
/* massN belongs to the frontend's previous IOP session. Resolve the initial
 * read by the explicit endpoint and optional volume ID before inspecting it.
 * Never use a different physical device merely because the filename exists. */
static const char *select_initial_once(NpFileLaunchRequest *r,char selected[NP_FILE_PATH_BYTES+8]) {
    unsigned matches=0,endpoints=0;
    NpFileLaunchRequest chosen;
    char chosen_path[NP_FILE_PATH_BYTES+8]={0};
    const char *failure=NULL;
#if NP_STARTUP_DIAGNOSTICS
    char failure_context[137]={0};
#endif
    for(unsigned i=0;i<10;++i) {
        char root[8],path[NP_FILE_PATH_BYTES+8];
        snprintf(root,sizeof(root),"mass%u:",i);
        if(root_check(root,&r->disc))continue;
        ++endpoints;
        NpFileLaunchRequest candidate=*r;
        /* A supplied ID disambiguates partitions before touching their VCDs. */
        if(np_file_volume_id_present(r->disc_volume)) {
            const char *error=volume_check(root,candidate.disc_volume);
            if(error){
                failure=error;
#if NP_STARTUP_DIAGNOSTICS
                snprintf(failure_context,sizeof(failure_context),"Volume %s did not match selected ID",root);
#endif
                continue;
            }
        }
        if(join(path,sizeof(path),root,r->disc_path))return "file-image-path";
        const char *error=inspect(path,&candidate,1);
        if(error) {
            /* Preserve a substantive failure over another absent filename. */
            if(!failure || !strcmp(failure,"file-image-stat")) {
                failure=error;
#if NP_STARTUP_DIAGNOSTICS
                memcpy(failure_context,inspect_context,sizeof(failure_context));
#endif
            }
            continue;
        }
        error=volume_check(root,candidate.disc_volume);
        if(error)return error;
        if(++matches>1)return "file-image-volume-ambiguous";
        chosen=candidate;memcpy(chosen_path,path,strlen(path)+1);
    }
    if(matches!=1) {
        if(!endpoints)return "file-image-endpoint-not-found";
#if NP_STARTUP_DIAGNOSTICS
        if(failure_context[0])np_startup_context("%s",failure_context);
#endif
        return failure?failure:"file-image-not-found-or-changed";
    }
    *r=chosen;memcpy(selected,chosen_path,strlen(chosen_path)+1);
    np_startup_context("%.68s\nResolved after storage reset",selected);
    return NULL;
}
static const char *select_initial(NpFileLaunchRequest *r,char selected[NP_FILE_PATH_BYTES+8]) {
    const char *error=NULL;
    for(unsigned attempt=0;attempt<50;++attempt) {
        error=select_initial_once(r,selected);
        if(!error || (strcmp(error,"file-image-endpoint-not-found") && strcmp(error,"file-image-stat")))return error;
        /* Discovery of any mass volume does not mean the selected one is ready.
         * This bounds retries only; synchronous filesystem calls may block. */
        if(attempt+1<50)usleep(100000);
    }
    return error;
}
static const char *cards(const NpFileLaunchRequest *r) {
    if(np_file_probe_only)return NULL;
    char path[NP_FILE_PATH_BYTES+16];iox_stat_t st;
    for(unsigned i=0;i<2;++i) {
#if NP_MMCE_READONLY
        if (i == 0 && card0_source != CARD0_FILE)
            continue;
#endif
        if(join(path,sizeof(path),save_mounted,r->cards[i]))return "file-save-path";
        int e=card(path);
        if(e)return absent(e)?"file-save-card-missing":"file-save-card-invalid";
        if(NP_MMCE_FILE && r->saves.backend==NP_FILE_BACKEND_MMCE) {
            if(NP_MMCE_VMC_WRITE && strlen(r->cards[i])+sizeof(".np0.ok")>UINT8_MAX)
                return "mmce-vmc-path-too-long";
            continue;
        }
        static const char *const suffix[]={".bak",".new"};
        for(unsigned j=0;j<2;++j) {
            snprintf(path,sizeof(path),"%s%s%s",save_mounted,r->cards[i],suffix[j]);
            if(!absent(fileXioGetStat(path,&st)))return "file-save-recovery-required";
        }
        snprintf(path,sizeof(path),"%s%s.prev",save_mounted,r->cards[i]);e=card(path);
        if(e && !absent(e))return "file-save-previous-invalid";
    }
    return NULL;
}
static const char *storage_contract(const NpFileLaunchRequest *r) {
    const char *error=np_file_launch_check(r,sizeof(*r),NULL);if(error)return error;
    const NpFileLaunchRequest *f=r;
    int mmce=NP_MMCE_FILE && f->disc.backend==NP_FILE_BACKEND_MMCE && f->saves.backend==NP_FILE_BACKEND_MMCE;
    if(!mmce && ((f->disc.backend!=NP_FILE_BACKEND_ATA && f->disc.backend!=NP_FILE_BACKEND_USB) ||
       (f->saves.backend!=NP_FILE_BACKEND_ATA && f->saves.backend!=NP_FILE_BACKEND_USB)))return "file-storage-backend-unimplemented";
    if(mmce && f->saves.required!=NP_FILE_DISC_CAPS &&
       (!NP_MMCE_VMC_WRITE || f->saves.required!=NP_FILE_SAVE_CAPS))
        return "mmce-file-save-commit-unavailable";
    uint32_t save_backend=selected_save_backend?selected_save_backend:selected_backend;
    if(f->disc.backend!=selected_backend || f->saves.backend!=save_backend)return "file-storage-backend-mismatch";
    if((f->disc.required|f->saves.required)&~NP_FILE_SAVE_CAPS)return "file-storage-capabilities-unavailable";
    return NULL;
}
#if NP_MMCE_FILE
static const char *mmce_locate(NpFileLaunchRequest *r,int initial) {
    mounted[0]=save_mounted[0]=0;
    const char *root=np_file_mmce_root(r->disc.device);
    if(!root || r->saves.device!=r->disc.device)return "mmce-save-slot-mismatch";
    char path[NP_FILE_PATH_BYTES+8];
    if(join(path,sizeof(path),root,r->disc_path))return "file-image-path";

    const char *error=volume_check(root,r->disc_volume);
    if(error)return error;
    if(!np_file_volume_id_present(r->disc_volume))return "mmce-volume-marker-required";
    if(np_file_volume_id_present(r->save_volume) && memcmp(r->disc_volume,r->save_volume,16))
        return "mmce-save-volume-mismatch";
    memcpy(r->save_volume,r->disc_volume,16);
    error=inspect(path,r,initial);
    if(!error)error=volume_check(root,r->disc_volume);
    if(!error)error=storage_contract(r);
    if(error)return error;

    strcpy(mounted,root);
    strcpy(save_mounted,root);
    error=cards(r);
    if(error)mounted[0]=save_mounted[0]=0;
    return error;
}
#endif
static const char *save_discover(const NpFileLaunchRequest *r) {
    save_mounted[0]=0;
    if(!np_file_volume_id_present(r->save_volume)) {
        if(r->disc.backend!=r->saves.backend || r->disc.device!=r->saves.device)return "file-launch-volume-identities";
        memcpy(save_mounted,mounted,sizeof(save_mounted));return NULL;
    }
    unsigned matches=0;
    for(unsigned i=0;i<10;++i) {
        char root[8];unsigned char id[16];snprintf(root,sizeof(root),"mass%u:",i);
        if(root_check(root,&r->saves) ||
           volume_read(root,id) || memcmp(id,r->save_volume,16))continue;
        if(++matches>1){save_mounted[0]=0;return "file-save-volume-ambiguous";}
        memcpy(save_mounted,root,sizeof(save_mounted));
    }
    return matches==1?NULL:"file-save-volume-not-found-or-changed";
}
static const char *locate(NpFileLaunchRequest *r,const char *checked_path) {
    mounted[0]=save_mounted[0]=0;
    const char *error=storage_contract(r);if(error)return error;
    NpFileLaunchRequest *f=r;
    unsigned matches=0,identity_matches=0;unsigned char selected_id[16]={0};
    for(unsigned i=0;i<10;++i) {
        char root[8],path[NP_FILE_PATH_BYTES+8];unsigned char id[16];snprintf(root,sizeof(root),"mass%u:",i);
        if(root_check(root,&f->disc))continue;
        const char *marker_error=volume_read(root,id);
        if(np_file_volume_id_present(r->disc_volume) && (marker_error || memcmp(id,r->disc_volume,16)))continue;
        if(np_file_volume_id_present(r->disc_volume) && ++identity_matches>1){mounted[0]=0;return "file-image-volume-ambiguous";}
        if(join(path,sizeof(path),root,f->disc_path))return "file-image-path";
        /* The selected path was already inspected in this storage session.
         * Other mounts and all post-reset discovery still get checked. */
        if(!checked_path || strcmp(path,checked_path)) {
            error=inspect(path,f,0);if(error)continue;
        }
        if(marker_error && strcmp(marker_error,"file-volume-id-missing")){mounted[0]=0;return marker_error;}
        if(++matches>1){mounted[0]=0;return "file-image-volume-ambiguous";}
        memcpy(mounted,root,sizeof(mounted));memcpy(selected_id,id,16);
    }
    if(matches!=1)return "file-image-not-found-or-changed";
    /* Unbound requests acquire an existing marker on first verification. */
    if(!np_file_volume_id_present(r->disc_volume) && np_file_volume_id_present(selected_id)) {
        memcpy(r->disc_volume,selected_id,16);memcpy(r->save_volume,selected_id,16);
    }
    error=save_discover(r);
    if(error){mounted[0]=save_mounted[0]=0;return error;}
    storage_trace("PSXCORE file-image=header-checked full-scan=no root=%s saves-root=%s bytes=%u serial=%s volume-id=%s\n",mounted,save_mounted,
        (unsigned)f->image_bytes,f->serial[0]?f->serial:"unidentified",np_file_volume_id_present(r->disc_volume)?"verified":"unbound");
    return NULL;
}
#if NP_CD_SWAP
/* Binary frontend output only; legacy single-disc requests keep their ABI. */
#include "psxcore_discset.h"
#if NP_CD_SWAP
#include "cdswap.h"
#include "cdswap_runtime.h"
static const char *prepare_swap(const NpFileDiscSet *set) {
    memset(&np_cd_swap,0,sizeof(np_cd_swap));
    memset(np_cd_swap_tocs,0,sizeof(np_cd_swap_tocs));
    if(set->count<2)return "disc-swap-count";
    for(unsigned slot=0;slot<set->count;++slot) {
        const NpFileDiscEntry *entry=np_file_disc_entry(set,slot);
        char path[NP_FILE_PATH_BYTES+8];unsigned char header[NP_FILE_HEADER_HASH_BYTES];
        if(!entry || join(path,sizeof(path),mounted,entry->path))return "disc-swap-path";
        int fd=fileXioOpen(path,FIO_O_RDONLY,0);if(fd<0)return "disc-swap-open";
        int error=read_all(fd,header,sizeof(header));int closed=fileXioClose(fd);
        if(error || closed<0 || np_file_disc_entry_check(entry,header,sizeof(header)))return "disc-swap-header";
        memcpy(np_cd_swap_tocs[slot],header,1024);np_cd_swap.sectors[slot]=entry->sectors;
    }
    np_cd_swap.magic=NP_CD_SWAP_MAGIC;np_cd_swap.version=1;np_cd_swap.bytes=sizeof(np_cd_swap);
    np_cd_swap.count=set->count;
#if NP_IGR_DISC_MENU
    np_cd_swap.initial=set->initial;
#endif
    np_cd_swap.ready=1;
    return NULL;
}
#endif
static char disc_set_path[NP_FILE_PATH_BYTES];
static NpFileDiscSet launch_disc_set;
#endif
/* Rediscover the selected image in the newly initialized native mass stack.
 * Match its measured identity across the IOP reset.
 * Exactly one match is required; saves keep their path/marker constraints. */
static const char *reopen_once(NpFileLaunchRequest *r) {
    NpFileLaunchRequest chosen;unsigned matches=0;char checked[NP_FILE_PATH_BYTES+8]={0};
    const char *failure="file-image-not-found-or-changed";
    for(unsigned unit=0;unit<10;++unit) {
        char root[8],path[NP_FILE_PATH_BYTES+8];snprintf(root,sizeof(root),"mass%u:",unit);
        NpFileLaunchRequest candidate=*r;
        if(root_metadata(root,&candidate.disc))continue;
        if(volume_check(root,candidate.disc_volume))continue;
        if(join(path,sizeof(path),root,r->disc_path))return "file-image-path";
        const char *error=inspect(path,&candidate,0);
        if(error){if(strcmp(error,"file-image-stat"))failure=error;continue;}
        if(++matches>1)return "file-image-volume-ambiguous";
        if(r->disc.backend==r->saves.backend && r->disc.device==r->saves.device &&
           !memcmp(r->disc_volume,r->save_volume,16))candidate.saves.device=candidate.disc.device;
        chosen=candidate;strcpy(checked,path);
    }
    if(matches!=1)return failure;
    if(np_file_volume_id_present(r->save_volume) &&
       memcmp(r->disc_volume,r->save_volume,16)) {
        unsigned saves=0;
        for(unsigned unit=0;unit<10;++unit) {
            char root[8];unsigned char id[16];snprintf(root,sizeof(root),"mass%u:",unit);
            NpFileEndpoint endpoint=chosen.saves;
            if(root_metadata(root,&endpoint) || volume_read(root,id) || memcmp(id,r->save_volume,16))continue;
            if(++saves>1)return "file-save-volume-ambiguous";
            chosen.saves=endpoint;
        }
        if(saves!=1)return "file-save-volume-not-found-or-changed";
    }
    const char *error=locate(&chosen,checked);
    if(!error)error=cards(&chosen);
    if(!error)*r=chosen;
    return error;
}
const char *np_file_reopen(NpFileLaunchRequest *r) {
#if NP_MMCE_FILE
    if(r->disc.backend==NP_FILE_BACKEND_MMCE) {
        np_startup_operation("Revalidate MMCE volume, image and cards after POPS reset");
        return mmce_locate(r,0);
    }
#endif
    np_startup_operation("Open selected PS1 image through native mass storage");
    mounted[0]=save_mounted[0]=0;const char *error=NULL;
    for(unsigned attempt=0;attempt<50;++attempt) {
        error=reopen_once(r);
        if(!error || strcmp(error,"file-image-not-found-or-changed"))break;
        if(attempt+1<50)usleep(100000);
    }
    if(error)mounted[0]=save_mounted[0]=0;
    else {
        char path[NP_FILE_PATH_BYTES+8];snprintf(path,sizeof(path),"%s%s",mounted,r->disc_path);
        np_startup_selection(np_file_backend_driver(r->disc.backend),r->disc.device,
            np_file_backend_driver(r->saves.backend),r->saves.device,r->environment,path);
    }
    return error;
}
static uint32_t backend_number(const char *name) {
    if(!strcmp(name,"ata"))return NP_FILE_BACKEND_ATA;
    if(!strcmp(name,"usb"))return NP_FILE_BACKEND_USB;
    if(NP_MMCE_FILE && !strcmp(name,"mmce"))return NP_FILE_BACKEND_MMCE;
    return 0;
}
static int device_number(const char *number,uint32_t *out) {
    if((number[0]!='0' && number[0]!='1') || number[1])return 0;
    *out=(uint32_t)(number[0]-'0');return 1;
}
int np_file_disc_set_selected(void) {
#if NP_CD_SWAP
    return disc_set_path[0]!=0;
#else
    return 0;
#endif
}
const char *np_file_prepare(int argc,char **argv,NpFileLaunchRequest *r) {
#if NP_MMCE_READONLY
    card0_source = CARD0_FILE;
#endif
#if NP_CD_SWAP
    disc_set_path[0]=0;
#endif
    np_file_probe_only=0;mounted[0]=save_mounted[0]=0;
    mmce_save_states=0;
    np_file_launch_init(r);selected_backend=NP_FILE_BACKEND_ATA;selected_save_backend=0;
    cue_layout_measured=0;
    const char *selected=NULL,*request_path=NULL,*save_root=NULL;
    char resolved_selected[NP_FILE_PATH_BYTES+8];
    int overrides=0,backend_seen=0,device_seen=0,save_backend_seen=0,save_device_seen=0;
    int disc_id_seen=0,save_id_seen=0,card_seen[2]={0},mmce_readonly=0;
    for(int i=1;i<argc;++i) {
        if(!strcmp(argv[i],"--file") && i+1<argc && !selected && !request_path)selected=argv[++i];
#if NP_CD_SWAP
        else if(!strcmp(argv[i],"--disc-set") && i+1<argc && !disc_set_path[0]) {
            const char *p=argv[++i];
            if(!np_file_path_valid(p,sizeof(disc_set_path),1))return "disc-set-path";
            strcpy(disc_set_path,p);
        }
#endif
        else if(!strcmp(argv[i],"--file-request") && i+1<argc && !selected && !request_path)request_path=argv[++i];
        else if(!strcmp(argv[i],"--probe-synthetic"))np_file_probe_only=1;
#if NP_MMCE_FILE
        else if(!strcmp(argv[i],"--mmce-readonly") && !mmce_readonly)mmce_readonly=1;
#if NP_STATE_MENU
        else if(!strcmp(argv[i],"--mmce-save-states") && !mmce_save_states)mmce_save_states=1;
#endif
#endif
#if NP_MMCE_READONLY
        else if(!strcmp(argv[i],"--mmce-card0-readonly") && card0_source == CARD0_FILE)card0_source=CARD0_MMCE;
        else if(!strcmp(argv[i],"--physical-card0-readonly") && card0_source == CARD0_FILE)card0_source=CARD0_PHYSICAL;
        else if(!strcmp(argv[i],"--mmce-card0-write") && card0_source == CARD0_FILE)card0_source=CARD0_MMCE_WRITE;
        else if(!strcmp(argv[i],"--physical-card0-write") && card0_source == CARD0_FILE)card0_source=CARD0_PHYSICAL_WRITE;
#endif
        else if((!strcmp(argv[i],"--card0") || !strcmp(argv[i],"--card1")) && i+1<argc) {
            unsigned slot=argv[i][6]-'0';
            if(card_seen[slot]++)return "file-launch-arguments";
            const char *path=argv[++i];if(!np_file_card_path_valid(path))return "file-launch-card-paths";
            strcpy(r->cards[slot],path);overrides=1;
        } else if(!strcmp(argv[i],"--backend") && i+1<argc && !backend_seen) {
            backend_seen=1;selected_backend=backend_number(argv[++i]);if(!selected_backend)return "file-storage-backend-unimplemented";
        } else if(!strcmp(argv[i],"--save-backend") && i+1<argc && !save_backend_seen) {
            save_backend_seen=1;selected_save_backend=backend_number(argv[++i]);if(!selected_save_backend)return "file-storage-backend-unimplemented";
        } else if(!strcmp(argv[i],"--device") && i+1<argc && !device_seen) {
            device_seen=1;overrides=1;if(!device_number(argv[++i],&r->disc.device))return "file-endpoint-device";
        } else if(!strcmp(argv[i],"--save-device") && i+1<argc && !save_device_seen) {
            save_device_seen=1;overrides=1;if(!device_number(argv[++i],&r->saves.device))return "file-endpoint-device";
        } else if(!strcmp(argv[i],"--save-volume") && i+1<argc && !save_root) {
            save_root=argv[++i];overrides=1;
        } else if(!strcmp(argv[i],"--volume-id") && i+1<argc && !disc_id_seen) {
            disc_id_seen=1;overrides=1;if(!np_file_volume_id_parse(argv[++i],r->disc_volume))return "file-volume-id-format";
        } else if(!strcmp(argv[i],"--save-volume-id") && i+1<argc && !save_id_seen) {
            save_id_seen=1;overrides=1;if(!np_file_volume_id_parse(argv[++i],r->save_volume))return "file-volume-id-format";
        } else if(!strcmp(argv[i],"--license")){r->options.mode=NP_COMPAT_CUSTOM;r->options.enable|=NP_FIX_LICENSE;overrides=1;}
        else if(!strcmp(argv[i],"--adaptive-audio") || !strcmp(argv[i],"--no-adaptive-audio")) {
            r->options.mode=NP_COMPAT_CUSTOM;
            if(!strcmp(argv[i],"--adaptive-audio")) {
                r->options.enable|=NP_FIX_ADAPTIVE_AUDIO;
                r->options.disable&=~NP_FIX_ADAPTIVE_AUDIO;
            } else {
                r->options.disable|=NP_FIX_ADAPTIVE_AUDIO;
                r->options.enable&=~NP_FIX_ADAPTIVE_AUDIO;
            }
            overrides=1;
        }
        else if(!strcmp(argv[i],"--code-validation") || !strcmp(argv[i],"--no-code-validation")) {
            r->options.mode=NP_COMPAT_CUSTOM;
            if(!strcmp(argv[i],"--code-validation")) {
                r->options.enable|=NP_FIX_CODE_VALIDATION;
                r->options.disable&=~NP_FIX_CODE_VALIDATION;
            } else {
                r->options.disable|=NP_FIX_CODE_VALIDATION;
                r->options.enable&=~NP_FIX_CODE_VALIDATION;
            }
            overrides=1;
        }
        else if(!strcmp(argv[i],"--hdtv-fix") || !strcmp(argv[i],"--no-hdtv-fix")) {
            r->options.mode=NP_COMPAT_CUSTOM;
            if(!strcmp(argv[i],"--hdtv-fix")) {
                r->options.enable|=NP_FIX_HDTV;
                r->options.disable&=~NP_FIX_HDTV;
            } else {
                r->options.disable|=NP_FIX_HDTV;
                r->options.enable&=~NP_FIX_HDTV;
            }
            overrides=1;
        }
        else return "file-launch-arguments";
    }
    r->disc.backend=selected_backend;r->saves.backend=selected_save_backend?selected_save_backend:selected_backend;
    if(!save_device_seen && r->saves.backend==r->disc.backend)r->saves.device=r->disc.device;
    selected_device=r->disc.device;
    if((!selected && !request_path) || (request_path && overrides))return "file-launch-arguments";
#if NP_MMCE_FILE
    if(r->disc.backend==NP_FILE_BACKEND_MMCE) {
        if(!selected || !device_seen)return "mmce-explicit-device-required";
        const char *root=np_file_mmce_root(r->disc.device);
        if(!root || strncmp(selected,root,6) || !np_file_image_path_valid(selected+6,sizeof(r->disc_path)))
            return "mmce-disc-path-slot-mismatch";
        if(r->saves.backend!=NP_FILE_BACKEND_MMCE || r->saves.device!=r->disc.device ||
           (save_root && strcmp(save_root,root)))return "mmce-save-slot-mismatch";
#if NP_MMCE_READONLY
        if(card0_source!=CARD0_FILE)return "mmce-streaming-requires-file-cards";
#endif
        if(np_file_disc_set_selected())return "mmce-disc-set-unavailable";
        if(!mmce_readonly && !NP_MMCE_VMC_WRITE)return "mmce-file-save-commit-unavailable";
        r->saves.required=mmce_readonly?NP_FILE_DISC_CAPS:NP_FILE_SAVE_CAPS;
        strcpy(r->disc_path,selected+6);
    } else
#endif
    if(mmce_readonly || mmce_save_states || r->saves.backend==NP_FILE_BACKEND_MMCE || (save_root && !root_valid(save_root)))
        return "file-volume-root";
#if NP_MMCE_READONLY
    if (card0_source != CARD0_FILE && (request_path || np_file_probe_only || np_file_disc_set_selected() || card_seen[0]))
        return "card-snapshot-conflicting-options";
#endif
    if(!np_file_card_pair_valid(r->cards))return "file-launch-card-paths";
    if(np_file_endpoint_check(&r->disc,0) || np_file_endpoint_check(&r->saves,1))return "file-endpoint-device";
    np_startup_selection(np_file_backend_driver(r->disc.backend),r->disc.device,
        np_file_backend_driver(r->saves.backend),r->saves.device,r->environment,selected?selected:request_path);
    np_startup_done();
    if(np_file_storage_init(1))return "file-storage-init";
    np_startup_begin(6,"Locate VCD, validate identity and memory cards");
#if NP_MMCE_FILE
    if(r->disc.backend==NP_FILE_BACKEND_MMCE) {
        const char *error=mmce_locate(r,1);
        if(!error)np_startup_done();
        return error;
    }
#endif
    if(request_path) {
        int fd=fileXioOpen(request_path,FIO_O_RDONLY,0);if(fd<0)return "file-request-open";
        unsigned char extra;int e=read_all(fd,r,sizeof(*r));
        if(!e && fileXioRead(fd,&extra,1)!=0)e=-1;
        int closed=fileXioClose(fd);if(e || closed<0)return "file-request-read";
        const char *error=np_file_launch_check(r,sizeof(*r),NULL);if(error)return error;
        np_startup_selection(np_file_backend_driver(r->disc.backend),r->disc.device,
            np_file_backend_driver(r->saves.backend),r->saves.device,r->environment,r->disc_path);
    } else {
        if(strlen(selected)<8 || strncmp(selected,"mass",4) || selected[4]<'0' || selected[4]>'9' || selected[5]!=':' ||
           strlen(selected+6)>=sizeof(r->disc_path) || !np_file_image_path_valid(selected+6,sizeof(r->disc_path)))return "file-image-path";
        memcpy(r->disc_path,selected+6,strlen(selected+6)+1);
        np_startup_operation("Resolve selected PS1 image after storage reset");
        np_startup_context("%s",selected);
        const char *error=select_initial(r,resolved_selected);if(error)return error;
        selected=resolved_selected;
        np_startup_selection(np_file_backend_driver(r->disc.backend),r->disc.device,
            np_file_backend_driver(r->saves.backend),r->saves.device,r->environment,selected);
        np_startup_done();np_startup_operation("Validate disc and save volume identities");
        char disc_root[8]={0};memcpy(disc_root,selected,6);
        error=volume_check(disc_root,r->disc_volume);if(error)return error;
        if(save_root) {
            if(!np_file_volume_id_present(r->disc_volume))return "file-launch-volume-identities";
            /* Explicit marker IDs survive remounts; save_discover below resolves
             * that volume rather than trusting the old --save-volume hint. */
            if(!np_file_volume_id_present(r->save_volume)) {
                error=root_check(save_root,&r->saves);if(error)return error;
                error=volume_check(save_root,r->save_volume);if(error)return error;
            }
            if(!np_file_volume_id_present(r->save_volume))return "file-launch-volume-identities";
        } else if(!save_id_seen)memcpy(r->save_volume,r->disc_volume,16);
    }
    np_startup_done();np_startup_operation("Resolve selected storage volumes");
    const char *error=locate(r,selected);
    if(!error){np_startup_done();np_startup_operation("Check selected memory cards");error=cards(r);}
    if(error)mounted[0]=save_mounted[0]=0;
    else np_startup_done();
    return error;
}
const char *np_file_runtime_path(const NpFileLaunchRequest *r,const char *name,char *out,size_t size) {
    int n=snprintf(out,size,"%s%s/%s",mounted,r->runtime_root,name);
    return !mounted[0] || n<0 || (size_t)n>=size?"file-runtime-path":NULL;
}
int np_file_read_asset(const NpFileLaunchRequest *r,const char *name,void *target,unsigned bytes,const unsigned char expected[32]) {
    char path[160];iox_stat_t st;
    if(np_file_runtime_path(r,name,path,sizeof(path))){np_startup_error("asset-path");return -1;}
    np_startup_operationf("Check asset size: %s",name);
    np_startup_context("%s",path);
    int fd;
    if(NP_MMCE_FILE && r->disc.backend==NP_FILE_BACKEND_MMCE) {
        uint32_t size;
        fd=mmce_open_sized(path,&size);
        if(fd>=0 && size!=bytes){fileXioClose(fd);np_startup_error("asset-size");return -1;}
    } else {
        int status=fileXioGetStat(path,&st);
        if(status<0){np_startup_context("%s stat=%d",path,status);np_startup_error("asset-stat");return -1;}
        if(st.hisize || st.size!=bytes){np_startup_context("%s size=%u:%u expected=%u",name,(unsigned)st.hisize,(unsigned)st.size,bytes);np_startup_error("asset-size");return -1;}
        np_startup_done();np_startup_operationf("Open asset: %s",name);
        fd=fileXioOpen(path,FIO_O_RDONLY,0);
    }
    if(fd<0){np_startup_context("%s open=%d",path,fd);np_startup_error("asset-open");return -1;}
    np_startup_done();np_startup_operationf("Read asset: %s",name);
    unsigned done=0;int result=0;
    while(done<bytes) {
        unsigned chunk=bytes-done;if(chunk>65536)chunk=65536;
        np_startup_context("%s read=%u/%u",name,done,bytes);
        result=fileXioRead(fd,(unsigned char *)target+done,chunk);
        if(result<=0 || (unsigned)result>chunk)break;
        done+=(unsigned)result;
    }
    if(done!=bytes){np_startup_context("%s read=%u/%u result=%d",name,done,bytes,result);np_startup_error("asset-read");}
    else {np_startup_done();np_startup_operationf("Close asset: %s",name);}
    int closed=fileXioClose(fd);
    if(done!=bytes)return -1;
    if(closed<0){np_startup_context("%s close=%d",name,closed);np_startup_error("asset-close");return -1;}
    np_startup_done();np_startup_operationf("Verify SHA-256: %s",name);
    unsigned char hash[32];np_boot_sha256(target,bytes,hash);
    if(memcmp(hash,expected,32)){np_startup_error("asset-hash");return -1;}
    return 0;
}
#if NP_MMCE_READONLY
static const char *read_card_snapshot(void)
{
    np_startup_operation("Read and validate the selected 128 KiB PS1 card");
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        int fd = fileXioOpen(NP_MMCE_CARD_PATH, FIO_O_RDONLY, 0);
        if (fd < 0)
            break;
        int header = read_all(fd, card_snapshot, 128);
        int body = header ? -1 : read_all(fd, card_snapshot + 128, sizeof(card_snapshot) - 128);
        int closed = fileXioClose(fd);
        if (header) {
            usleep(250000);
            continue;
        }
        if (body || closed < 0 || !np_file_card_header_valid(card_snapshot, 128))
            break;

        unsigned char directory[16 * 128] __attribute__((aligned(64)));
        fd = fileXioOpen(NP_MMCE_CARD_PATH, FIO_O_RDONLY, 0);
        if (fd < 0)
            break;
        int reread = read_all(fd, directory, sizeof(directory));
        closed = fileXioClose(fd);
        if (reread || closed < 0 || memcmp(card_snapshot, directory, sizeof(directory)))
            return "card-snapshot-directory-changed";
        return NULL;
    }
    return "card-snapshot-read";
}

static int mmce_game_image_digest(unsigned char digest[32])
{
    char path[80];
    snprintf(path, sizeof(path), "mmce1:/MemoryCards/PS1/%s/%s-1.mcd", mmce_game_id, mmce_game_id);
    int fd = fileXioOpen(path, FIO_O_RDONLY, 0);
    if (fd < 0)
        return -1;
    unsigned char extra;
    int valid = !read_all(fd, card_snapshot, sizeof(card_snapshot)) &&
        fileXioRead(fd, &extra, 1) == 0 && np_file_card_header_valid(card_snapshot, 128);
    int closed = fileXioClose(fd);
    if (!valid || closed < 0)
        return -1;
    np_boot_sha256(card_snapshot, sizeof(card_snapshot), digest);
    return 0;
}

static int restore_mmce_ps2_mode(const char *slot)
{
    np_startup_operation("Restore the MMCE adapter to PS2 mode");
    fileXioDevctl(NP_MMCE_CARD_DEVICE, NP_MMCE_CARD_RESET, NULL, 0, NULL, 0);
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        usleep(250000);
        if (fileXioDevctl(slot, NP_MMCEMAN_PING, NULL, 0, NULL, 0) >= 0) {
            storage_trace("PSXCORE MMCE adapter restored to PS2 mode\n");
            return 0;
        }
    }
    return -1;
}

static const char *capture_mmce_snapshot(void)
{
    if (load("mmceman", mmceman_irx, size_mmceman_irx, NULL, 0))
        return "mmce-snapshot-module-load";
    const char *slot = "mmce1:";
    np_startup_operation("Select the PS1 Game ID on physical card slot 2");
    if (fileXioDevctl(slot, NP_MMCEMAN_PING, NULL, 0, NULL, 0) < 0) {
        /* A previous writable session may have left the adapter in PS1 mode. */
        if (fileXioDevctl(NP_MMCE_CARD_DEVICE, NP_MMCE_CARD_PING, NULL, 0, NULL, 0) < 0 ||
            restore_mmce_ps2_mode(slot) < 0)
            return "mmce-slot2-ps2-mode-unavailable";
    }

    unsigned char expected[32];
    if (card0_source == CARD0_MMCE_WRITE && mmce_game_image_digest(expected) < 0)
        return "mmce-game-image-missing-or-invalid";
    np_startup_context("%s, physical slot 2", mmce_game_id);
    storage_trace("PSXCORE MMCE select game=%s physical-slot=2\n", mmce_game_id);

    int selected = fileXioDevctl(slot, NP_MMCEMAN_SET_GAME_ID, mmce_game_id, sizeof(mmce_game_id), NULL, 0);
    const char *error = "mmce-snapshot-game-id";
    if (selected == 0) {
        /* Selection is asynchronous and the firmware briefly disconnects. */
        usleep(750000);
        error = read_card_snapshot();
    }

    if (!error && card0_source == CARD0_MMCE_WRITE) {
        unsigned char actual[32];
        np_boot_sha256(card_snapshot, sizeof(card_snapshot), actual);
        if (!memcmp(actual, expected, sizeof(actual))) {
            storage_trace("PSXCORE MMCE game image verified game=%s channel=1\n", mmce_game_id);
            return NULL;
        }
        error = "mmce-selected-card-image-mismatch";
    }

    return restore_mmce_ps2_mode(slot) < 0 ? "mmce-snapshot-restore-ps2" : error;
}

const char *np_file_capture_card(const NpFileLaunchRequest *r)
{
    if (card0_source == CARD0_FILE)
        return NULL;
    int mmce = card0_uses_mmce_selection();
    if (mmce) {
        if (!r->serial[0])
            return "mmce-snapshot-disc-id-missing";
        /* The VCD parser has checked the canonical AAAA_000.00 spelling. */
        memcpy(mmce_game_id, r->serial, 8);
        mmce_game_id[4] = '-';
        memcpy(mmce_game_id + 8, r->serial + 9, 2);
        mmce_game_id[10] = 0;
    }
    if (card0_writable()) {
        char pending[NP_CARD_SAVE_PATH_BYTES];
        iox_stat_t st;
        np_card_save_path(pending, save_mounted, mmce ? mmce_game_id : NULL, 1);
        int status = fileXioGetStat(pending, &st);
        if (status >= 0)
            return mmce ? "mmce-pending-save-recovery-required" : "ps1-card-pending-save-recovery-required";
        if (!absent(status))
            return "physical-card-save-storage-unavailable";
    }
    if (load("sio2man", sio2man_irx, size_sio2man_irx, NULL, 0) ||
        load("psxcore_cardread", psxcore_cardread_irx, size_psxcore_cardread_irx, NULL, 0))
        return "card-snapshot-module-load";

    const char *error = mmce ? capture_mmce_snapshot() : read_card_snapshot();
    if (!error && card0_source == CARD0_PHYSICAL_WRITE &&
        np_card_has_sector_remaps(card_snapshot + NP_CARD_BAD_SECTOR_OFFSET))
        return "ps1-card-sector-remaps-unsupported";
    if (!error) {
        np_startup_done();
        storage_trace("PSXCORE card snapshot acquired physical-slot=2 bytes=%u source=%s\n",
            (unsigned)sizeof(card_snapshot), mmce ? "mmce" : "ps1");
    }
    return error;
}

static int publish_card_snapshot(void)
{
    NpMmceSnapshotChunk chunk;
    for (chunk.offset = 0; chunk.offset < sizeof(card_snapshot); chunk.offset += sizeof(chunk.data)) {
        memcpy(chunk.data, card_snapshot + chunk.offset, sizeof(chunk.data));
        if (fileXioDevctl("pfs1:", NP_FILE_CTL_MMCE_CHUNK, &chunk, sizeof(chunk), NULL, 0) < 0)
            return -1;
    }
    unsigned char digest[32];
    np_boot_sha256(card_snapshot, sizeof(card_snapshot), digest);
    return fileXioDevctl("pfs1:", NP_FILE_CTL_MMCE_FINISH, digest, sizeof(digest), NULL, 0);
}
#endif

#if NP_IGR_DISPLAY_MENU
int np_file_load_display(NpDisplayProfile *profile) {
    NpDisplayProfile loaded={0};
    int state=fileXioDevctl(NP_DISPLAY_PROFILE_DEVICE,NP_FILE_CTL_DISPLAY_LOAD,NULL,0,
        &loaded,sizeof(loaded));
    if((state!=NP_DISPLAY_READY && state!=NP_DISPLAY_RESTORED) ||
       !np_display_settings_valid(&loaded.settings) ||
       loaded.library_preset>=NP_DISPLAY_CUSTOM)return NP_DISPLAY_UNAVAILABLE;
    *profile=loaded;
    return state;
}
#endif

#if NP_STATE_PROBE || NP_STATE_MENU
static int state_is_rayman(const NpFileLaunchRequest *request) {
    static const unsigned char rayman_header_sha1[20]={
        0x74,0x99,0xdc,0x20,0xef,0x34,0xfd,0xad,0xdd,0xf5,
        0xa7,0x8a,0xeb,0x56,0x19,0x6d,0xb5,0x10,0xa5,0x78
    };
    return request->image_bytes==UINT64_C(618258064) &&
           !memcmp(request->header_sha1,rayman_header_sha1,sizeof(rayman_header_sha1));
}

static void state_disc_identity(const NpFileLaunchRequest *request,unsigned char identity[32]) {
    NpSha256 hash;
    np_sha256_init(&hash);
    np_sha256_update(&hash,request->header_sha1,sizeof(request->header_sha1));
    np_sha256_update(&hash,&request->image_bytes,sizeof(request->image_bytes));
    np_sha256_final(&hash,identity);
}
#endif

#if NP_STATE_MENU
static int hash_cue_state_image(const char *path,const NpFileLaunchRequest *request,NpSha256 *hash) {
    static const NpCueIo io={cue_open_backing,cue_close_backing,cue_seek_backing,cue_read_backing};
    NpCue *cue=malloc(sizeof(*cue));
    if(!cue)return 0;
    int mmce=NP_MMCE_FILE && request->disc.backend==NP_FILE_BACKEND_MMCE;
    const char *error=np_cue_open_with_size_check(cue,path,&io,(void *)request,mmce?mmce_cue_size:NULL);
    int matched=0;
    if(!error) {
        matched=cue->image_bytes==request->image_bytes &&
            !memcmp(cue->identity,cue_layout_identity,sizeof(cue_layout_identity));
        _Alignas(64) unsigned char sample[2048];
        const uint32_t span=cue->image_bytes-sizeof(sample);
        for(unsigned i=1;i<=4 && matched;++i) {
            const uint32_t offset=(span/4*i)&~UINT32_C(2047);
            matched=np_cue_read(cue,offset,sample,sizeof(sample))==sizeof(sample);
            if(matched)np_sha256_update(hash,sample,sizeof(sample));
        }
        if(np_cue_close(cue)<0)matched=0;
    }
    free(cue);
    return matched;
}

int np_file_state_menu_identity(const NpFileLaunchRequest *r,NpStateMenuIdentity *identity) {
#if !NP_STATE_MENU_MULTI_DISC
    if(np_file_disc_set_selected())return 0;
#endif
    if(np_file_probe_only || (r->disc.backend==NP_FILE_BACKEND_MMCE && !mmce_save_states) || !mounted[0] || !save_mounted[0] ||
       r->image_bytes<NP_FILE_HEADER_HASH_BYTES || r->image_bytes>UINT32_MAX)return 0;
    NpSha256 hash;
    np_sha256_init(&hash);
    np_sha256_update(&hash,r->header_sha1,sizeof(r->header_sha1));
    np_sha256_update(&hash,&r->image_bytes,sizeof(r->image_bytes));
    np_sha256_update(&hash,r->serial,sizeof(r->serial));
    np_sha256_update(&hash,r->disc_sha256,sizeof(r->disc_sha256));
    char path[NP_FILE_PATH_BYTES+8];
    if(join(path,sizeof(path),mounted,r->disc_path))return 0;
    if(np_cue_filename(r->disc_path)) {
        if(!cue_layout_measured || !hash_cue_state_image(path,r,&hash))return 0;
        np_sha256_update(&hash,cue_layout_identity,sizeof(cue_layout_identity));
        /* Path identity distinguishes CUE sets whose measured track layouts match. */
        np_sha256_update(&hash,r->disc_path,strlen(r->disc_path));
    } else {
        const int fd=fileXioOpen(path,FIO_O_RDONLY,0);
        if(fd<0)return 0;
        _Alignas(64) unsigned char sample[2048];
        const uint32_t span=(uint32_t)(r->image_bytes-sizeof(sample));
        int result=image_device(fd,r);
        for(unsigned i=1;i<=4 && !result;++i) {
            const uint32_t offset=(span/4*i)&~UINT32_C(2047);
            result=read_at(fd,offset,sample,sizeof(sample));
            if(!result)np_sha256_update(&hash,sample,sizeof(sample));
        }
        const int closed=fileXioClose(fd);
        if(result || closed<0)return 0;
    }
    np_sha256_final(&hash,identity->key);
    state_disc_identity(r,identity->legacy_key);
    identity->rayman=state_is_rayman(r);
    identity->legacy_slot=identity->rayman && !strcmp(mounted,"mass0:") && !strcmp(save_mounted,mounted);
    return 1;
}

int np_file_state_menu_bind(NpStateMenuIdentity *identity) {
    identity->discs=1;
    memset(identity->disc_keys,0,sizeof(identity->disc_keys));
    memcpy(identity->disc_keys[0],identity->key,sizeof(identity->key));
#if NP_CD_SWAP
    if(np_file_disc_set_selected()) {
        if(launch_disc_set.count<2 || launch_disc_set.count>4)return 0;
        identity->discs=launch_disc_set.count;
        identity->rayman=identity->legacy_slot=0;
        NpSha256 set_hash;
        unsigned order[4];
        static const char domain[]="PSXCore checkpoint disc set";
        np_sha256_init(&set_hash);
        np_sha256_update(&set_hash,domain,sizeof(domain));
        np_sha256_update(&set_hash,launch_disc_set.disc_volume,sizeof(launch_disc_set.disc_volume));
        for(unsigned i=0;i<identity->discs;++i) {
            const NpFileDiscEntry *entry=&launch_disc_set.entries[i];
            NpSha256 hash;
            np_sha256_init(&hash);
            np_sha256_update(&hash,launch_disc_set.disc_volume,sizeof(launch_disc_set.disc_volume));
            np_sha256_update(&hash,entry,sizeof(*entry));
            np_sha256_final(&hash,identity->disc_keys[i]);
            unsigned j=i;
            while(j && memcmp(identity->disc_keys[i],identity->disc_keys[order[j-1]],32)<0) {
                order[j]=order[j-1];
                --j;
            }
            order[j]=i;
        }
        for(unsigned i=0;i<identity->discs;++i)
            np_sha256_update(&set_hash,identity->disc_keys[order[i]],32);
        np_sha256_final(&set_hash,identity->key);
    }
#endif
    NpFileStateBinding binding;
    memcpy(binding.game,identity->key,sizeof(binding.game));
    memcpy(binding.discs,identity->disc_keys,sizeof(binding.discs));
    binding.count=identity->discs;
    return fileXioDevctl("pfs1:",NP_FILE_CTL_STATE_BIND,&binding,sizeof(binding),NULL,0)>=0;
}
#endif

#if NP_STATE_PROBE
/* Bind this single diagnostic slot to the actual small synthetic VCD. */
static void state_probe_bind_disc(const NpFileLaunchRequest *request) {
    if(!native_storage || strcmp(mounted,"mass0:") || request->disc.backend!=NP_FILE_BACKEND_USB ||
       request->disc.device)return;
    static const unsigned char crash_header_sha1[20]={
        0xd7,0x00,0xa5,0xdd,0xad,0xeb,0x9b,0x56,0xdd,0x7d,
        0x10,0x93,0x8b,0x55,0x1f,0x78,0x18,0x73,0xf4,0x3d
    };
    const int crash=!strcmp(request->disc_path,"/POPS/CRASH.VCD") &&
       request->image_bytes==UINT64_C(633132112) &&
       !memcmp(request->header_sha1,crash_header_sha1,sizeof(crash_header_sha1));
    if(crash || (!strcmp(request->disc_path,"/POPS/RAYMAN.VCD") && state_is_rayman(request))) {
        state_disc_identity(request,np_state_file_disc_sha256);
        np_state_file_enabled=2;
        storage_trace("PSXCORE checkpoint-file=play-probe disc-identity=header-and-length\n");
        return;
    }
    if(strcmp(request->disc_path,"/POPS/STATE.VCD") ||
       !request->image_bytes || request->image_bytes>8*1024*1024)return;

    int fd=fileXioOpen("mass0:/POPS/STATE.VCD",FIO_O_RDONLY,0);
    if(fd<0)return;
    _Alignas(64) unsigned char buffer[4096];
    NpSha256 hash;
    np_sha256_init(&hash);
    unsigned left=(unsigned)request->image_bytes;
    while(left) {
        const unsigned chunk=left<sizeof(buffer) ? left : sizeof(buffer);
        if(read_all(fd,buffer,chunk))break;
        np_sha256_update(&hash,buffer,chunk);
        left-=chunk;
    }
    const int eof=left ? -1 : fileXioRead(fd,buffer,1);
    const int closed=fileXioClose(fd);
    if(eof || closed<0)return;
    np_sha256_final(&hash,np_state_file_disc_sha256);
    np_state_file_enabled=1;
    storage_trace("PSXCORE checkpoint-file=enabled disc-identity=sha256\n");
}
#endif

const char *np_file_bridge_start(const NpFileLaunchRequest *r) {
    const char *error=storage_contract(r);if(error)return error;
    if(!mounted[0] || !save_mounted[0])return "file-bridge-volume-unverified";
    error=cards(r);if(error)return error;
    const NpFileLaunchRequest *f=r;
    char args[3*NP_FILE_PATH_BYTES+160];unsigned n=0;
    char number[2]={(char)('0'+f->disc.device),0},save_number[2]={(char)('0'+f->saves.device),0},disc_id[33]="-",save_id[33]="-";
    const char *card_mode=NULL;
    const char *card_parameter=NULL;
    if(NP_MMCE_VMC_WRITE && f->saves.backend==NP_FILE_BACKEND_MMCE)
        card_mode=f->saves.required==NP_FILE_SAVE_CAPS?"mmce-vmc-write":"mmce-vmc-readonly";
#if NP_MMCE_READONLY
    else if(card0_source!=CARD0_FILE) {
        card_mode=card0_source==CARD0_MMCE_WRITE?"card0-mmce-write":
                  card0_source==CARD0_PHYSICAL_WRITE?"card0-physical-write":"card0-readonly";
        if(card0_source==CARD0_MMCE_WRITE)card_parameter=mmce_game_id;
    }
#endif
    if(np_file_volume_id_present(r->disc_volume))np_file_volume_id_text(r->disc_volume,disc_id);
    if(np_file_volume_id_present(r->save_volume))np_file_volume_id_text(r->save_volume,save_id);
    const char *values[]={mounted,f->disc_path,f->cards[0],f->cards[1],np_file_backend_driver(f->disc.backend),number,
        save_mounted,np_file_backend_driver(f->saves.backend),save_number,disc_id,save_id,card_mode,card_parameter,
    };
    for(unsigned i=0;i<sizeof(values)/sizeof(*values) && values[i];++i){unsigned length=strlen(values[i])+1;if(length>sizeof(args)-n)return "file-bridge-arguments";memcpy(args+n,values[i],length);n+=length;}
    int cue=np_cue_filename(f->disc_path);
    if(cue && np_file_disc_set_selected())return "cue-disc-set-unsupported";
    if(cue && !cue_layout_measured)return "cue-layout-unverified";
    if(load("psxcore_filebridge",psxcore_filebridge_irx,size_psxcore_filebridge_irx,args,n))return "file-bridge-load";
    if(cue && fileXioDevctl("pfs0:",NP_FILE_CTL_CUE_CHECK,cue_layout_identity,sizeof(cue_layout_identity),NULL,0)<0)
        return "cue-bridge-identity";
#if NP_MMCE_READONLY
    if (card0_source != CARD0_FILE) {
        np_startup_operation("Bind card snapshot to in-game slot 1");
        if (publish_card_snapshot() < 0)
            return "card-snapshot-bridge-transfer";
        storage_trace("PSXCORE card snapshot bound guest-slot=1 read-only=%d\n",
            !card0_writable());
        np_startup_done();
    }
#endif
#if NP_CD_SWAP
    if(disc_set_path[0]) {
        char path[NP_FILE_PATH_BYTES+8];unsigned char binding[32],extra;
        if(join(path,sizeof(path),mounted,disc_set_path))return "disc-set-path";
        int fd=fileXioOpen(path,FIO_O_RDONLY,0);if(fd<0)return "disc-set-open";
        int read_error=read_all(fd,&launch_disc_set,sizeof(launch_disc_set));
        if(!read_error && fileXioRead(fd,&extra,1)!=0)read_error=-1;
        int closed=fileXioClose(fd);if(read_error || closed<0)return "disc-set-read";
        np_file_disc_save_binding(r->cards,r->saves.backend,r->saves.device,r->save_volume,binding);
        error=np_file_disc_set_check(&launch_disc_set,sizeof(launch_disc_set),r->disc_path,r->disc_volume,binding);
        if(error)return error;
        if(fileXioDevctl("pfs0:",NP_FILE_CTL_DISC_SET,&launch_disc_set,sizeof(launch_disc_set),NULL,0)<0)return "disc-set-register";
#if NP_CD_SWAP
        error=prepare_swap(&launch_disc_set);if(error)return error;
        storage_trace("PSXCORE disc-swap=manual targets=%u armed=%u shortcut=L2+R2+Select+direction\n",np_cd_swap.count,np_cd_swap_runtime.enabled);
#endif
        storage_trace("PSXCORE disc-set=registered count=%u initial=%u shared-cards=unchanged\n",launch_disc_set.count,launch_disc_set.initial);
    }
#endif
    if(np_file_probe_only)return NULL;
#if NP_STATE_PROBE
    state_probe_bind_disc(r);
#endif
    if(NP_MMCE_FILE && r->disc.backend==NP_FILE_BACKEND_MMCE && r->saves.required==NP_FILE_DISC_CAPS) {
        storage_trace("PSXCORE file-saves=read-only reason=mmce-readonly\n");
        return NULL;
    }
    uint32_t state[4];
    np_startup_operation("Check bridge save flush and readiness");
    if(fileXioDevctl("pfs1:",NP_FILE_CTL_FLUSH,NULL,0,NULL,0)<0 ||
       fileXioDevctl("pfs1:",NP_FILE_CTL_STATUS,NULL,0,state,sizeof(state))<0 || state[0]!=1 || state[1])return "file-bridge-flush";
    storage_trace("PSXCORE file-saves=ready mode=%s card0=%s card1=%s durability=unverified\n",
        f->saves.backend==NP_FILE_BACKEND_MMCE?"mmce-verified-generations":"sony-shared",f->cards[0],f->cards[1]);
    return NULL;
}
