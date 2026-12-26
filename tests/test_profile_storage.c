#include "n57/diag.h"
#include "profile_file.h"
#include "n57/storage.h"
#include <cicfw/app.h>
#include "fake_cfw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void put(const char *s){FILE *f=fopen("out/host/test.profile","wb");assert(f);fputs(s,f);fclose(f);}
int main(void){
 N57Profile p;char err[96];N57Read r;double value;N57Model m,n;static N57Log log;
 unsigned char bytes[]={0x62,0x12,0x34,0x2e,0xe0};unsigned i;
 assert(n57_profile_load("profiles/n57-d73-ident.profile",&p,err,sizeof err)==0);
 assert(p.verified && !p.count && !p.dtc.size);
 assert(n57_profile_load("profiles/candidates/dde.profile",&p,err,sizeof err)==0);
 assert(p.verified && p.match_size==60 && p.count && p.dtc.size);
 assert(n57_profile_load("profiles/candidates/dde-kwp.profile",&p,err,sizeof err)<0);
 put("N57PROFILE 1\nname fixture\ntarget 12\ntester f4\nverified 1\nevidence synthetic-test-only\nidentity 62f150010203\nread 0 221234 621234 3 2 0 0 0.25 0\n");
 assert(n57_profile_load("out/host/test.profile",&p,err,sizeof err)==0);
 assert(p.count==1 && p.reads[0].signal==N57_RPM);
 assert(n57_decode(&p.reads[0],bytes,sizeof bytes,&value)==0 && value==3000);
 r=p.reads[0];r.offset=500;assert(n57_decode(&r,bytes,sizeof bytes,&value)<0);
 r=p.reads[0];r.is_signed=1;r.scale=1;r.signal=N57_CORR1;bytes[3]=0xff;bytes[4]=0xff;
 assert(n57_decode(&r,bytes,sizeof bytes,&value)==0 && value==-1);
 {/* Full throttle: 65535*0.001526=100.007 is 100 %; a real excess is still refused. */
  unsigned char full[8];memcpy(full,bytes,sizeof bytes<sizeof full?sizeof bytes:sizeof full);full[3]=full[4]=0xff;
  r=p.reads[0];r.is_signed=0;r.signal=N57_PEDAL;r.scale=0.001526;r.add=0;
  assert(n57_decode(&r,full,sizeof bytes,&value)==0 && value==100.0);
  r.scale=0.00156;assert(n57_decode(&r,full,sizeof bytes,&value)<0);
 }
 put("N57PROFILE 1\nname fixture\ntarget 12\ntester f4\nverified 1\n");
 assert(n57_profile_load("out/host/test.profile",&p,err,sizeof err)<0);
 put("N57PROFILE 1\nname fixture\ntarget 12\ntester f4\nverified 0\nread 0 2e1234 6e1234 3 2 0 0 1 0\n");
 assert(n57_profile_load("out/host/test.profile",&p,err,sizeof err)<0);
 put("N57PROFILE 1\nname fixture\ntarget 12\ntarget 13\ntester f4\nverified 0\n");
 assert(n57_profile_load("out/host/test.profile",&p,err,sizeof err)<0);
 strcpy(fake_folder[CFW_DATA],"out/host/data");strcpy(fake_folder[CFW_USB],"out/host/usb");
 assert(n57_settings_load(&m)<0);
 n57_init(&m,1);m.units_cv=0;m.favorites[0]=N57_RAIL;
 assert(n57_settings_save(&m)==0);
 n57_init(&n,1);assert(n57_settings_load(&n)==0);
 assert(n.units_cv==0 && n.favorites[0]==N57_RAIL && n.demo==1);
 cfw_file_write(CFW_DATA,"settings.ini","N57SETTINGS 1\nunits_cv 1\nfavorites 1 2 3\n",41);assert(!n57_settings_load(&n) && n.units_cv);
 cfw_file_write(CFW_DATA,"settings.ini","N57SETTINGS 1\nunits_cv 1\nfavorites 1 2 3\nx",42);assert(n57_settings_load(&n)<0);
 cfw_file_write(CFW_DATA,"session-00000001.csv","kept",4);              /* a log the index does not know */
 assert(n57_log_open(&log,512,2048)==0 && log.index==2 && cfw_file_size(CFW_DATA,"session-00000001.csv")==4);
 m.place.known=m.place.speed_known=1;m.place.lat=12.5;m.place.lon=-3.25;m.place.speed=87.5;
 for(i=0;i<20;i++){n57_demo(&m,i*1000u);assert(n57_log_write(&log,&m,i*1000u)==0);}
 {char name[32],text[600];long size; /* the position is written until it is too old */
  sprintf(name,"session-%08u.csv",log.index);size=cfw_file_read(CFW_DATA,name,0,text,sizeof text-1);text[size]=0;assert(!strstr(text,",lat,"));
  m.place.stamp=m.place.speed_stamp=19000;assert(!n57_log_write(&log,&m,20000));
  sprintf(name,"session-%08u.csv",log.index);size=cfw_file_read(CFW_DATA,name,0,text,sizeof text-1);text[size]=0;
  assert(strstr(text,"\n20000,lat,12.5000000,deg,2,1\n20000,lon,-3.2500000,deg,2,1\n20000,speed,87.5,km/h,2,1\n"));}
 assert(log.first>2 && cfw_file_size(CFW_DATA,"session-00000001.csv")<0);   /* the oldest goes first */
 assert(n57_log_error(&log,20000u,"NRC 31","2C01F30342010102")==0);
 {char name[32],text[600];const char *last="\n20000,error,NRC 31,2C01F30342010102,0,0\n";long size;unsigned k,total=0;
  sprintf(name,"session-%08u.csv",log.index);n57_log_close(&log);assert(!log.failed);
  assert(n57_log_error(&log,0,"NRC 31","22F303")<0);
  size=cfw_file_read(CFW_DATA,name,0,text,sizeof text-1);assert(size>0);text[size]=0;
  assert(!strncmp(text,"time_ms,signal,",15) && !strcmp(text+size-strlen(last),last));
  for(k=log.first;k<=log.index;k++){sprintf(name,"session-%08u.csv",k);size=cfw_file_size(CFW_DATA,name);assert(size>0 && size<=512);total+=(unsigned)size;}
  assert(total<=2048);
  assert(n57_log_export()==0 && cfw_file_size(CFW_USB,name)==size);
  k=log.index;assert(n57_log_open(&log,512,2048)==0 && log.index==k+1);n57_log_close(&log);}
 {/* Batching: rows written within FLUSH_MS stay buffered until n57_log_flush() or close. */
  char name[32];long sz0,sz1,sz2;
  assert(n57_log_open(&log,100000,1000000)==0);
  sprintf(name,"session-%08u.csv",log.index);
  sz0=cfw_file_size(CFW_DATA,name);
  n57_demo(&m,1000u);assert(n57_log_write(&log,&m,1000u)==0);
  n57_demo(&m,2000u);assert(n57_log_write(&log,&m,2000u)==0);
  sz1=cfw_file_size(CFW_DATA,name);assert(sz1==sz0 && log.used>0);
  assert(n57_log_flush(&log)==0);
  sz2=cfw_file_size(CFW_DATA,name);assert(sz2>sz1 && log.used==0);
  n57_log_close(&log);
 }
 strcpy(fake_folder[CFW_USB],"out/host/missing");assert(n57_log_export()<0);
 strcpy(fake_folder[CFW_DATA],"out/host/missing");assert(n57_log_open(&log,512,2048)<0 && log.failed);
 puts("profile/storage: bounds, signed scales, read-only gate, settings, rotation, export OK");return 0;
}
