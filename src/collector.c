/* Reads the engine: a CFW job that runs while a view needs it. */
#include "n57/diag.h"
#include "n57/link.h"
#include "n57/place.h"
#include "n57/storage.h"
#include "n57/control.h"
#include <cicfw/app.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine.h"
static void diag_result(const char *operation,int rc,const N57Response *r)
{
 cfw_log("%s rc=%d nrc=%02X bytes=%u",operation,rc,r->nrc,r->size);
 if(rc<0 && r->size && r->size<=16u){ /* answered, but the value was not accepted: keep it */
  char raw[36];unsigned i;
  for(i=0;i<r->size;i++)sprintf(raw+i*2,"%02X",r->bytes[i]);
  cfw_log("%s rejected value, reply=%s",operation,raw);
 }
}
/* The last failure of each job, for the CSV log. Kept after a success: the log may be turned on later. */
typedef struct {char result[12],request[24];} ReadFault;
static void note_fault(ReadFault *f,N57Log *log,const N57Job *j,int rc,const N57Response *r)
{
 ReadFault now;const N57Step *a=j->step_count==2?&j->steps[1]:&j->read;unsigned i;
 if(rc==1)snprintf(now.result,sizeof now.result,"NRC %02X",r->nrc&255u);
 else strcpy(now.result,rc==2?"no reply":rc<0 && r->size?"bad reply":"failed");
 for(i=0;i<a->size && i<(sizeof now.request-1u)/2u;i++)sprintf(now.request+i*2,"%02X",a->request[i]);
 now.request[i*2]=0;
 if(!strcmp(f->result,now.result) && !strcmp(f->request,now.request))return;
 *f=now;
 if(log->open)n57_log_error(log,cfw_time_ms(),f->result,f->request);
}
/* Log which ECU answered: the diagnosis index only (KWP: with the variant), not the whole reply. */
static void log_identity(const N57Response *r,const char *profile)
{
 unsigned from=r->bytes[0]==0x5a?10u:3u,to=r->bytes[0]==0x5a?16u:6u,i;char hex[16]="";
 for(i=from;i<to && i<r->size;i++)sprintf(hex+(i-from)*2,"%02X",r->bytes[i]);
 cfw_log("ECU index=%s profile=%s",hex,profile);
}
/* Ask for the KWP (1A 80) and UDS (22 F1 50) identification in one session, which stays open on
   success. The shared service finds the route to the ECU. Result as n57_session_query. */
