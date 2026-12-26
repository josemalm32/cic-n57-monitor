/* Diagnosis through the shared service of CFW, attached to N57Session through N57TransportOps. The service owns
 * the only MOIP session of the CIC, finds the tester that reaches the engine, paces the requests and discards
 * late replies. */
#include "n57/diag.h"
#include <cicfw/app.h>
#include <string.h>

static void say(const char *what,const CfwCarReply *reply)
{
 cfw_log("[diag] %s%s%.*s",what,reply->size?": ":"",(int)reply->size,(const char*)reply->bytes);
}
static int car_query(void *ctx,unsigned target,const N57Step *steps,unsigned count,unsigned timeout_ms,N57DiagFrame *f)
{
 CfwCarStep step[CFW_CAR_STEPS_MAX];CfwCarReply reply;unsigned i;int rc;
 (void)ctx;
 if(!count || count>CFW_CAR_STEPS_MAX)return -1;
 for(i=0;i<count;i++){step[i].bytes=steps[i].request;step[i].size=steps[i].size;}
 rc=cfw_car_query(target,step,count,0,timeout_ms,&reply);
 if(rc==2)return 0;
 if(rc<0){
  say(reply.nrc==CFW_CAR_NO_SERVICE?"shared diagnosis service not available":"request failed",&reply);
  return reply.nrc==CFW_CAR_MOST?N57_RECEIVE_ERROR:-1;
 }
 if(!reply.size || reply.size>N57_DIAG_BYTES)return -1;
 f->size=reply.size;memcpy(f->bytes,reply.bytes,reply.size);
 return 1;
}
static void car_close(void *ctx){(void)ctx;} /* CFW keeps the connection for every app */
static const N57TransportOps ops={0,0,car_close,car_query};

int n57_session_open_car(N57Session *s,unsigned target)
{
 static char shown[CFW_CAR_REPLY_MAX+1];
 CfwCarReply reply;
 n57_session_close(s);
 if(cfw_car_ready(&reply)){
  say(reply.nrc==CFW_CAR_NO_SERVICE?"shared diagnosis service not available":"open failed",&reply);
  return -1;
 }
 {size_t len=reply.size<sizeof shown-1u?reply.size:sizeof shown-1u;
  if(strlen(shown)!=len || memcmp(shown,reply.bytes,len)){ /* how the route was found, once per change */
   memcpy(shown,reply.bytes,len);shown[len]=0;say("connected",&reply);
  }
 }
 /* The service chooses the tester: only the ECU address matters here. */
 return n57_session_attach(s,&ops,s,target,target==0xf1u?1u:0xf1u);
}
