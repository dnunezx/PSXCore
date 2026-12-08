/* Bounded PS1 disc serial lookup through a caller-supplied byte reader. */
#include "psxcore_cue.h"
#include <string.h>

static uint32_t le32(const unsigned char *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint32_t be32(const unsigned char *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static int iso_sector(NpDiscReadAt read_at, void *context,uint64_t bytes,uint64_t lba,unsigned char data[2048]) {
    uint64_t offset=NP_VCD_DATA_OFFSET+(uint64_t)lba*2352;
    unsigned char raw[2352];
    if(offset>bytes || sizeof(raw)>bytes-offset || read_at(context,(uint32_t)offset,raw,sizeof(raw)))return -1;
    static const unsigned char sync[12]={0,255,255,255,255,255,255,255,255,255,255,0};
    if(memcmp(raw,sync,12))return -1;
    unsigned start=raw[15]==1?16:raw[15]==2?24:0;
    if(!start || (start==24 && ((raw[18]&0x20) || memcmp(raw+16,raw+20,4))))return -1;
    memcpy(data,raw+start,2048);return 0;
}
/* Serial comes from bounded ISO9660 SYSTEM.CNF content, never the filename. */
void np_disc_serial(NpDiscReadAt read_at,void *context,uint64_t bytes,char out[16],int *dashed) {
    unsigned char data[2048],text[4097];out[0]=0;*dashed=0;
    if(iso_sector(read_at,context,bytes,16,data) || data[0]!=1 || memcmp(data+1,"CD001",5) || data[6]!=1)return;
    const unsigned char *record=data+156;
    if(record[0]<34 || !(record[25]&2) || le32(record+2)!=be32(record+6) || le32(record+10)!=be32(record+14))return;
    uint32_t extent=le32(record+2),size=le32(record+10);
    if(!size || size>65536)return;
    for(unsigned block=0;block<(size+2047)/2048;++block) {
        if(iso_sector(read_at,context,bytes,(uint64_t)extent+block,data))return;
        unsigned limit=size-block*2048;if(limit>2048)limit=2048;
        for(unsigned offset=0;offset<limit;) {
            record=data+offset;unsigned n=record[0];if(!n)break;
            if(n<34 || n>limit-offset || record[32]>n-33)return;
            if(record[32]==12 && !memcmp(record+33,"SYSTEM.CNF;1",12) && !(record[25]&2) &&
               le32(record+2)==be32(record+6) && le32(record+10)==be32(record+14)) {
                uint32_t cnf=le32(record+2),length=le32(record+10);
                if(!length || length>4096)return;
                for(unsigned i=0;i<(length+2047)/2048;++i) {
                    unsigned char sector[2048];if(iso_sector(read_at,context,bytes,(uint64_t)cnf+i,sector))return;
                    unsigned take=length-i*2048;if(take>2048)take=2048;
                    memcpy(text+i*2048,sector,take);
                }
                text[length]=0;
                for(unsigned p=0;p+4<length;++p) {
                    if(p && text[p-1]!='\n' && text[p-1]!='\r')continue;
                    while(p<length && (text[p]==' ' || text[p]=='\t'))++p;
                    if(p+4>=length || memcmp(text+p,"BOOT",4))continue;
                    p+=4;while(p<length && (text[p]==' ' || text[p]=='\t'))++p;
                    if(p>=length || text[p++]!='=')return;
                    while(p<length && (text[p]==' ' || text[p]=='\t'))++p;
                    if(p+6>length || memcmp(text+p,"cdrom:",6))return;
                    p+=6;while(p<length && (text[p]=='\\' || text[p]=='/'))++p;
                    unsigned start=p;
                    while(p<length && text[p]!=';' && text[p]!='\r' && text[p]!='\n' && text[p]!=' ') {
                        if(text[p]=='/' || text[p]=='\\')start=p+1;
                        ++p;
                    }
                    if(p-start==11) {
                        char candidate[16]={0};memcpy(candidate,text+start,11);
                        int valid=(candidate[4]=='_' || candidate[4]=='-') && candidate[8]=='.';
                        for(unsigned i=0;i<11;++i)if(i!=4 && i!=8)
                            valid&=i<4?(candidate[i]>='A'&&candidate[i]<='Z'):(candidate[i]>='0'&&candidate[i]<='9');
                        if(valid){*dashed=candidate[4]=='-';candidate[4]='_';memcpy(out,candidate,16);}
                    }
                    return;
                }
                return;
            }
            offset+=n;
        }
    }
}

static int cue_read_at(void *context, uint32_t offset, void *buffer, unsigned bytes)
{
    return np_cue_read(context, offset, buffer, bytes) == (int)bytes ? 0 : -1;
}

void np_cue_serial(NpCue *cue, char out[16], int *dashed)
{
    np_disc_serial(cue_read_at, cue, cue->image_bytes, out, dashed);
}