static int identify(N57Session *s,const N57Profile *p,int automatic,N57Response *r,int *kwp)
{
 static const unsigned char req[2][3]={{0x1a,0x80,0},{0x22,0xf1,0x50}},pre[2][3]={{0x5a,0x80,0},{0x62,0xf1,0x50}};
 unsigned protocols=automatic?3u:(p->version==3?1u:2u),k,nrc=0,usual=s->response_ms;int rc=-1,result=2;
 memset(r,0,sizeof *r);
 if(!n57_session_open_car(s,p->target)){
  s->response_ms=1000;
  for(k=0;k<2;k++){
   if(!(protocols&(1u<<k)))continue;
   rc=n57_session_query(s,req[k],k?3u:2u,pre[k],k?3u:2u,r);
   if(rc<=0)break;
   if(rc==1){result=1;nrc=r->nrc;}
  }
  s->response_ms=usual;*kwp=k==0;
  if(rc>0){rc=result;r->nrc=nrc;}
  if(rc)n57_session_close(s);
 }
 cfw_log("identify ECU=%02X rc=%d nrc=%02X %s bytes=%u",p->target,rc,r->nrc,rc?"-":(*kwp?"KWP":"UDS"),r->size);
 return rc;
}
/* Send freshly updated signals right away, then keep sweeping every slot for recovery after backpressure. */
static void publish(const N57Model *m,const char *status,
                    const char *identity,unsigned *cursor,N57Mask *dirty)
{
 unsigned burst,slot;
 const N57Sample *rpm=&m->sample[N57_RPM],*torque=&m->sample[N57_TORQUE];
 int pair=rpm->quality==N57_VALID && torque->quality==N57_VALID &&
          rpm->stamp==torque->stamp && rpm->source==torque->source;
 for(slot=0;*dirty && slot<N57_BOOST;slot++){
  char b[N57_WIRE_MAX];N57Mask clear=N57_BIT(slot);
  if(!(*dirty & clear))continue;
  if(pair && (slot==N57_RPM || slot==N57_TORQUE)){
   snprintf(b,sizeof b,"N57/1 P %.9g %.9g %lu %u",rpm->value,torque->value,(unsigned long)rpm->stamp,rpm->source);
   clear=N57_BIT(N57_RPM)|N57_BIT(N57_TORQUE);
  }else n57_wire_sample(b,sizeof b,slot,&m->sample[slot]);
  if(n57_link_send(N57_TO_VIEW,b))return;
  *dirty&=~clear;
 }
 for(burst=0;burst<8;burst++){
  char b[N57_WIRE_MAX];slot=*cursor;
  if(slot==N57_TORQUE && pair){*cursor=(*cursor+1u)%(N57_BOOST+3u);continue;}
  if(slot==N57_RPM && pair)snprintf(b,sizeof b,"N57/1 P %.9g %.9g %lu %u",rpm->value,torque->value,(unsigned long)rpm->stamp,rpm->source);
  else if(slot<N57_BOOST)n57_wire_sample(b,sizeof b,slot,&m->sample[slot]);
  else if(slot==N57_BOOST)snprintf(b,sizeof b,"N57/1 T %.95s",status);
  else if(slot==N57_BOOST+1 && !m->available)snprintf(b,sizeof b,"N57/1 I %.95s",identity);
  else if(slot==N57_BOOST+1)snprintf(b,sizeof b,"N57/1 CAP %llx %u %.95s",(unsigned long long)m->available,m->secondary,identity);
  else snprintf(b,sizeof b,"N57/1 LOGSTATE %u %u",m->logging,m->log_error);
  if(n57_link_send(N57_TO_VIEW,b))break;
  *cursor=(*cursor+1u)%(N57_BOOST+3u);
 }
}
/* CFW_DATA has a profile the user installed; CFW_ASSET the ones of the app. */
void n57_collect(void *unused)
{
 static N57Model m;static N57Profile profile;static N57Log log;static N57Response response;N57Control control;
 N57Session diag;
 char packet[N57_WIRE_MAX],status[96],identity[96],shown[96]="";
 uint32_t now,last_log=0,last_id=0,due[N57_PROFILE_READS];
 /* Per job: times the ECU answered that it does not have it. Kept while the same ECU answers. */
 unsigned char refused[N57_PROFILE_READS],known[64];unsigned known_size=0;
 /* switched: read the other way (direct or F303) since the profile's own way failed. silent: blocks
    in a row without a usable answer, on an ECU that never gave one. */
 unsigned char switched[N57_PROFILE_READS];unsigned silent=0;static ReadFault fault[N57_PROFILE_READS];
 unsigned block_ok=0,block_mute=0; /* F303 worked once; F303 left without answer */
 /* length: data bytes of each job's own reply, known after its first read. */
 unsigned char length[N57_PROFILE_READS];N57Group group;unsigned group_limit=N57_GROUP_JOBS,group_failures=0;
 N57Mask need=~(N57Mask)0,dirty=0;unsigned page=0,ready=0,valid_profile,next=0,cursor=0,failures=0,retry_ms=0;
 int automatic,loaded;
 (void)unused;
 n57_init(&m,0);m.available=0;memset(&log,0,sizeof log);memset(due,0,sizeof due);memset(refused,0,sizeof refused);
 memset(switched,0,sizeof switched);memset(fault,0,sizeof fault);memset(length,0,sizeof length);
 memset(&group,0,sizeof group);memset(&control,0,sizeof control);
 n57_session_init(&diag);
 strcpy(status,"Falta perfil ECU verificado");strcpy(identity,"Sin identificacion verificada");
 /* A private profile in the data folder, or shipped with the app. */
 loaded=!load_profile(CFW_DATA,"dde.profile",&profile,status,sizeof status) ||
        !load_profile(CFW_ASSET,"dde.profile",&profile,status,sizeof status);
 valid_profile=loaded && profile.verified;
 automatic=valid_profile && profile.target==0x12;
 m.secondary=profile.target==0x13;
 if(!loaded){
  engine_ident_profile(&profile,0x12,1);
  automatic=valid_profile=1;
  strcpy(status,"Identificando ECU");
 }
 cfw_log("profile gate: %s",!loaded?status:(valid_profile?"accepted":"loaded but unverified"));
 if(!valid_profile)strcpy(status,"Falta perfil ECU verificado / no se consulta el motor");
 while(n57_collect_wanted()){
  int n,worked=0;now=cfw_time_ms();
  while(n57_link_recv(N57_TO_COLLECTOR,packet)>0 && n57_collect_wanted()){
   unsigned v,op,arg;unsigned long long wide;int used=0;uint32_t id;
   unsigned bank;
   if(sscanf(packet,"N57/1 PAGE %u %llx %u %n",&v,&wide,&bank,&used)==3 &&
      used && !packet[used] && v<N57_PAGES && bank<=1){
    page=v;need=wide;
    if(bank!=m.secondary){
     unsigned kwp=profile.version==3;retry_ms=0;
     n57_session_close(&diag);
     m.secondary=bank;m.available=0;ready=0;valid_profile=1;automatic=1;dirty=0;
     next=failures=cursor=0;last_id=now-5000u;
     memset(m.sample,0,sizeof m.sample);memset(due,0,sizeof due);
     known_size=0;
     strcpy(identity,"ECU");strcpy(status,"Identificando ECU");
     engine_ident_profile(&profile,0x12u+bank,kwp);
    }
    continue;
   }
   if(sscanf(packet,"N57/1 PAGE %u %llx %n",&v,&wide,&used)==2 && used && !packet[used] && v<N57_PAGES){page=v;need=wide;continue;}
   if(n57_place_read(&m,packet,now))continue;
  n=n57_command_accept(&control,packet,&id,&op,&arg);if(n<0)continue;
   if(n==1){
    if(op==N57_OP_LOG){
     if(!arg){n57_log_close(&log);m.logging=0;}
     else if(!log.open && !n57_log_open(&log,10000000u,100000000u)){
      unsigned j;m.logging=1;
      for(j=0;j<N57_PROFILE_READS;j++)if(fault[j].result[0])n57_log_error(&log,cfw_time_ms(),fault[j].result,fault[j].request);
     }
     else if(!log.open){m.log_error=1;strcpy(status,"Registro desactivado: error de escritura");}
    }else {if(log.open)n57_log_flush(&log);strcpy(status,n57_log_export()?"No se pudieron exportar registros":"Registros exportados a USB / CFW_DATA");}
   }
   snprintf(packet,sizeof packet,"N57/1 A %lu",(unsigned long)id);n57_link_send(N57_TO_VIEW,packet);
  }
  if(!n57_collect_wanted())break;
  if(ready && !diag.opened){
   ready=0;failures=0;last_id=cfw_time_ms();
   /* The last values stay until they expire: a quick reconnection does not blank the screen. */
   strcpy(status,"Conexion ECU perdida / reintentando identificacion");
  }
  if(valid_profile && !ready && (uint32_t)(now-last_id)>=retry_ms){
   int kwp=0;
   int r=identify(&diag,&profile,automatic,&response,&kwp);last_id=cfw_time_ms();
   retry_ms=2000u;
   /* The answer decides the protocol; a matching installed profile is kept. */
   if(!r && automatic && (profile.version==3)!=kwp){engine_ident_profile(&profile,profile.target,kwp);known_size=0;}
   if(r)strcpy(status,r<0?"Servicio de diagnosis no disponible":"Sin respuesta de la ECU / poner contacto");
   else {
    const EngineDef *engine=engine_lookup(&response,profile.target);
    int same=known_size && known_size==response.size && !memcmp(known,response.bytes,known_size);
    if(!same)log_identity(&response,engine?engine->name:"-");
    strcpy(identity,"ECU");
    if(engine)snprintf(identity,sizeof identity,"%s / %s %s",engine->diesel?"DDE":"DME",engine->name,engine->family);
    if(same || engine_select(&profile,&response,engine)){
     if(!same){
      memset(refused,0,sizeof refused);memset(switched,0,sizeof switched);silent=0;
      memset(fault,0,sizeof fault);block_ok=block_mute=0;memset(m.sample,0,sizeof m.sample);
      memset(length,0,sizeof length);memset(&group,0,sizeof group);group_limit=N57_GROUP_JOBS;group_failures=0;dirty=0;
      known_size=response.size<=sizeof known?response.size:0u;memcpy(known,response.bytes,known_size);
     }
     if(!engine)snprintf(identity,sizeof identity,"ECU / %.63s",profile.name);
     m.available=engine_signals(&profile,engine);
     group.defined=0;
     automatic=0;ready=1;strcpy(status,"ECU identificada / valores de solo lectura");
    }else {m.available=0;valid_profile=0;n57_session_close(&diag);strcpy(status,"ECU sin perfil de lectura compatible");}
   }
  }else if(ready){
   unsigned checked,wanted[N57_PROFILE_READS],j,i;
   /* Export-only channels are read just while the CSV log runs. */
   N57Mask readable=m.available|(m.logging?N57_EXPORT_MASK:0);
   /* Read only what is on screen; with the CSV log on every signal is recorded. */
   for(j=0;j<profile.job_count;j++)wanted[j]=0xffffffffu;
   for(i=0;i<profile.count;i++){
    unsigned ms;j=profile.reads[i].job;
    if(refused[j]>=2u || !(readable & N57_BIT(profile.reads[i].signal)) ||
       !(m.logging || (need & N57_BIT(profile.reads[i].signal))))continue;
    ms=n57_interval(profile.reads[i].signal,page);if(ms<wanted[j])wanted[j]=ms;
   }
   for(checked=0;checked<profile.job_count;checked++){
    unsigned at=(next+checked)%profile.job_count,interval=wanted[at];
    if(interval!=0xffffffffu && (uint32_t)(now-due[at])>=interval &&
       n57_group_plan(&profile,at,wanted,length,group_limit,&group)>=2u){
     double values[N57_PROFILE_READS];unsigned char valid[N57_PROFILE_READS];int r;unsigned fresh=!group.defined;uint32_t stamp;
     memset(&response,0,sizeof response);
     r=n57_group_read(&diag,&profile,&group,values,valid,&response);stamp=cfw_time_ms();
     for(i=0;i<group.count;i++)due[group.job[i]]=now;
     next=(at+1u)%profile.job_count;worked=1;
     if(!r){
      failures=group_failures=0;
      for(i=0;i<profile.count;i++)if(valid[i] && (readable>>profile.reads[i].signal&1u)){
       unsigned sig=profile.reads[i].signal;
       if(!n57_sample(&m,sig,values[i],stamp,N57_DIAG) && sig<N57_BOOST)dirty|=N57_BIT(sig);
      }
      break;
     }
     {char operation[40];snprintf(operation,sizeof operation,"group of %u values",group.count);diag_result(operation,r,&response);}
     group.defined=0;
     if(r!=1)failures++;
     /* The ECU may have lost the block or a reply may be missed: once is not a reason to change. */
     if((r==1 && response.nrc!=0x21 && fresh) || (r<0 && diag.opened) || ++group_failures>=2u){
      group_limit/=2u;group_failures=0;
      cfw_log("values per request limited to %u",group_limit<2u?1u:group_limit);
     }
     if(failures>=3u){n57_session_close(&diag);failures=0;} /* identified again in the next turn */
     break;
    }
    if(interval!=0xffffffffu && (uint32_t)(now-due[at])>=interval){
     double values[N57_PROFILE_READS];int r;
     memset(&response,0,sizeof response);
     r=n57_job_read(&diag,&profile,at,values,&response);
     if(profile.jobs[at].step_count)group.defined=0;
     /* Also when the value was out of range: the reply still tells its size. */
     if(diag.opened && (!r || r<0) && response.size>profile.jobs[at].read.prefix_size && response.size<=3u+255u &&
        !memcmp(response.bytes,profile.jobs[at].read.prefix,profile.jobs[at].read.prefix_size))
      length[at]=(unsigned char)(response.size-profile.jobs[at].read.prefix_size);
     {uint32_t stamp=cfw_time_ms();
      due[at]=now;next=(at+1u)%profile.job_count;
      for(i=0;i<profile.count;i++)if(profile.reads[i].job==at && !r && (readable>>profile.reads[i].signal&1u)){
       unsigned sig=profile.reads[i].signal;
       if(!n57_sample(&m,sig,values[i],stamp,N57_DIAG) && sig<N57_BOOST)dirty|=N57_BIT(sig);
      }
     }
     if(r)note_fault(&fault[at],&log,&profile.jobs[at],r,&response);
     else {
      /* This ECU gives the value outside F303 only: a group would fail too. */
      if(switched[at] && !profile.jobs[at].step_count){
       group_limit=1;
       /* F303 got no answer at all: do not wait for the timeouts of the other values. */
       if(block_mute && !block_ok)for(i=0;i<profile.job_count;i++)
        if(!switched[i] && profile.jobs[i].read.request[0]==0x22 && !n57_job_direct(&profile,i))switched[i]=1;
      }else if(profile.jobs[at].step_count && profile.jobs[at].read.request[0]==0x22){block_ok=1;silent=0;}
     }
     {
      int block=profile.jobs[at].step_count && profile.jobs[at].read.request[0]==0x22;
      int no=r==1 && (response.nrc==0x31 || response.nrc==0x11 || response.nrc==0x12 ||
                      ((block || switched[at]) && response.nrc!=0x21));
      if((r==2 || (r<0 && response.size)) && block && !block_ok)silent++;
      if(no || silent>=2u){
       /* The session is fine, so only this job changes. Each job changes its way once. */
       const char *way=block?"trying direct read":"trying dynamic block F303";
       int converted=!switched[at] && !(block?n57_job_direct(&profile,at):n57_job_dynamic(&profile,at));
       if(converted){switched[at]=1;if(block && r!=1)block_mute=1;}
       refused[at]=(unsigned char)(converted?0:refused[at]+1u);silent=0;failures=0;due[at]-=interval;if(converted)next=at;
       cfw_log("diagnostic job %u refused rc=%d nrc=%02X: %s",at,
               r,response.nrc,converted?way:refused[at]<2u?"one more try":"disabled");
       worked=1;break;
      }
     }
     /* r<0 with the session open: answered, but the value is out of range. The link is fine. */
     failures=r && !(r<0 && diag.opened)?failures+1u:0u;if(!r)refused[at]=0;
     if(r && failures<3u){
      char operation[40];snprintf(operation,sizeof operation,"diagnostic job %u (retry)",at);
      diag_result(operation,r,&response);
     }else if(r){failures=0;
      char operation[32];snprintf(operation,sizeof operation,"diagnostic job %u",at);
      diag_result(operation,r,&response);
      n57_session_close(&diag);ready=0;last_id=cfw_time_ms();
      strcpy(status,"Trabajo ECU rechazado / reintentando identificacion");
     }
     worked=1;break;
    }
   }
  }
  if(strcmp(shown,status)){strcpy(shown,status);cfw_log("status: %s",status);}
  now=cfw_time_ms();n57_tick(&m,now);publish(&m,status,identity,&cursor,&dirty);
  if(m.logging && (uint32_t)(now-last_log)>=1000u){
   if(n57_log_write(&log,&m,now)){m.logging=0;m.log_error=1;strcpy(status,"Registro detenido: almacenamiento no disponible");}
   last_log=now;
  }
  /* Back-to-back jobs while any is due; idle polling otherwise. */
  cfw_sleep_ms(worked?2u:20u);
 }
 n57_session_close(&diag);n57_log_close(&log);
}
