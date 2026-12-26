#include "n57/diag.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
int n57_hex(const char *s,unsigned char *out,unsigned cap)
{
 unsigned n=0,v;size_t len=strlen(s);
 if(!len || len%2 || len/2>cap)return -1;
 while(*s){
  char tmp[3];
  if(!isxdigit((unsigned char)s[0]) || !isxdigit((unsigned char)s[1]))return -1;
  tmp[0]=s[0];tmp[1]=s[1];tmp[2]=0;v=(unsigned)strtoul(tmp,NULL,16);
  out[n++]=(unsigned char)v;s+=2;
 }
 return (int)n;
}
int n57_request_allowed(const unsigned char *r,unsigned n,const unsigned char *p,unsigned pn)
{
 unsigned i;
 if(!r || !p || !n || n>N57_REQUEST_BYTES || !pn || pn>16 || p[0]!=(unsigned char)(r[0]+0x40))return 0;
 /* KWP F0: measurements defined for the following local read. The answer to 2C may be
    just 6C F0 (ISO 14230-3), without the mode. */
 if(n==2 && r[0]==0x21 && r[1]==0xf0)return pn==2 && p[1]==0xf0;
 if(r[0]==0x2c && n>=3 && r[1]==0xf0){
  if(n==3 && r[2]==4)return (pn==2 || pn==3) && !memcmp(r+1,p+1,pn-1);
  {
   /* {02 position size id16 01} per value, one after another */
   unsigned at=1;
   if((n-2)%6)return 0;
   for(i=2;i<n;i+=6){
    if(r[i]!=2 || r[i+1]!=at || (r[i+2]!=1 && r[i+2]!=2 && r[i+2]!=4) || r[i+5]!=1)return 0;
    at+=r[i+2];
   }
   return (pn==2 || pn==4) && !memcmp(r+1,p+1,pn-1);
  }
 }
 if(n==3 && r[0]==0x22)return pn==3 && !memcmp(r+1,p+1,2);
 if(n==3 && r[0]==0x19 && r[1]==2)return pn==2 && p[1]==2;
 /* KWP2000 DDE: 2C 10 <id16>... read by identifier -> 6C 10 data; 18 02 FFFF read DTC; 1A 80 ident. */
 if(n>=4 && !(n%2) && r[0]==0x2c && r[1]==0x10)return pn==2 && p[1]==0x10;
 if(n==4 && r[0]==0x18 && r[1]==2)return pn==1; /* 58 NN: byte 1 is the DTC count */
 if(n==2 && r[0]==0x1a && r[1]==0x80)return pn==2 && p[1]==0x80;
 if(n<4 || r[0]!=0x2c || r[2]!=0xf3 || r[3]!=3 || pn!=4 || memcmp(r+1,p+1,3))return 0;
 if(r[1]==3)return n==4;
 if(r[1]!=1 || n<8 || (n-4)%4)return 0;
 for(i=4;i<n;i+=4)if(r[i+2]!=1 || !r[i+3] || r[i+3]>4)return 0;
 return 1;
}
static int parse(const char *text,int external,N57Profile *p,char *error,size_t cap)
{
 char line[512];unsigned fields=0,seen=0;int bad=0;
 memset(p,0,sizeof *p);if(cap)error[0]=0;
 while(text && *text){
  size_t len;unsigned v;char tail;
  len=strcspn(text,"\n");
  if(len>=sizeof line){bad=1;break;}
  memcpy(line,text,len);line[len]=0;text+=len+(text[len]=='\n');
  line[strcspn(line,"\r\n")]=0;
  if(!*line || line[0]=='#')continue;
  if(!strcmp(line,"N57PROFILE 1") || !strcmp(line,"N57PROFILE 2") || !strcmp(line,"N57PROFILE 3")){
   if(fields){bad=1;break;}fields|=1u;p->version=(unsigned)(line[11]-'0');
  }
  else if(!strcmp(line,"dpf 0") && !p->no_dpf)p->no_dpf=1;
  else if(sscanf(line,"target %x %c",&v,&tail)==1){if(fields&2u){bad=1;break;}p->target=v;fields|=2u;}
  else if(sscanf(line,"tester %x %c",&v,&tail)==1){if(fields&4u){bad=1;break;}p->tester=v;fields|=4u;}
  else if(sscanf(line,"verified %u %c",&v,&tail)==1){if(fields&8u){bad=1;break;}p->verified=v;fields|=8u;}
  else if(!strncmp(line,"name ",5)){if(fields&16u || strlen(line+5)>=sizeof p->name){bad=1;break;}strcpy(p->name,line+5);fields|=16u;}
  else if(!strncmp(line,"evidence ",9)){if(fields&32u || strlen(line+9)>=sizeof p->evidence){bad=1;break;}strcpy(p->evidence,line+9);fields|=32u;}
  else if(!strncmp(line,"identity ",9)){
   int n;if(fields&64u){bad=1;break;}n=n57_hex(line+9,p->match,sizeof p->match);
   if(n<4 || memcmp(p->match,p->version==3?"\x5a\x80":"\x62\xf1\x50",p->version==3?2:3)){bad=1;break;}
   p->match_size=(unsigned)n;fields|=64u;
  } else if(!strncmp(line,"provenance ",11) || !strncmp(line,"reference ",10)){
   unsigned char tmp[64];int is_hash=!strncmp(line,"provenance ",11);
   const char *s=line+(is_hash?11:10);unsigned bit=is_hash?128u:256u;
   if(p->version<2 || (fields&bit) || strlen(s)!=(is_hash?64u:40u) || n57_hex(s,tmp,sizeof tmp)<0){bad=1;break;}
   strcpy(is_hash?p->provenance:p->reference,s);fields|=bit;
  } else if(!strncmp(line,"job ",4)){
   unsigned id;char name[64],req[257],pre[33];N57Job *j;int used=0,n;
   if(p->version<2 || p->job_count>=N57_PROFILE_READS ||
      sscanf(line,"job %u %63s %256s %32s %n",&id,name,req,pre,&used)!=4 ||
      !used || line[used] || id!=p->job_count){bad=1;break;}
   j=&p->jobs[p->job_count];strcpy(j->name,name);
   n=n57_hex(req,j->read.request,sizeof j->read.request);if(n<0){bad=1;break;}j->read.size=(unsigned)n;
   n=n57_hex(pre,j->read.prefix,sizeof j->read.prefix);if(n<0){bad=1;break;}j->read.prefix_size=(unsigned)n;
   if((j->read.request[0]!=0x22 && !(p->version==3 && (j->read.request[0]==0x21 ||
      (j->read.request[0]==0x2c && j->read.request[1]==0x10)))) || !n57_request_allowed(j->read.request,j->read.size,j->read.prefix,j->read.prefix_size)){bad=1;break;}
   ++p->job_count;
  } else if(!strncmp(line,"step ",5) || !strncmp(line,"dtc ",4)){
   unsigned id=0;char req[257],pre[33];int used=0,n,is_dtc=!strncmp(line,"dtc ",4);N57Step *a;
   if(p->version<2){bad=1;break;}
   if(is_dtc){
    if((fields&512u) || sscanf(line,"dtc %256s %32s %n",req,pre,&used)!=2){bad=1;break;}
    fields|=512u;a=&p->dtc;
   }else{
    if(sscanf(line,"step %u %256s %32s %n",&id,req,pre,&used)!=3 || id>=p->job_count ||
       p->jobs[id].step_count>=N57_JOB_STEPS){bad=1;break;}
    a=&p->jobs[id].steps[p->jobs[id].step_count++];
   }
   if(!used || line[used]){bad=1;break;}
   n=n57_hex(req,a->request,sizeof a->request);if(n<0){bad=1;break;}a->size=(unsigned)n;
   n=n57_hex(pre,a->prefix,sizeof a->prefix);if(n<0){bad=1;break;}a->prefix_size=(unsigned)n;
   if(a->request[0]!=(is_dtc?(p->version==3?0x18:0x19):0x2c) || (!is_dtc && ((p->version==3)!=(a->request[1]==0xf0))) || !n57_request_allowed(a->request,a->size,a->prefix,a->prefix_size)){bad=1;break;}
  } else if(!strncmp(line,"read ",5) || !strncmp(line,"value ",6) || !strncmp(line,"bit ",4)){
   N57Read *r;char req[33],pre[33];int used=0,n;
   int is_bit=!strncmp(line,"bit ",4),is_value=!strncmp(line,"value ",6) || is_bit;
   if(p->count>=N57_PROFILE_READS){bad=1;break;}r=&p->reads[p->count];
   if(is_value){
    if(is_bit){
     char mask[9];unsigned char mb[4];int k;
     if(sscanf(line,"bit %u %u %u %u %8s %n",&r->signal,&r->job,&r->offset,&r->width,mask,&used)!=5){bad=1;break;}
     n=n57_hex(mask,mb,sizeof mb);if(n<1){bad=1;break;}
     for(k=0;k<n;k++)r->bit_mask=(r->bit_mask<<8)|mb[k];
     if(!r->bit_mask || (r->bit_mask&(r->bit_mask-1u)) ||
        (r->width>0 && r->width<4 && r->bit_mask>=(1u<<(r->width*8)))){bad=1;break;}
     r->scale=1;
    }else if(sscanf(line,"value %u %u %u %u %u %u %lf %lf %n",&r->signal,&r->job,
      &r->offset,&r->width,&r->little,&r->is_signed,&r->scale,&r->add,&used)!=8 || r->job>=p->job_count){bad=1;break;}
    if(p->version<2 || r->job>=p->job_count){bad=1;break;}
    r->size=p->jobs[r->job].read.size;r->prefix_size=p->jobs[r->job].read.prefix_size;
    memcpy(r->request,p->jobs[r->job].read.request,r->size);memcpy(r->prefix,p->jobs[r->job].read.prefix,r->prefix_size);
   }else{
    if(p->version!=1 || sscanf(line,"read %u %32s %32s %u %u %u %u %lf %lf %n",&r->signal,req,pre,
      &r->offset,&r->width,&r->little,&r->is_signed,&r->scale,&r->add,&used)!=9){bad=1;break;}
    n=n57_hex(req,r->request,sizeof r->request);if(n!=3 || r->request[0]!=0x22){bad=1;break;}r->size=(unsigned)n;
    n=n57_hex(pre,r->prefix,sizeof r->prefix);if(n!=3 || !n57_request_allowed(r->request,r->size,r->prefix,(unsigned)n)){bad=1;break;}r->prefix_size=(unsigned)n;
    r->job=p->job_count;p->jobs[p->job_count].read.size=r->size;p->jobs[p->job_count].read.prefix_size=r->prefix_size;
    memcpy(p->jobs[p->job_count].read.request,r->request,r->size);memcpy(p->jobs[p->job_count].read.prefix,r->prefix,r->prefix_size);
    ++p->job_count;
   }
   if(!used || line[used] || !N57_READABLE(r->signal) || (seen&N57_BIT(r->signal)) ||
    !r->width || r->width>4 || r->offset>N57_DIAG_BYTES || r->width>N57_DIAG_BYTES-r->offset ||
    r->offset<r->prefix_size || r->little>1 || r->is_signed>1 || !isfinite(r->scale) || !isfinite(r->add) || r->scale==0){bad=1;break;}
   seen|=N57_BIT(r->signal);++p->count;
  }else {bad=1;break;}
 }
 if(p->version>=2){
  unsigned i,k;
  if((fields&384u)!=384u)bad=1;
  for(i=0;i<p->job_count;i++){
   N57Job *j=&p->jobs[i];unsigned values=0;
   for(k=0;k<p->count;k++)if(p->reads[k].job==i)++values;
   if(!values)bad=1;
   if(p->version==3){
    if(j->read.request[0]==0x21){
     if(j->step_count!=2 || j->steps[0].request[2]!=4 || j->steps[1].request[2]!=2 || j->steps[1].size!=8 || values!=1)bad=1;
     for(k=0;k<p->count;k++)if(p->reads[k].job==i && (p->reads[k].offset!=2 ||
          p->reads[k].width!=j->steps[1].request[4]))bad=1;
    }else if(j->step_count || !memcmp(j->read.request,"\x22\xf3\x03",3))bad=1;
    continue;
   }
   if(!memcmp(j->read.request,"\x22\xf3\x03",3) && j->step_count!=2)bad=1;
   if(j->step_count && (j->step_count!=2 || j->steps[0].request[1]!=3 || j->steps[1].request[1]!=1 ||
      memcmp(j->read.request,"\x22\xf3\x03",3)))bad=1;
  }
 }
 if(bad || (fields&31u)!=31u || !p->target || p->target>255 || !p->tester ||
    p->tester>255 || p->target==p->tester || p->verified>1 ||
    (p->verified && (!(fields&32u) ||
     (p->count ? (external && !(fields&64u)) :
      (p->version!=1 || p->dtc.size || strcmp(p->evidence,"identification-only")))))){
  memset(p,0,sizeof *p);if(cap)snprintf(error,cap,"Perfil invalido o sin evidencia/identidad");return -1;
 }
 return 0;
}
int n57_profile_builtin(const char *text,N57Profile *p)
{
 return parse(text,0,p,NULL,0);
}
int n57_profile_parse(const char *text,N57Profile *p,char *error,size_t cap)
{
 return parse(text,1,p,error,cap);
}
int n57_decode(const N57Read *r,const unsigned char *bytes,unsigned size,double *value)
{
 uint32_t raw=0;double decoded;unsigned i;
 if(!r->width || r->width>4 || r->offset>size || r->width>size-r->offset ||
    r->prefix_size>size || memcmp(bytes,r->prefix,r->prefix_size))return -1;
 for(i=0;i<r->width;i++)raw=(raw<<8)|bytes[r->offset+(r->little?r->width-1-i:i)];
 decoded=(double)raw;
 if(r->bit_mask)decoded=(raw&r->bit_mask)?1.0:0.0;
 else if(r->is_signed && (raw&(1u<<(r->width*8-1)))){
  static const double two_pow[5]={0.0,256.0,65536.0,16777216.0,4294967296.0};
  decoded-=two_pow[r->width];
 }
 decoded=decoded*r->scale+r->add;
 if(!isfinite(decoded) || !N57_READABLE(r->signal))return -1;
 {
  /* Rounded scales overshoot at full range: 65535*0.001526 is 100.007 % at full throttle. */
  double min=n57_definition[r->signal].min,max=n57_definition[r->signal].max,slack=(max-min)*0.001;
  if(decoded<min-slack || decoded>max+slack)return -1;
  if(decoded<min)decoded=min;else if(decoded>max)decoded=max;
 }
 *value=decoded;return 0;
}
