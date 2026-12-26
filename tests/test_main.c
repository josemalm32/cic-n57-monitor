/* The app as CFW runs it: menu, BMW pages, graphic view and engine session, with a fake collector and screen. */
#include "n57/link.h"
#include "n57/ui.h"
#include <cicfw/app.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t now=1000;
uint32_t cfw_time_ms(void){return now;}
void cfw_lock(void){}
void cfw_unlock(void){}
void cfw_log(const char *f,...){(void)f;}
static CfwJobFn work,done;static unsigned jobs;
int cfw_job(CfwJobFn w,CfwJobFn d,void *a){(void)a;work=w;done=d;++jobs;return 0;}
int cfw_job_cancelled(void){return 0;}
void n57_collect(void *a){(void)a;}
static char settings[256];static unsigned saves;
static char file[2][512]; /* screens.txt: in the CIC, on the USB drive */
static int screens_file(int w,const char *n){assert(w==CFW_DATA || w==CFW_USB);return !strcmp(n,"screens.txt");}
long cfw_file_size(int w,const char *n){return screens_file(w,n) && file[w==CFW_USB][0]?(long)strlen(file[w==CFW_USB]):-1;}
long cfw_file_read(int w,const char *n,uint32_t o,void *b,uint32_t s)
{
 if(screens_file(w,n)){const char *f=file[w==CFW_USB];assert(!o && s>N57_SCREENS_BYTES);if(!*f)return -1;strcpy(b,f);return (long)strlen(f);}
 if(!settings[0])return -1;
 strncpy(b,settings,s);return (long)strlen(settings);}
int cfw_file_write(int w,const char *n,const void *b,uint32_t s)
{
 assert(w==CFW_DATA);
 if(screens_file(w,n)){memcpy(file[0],b,s);file[0][s]=0;return 0;}
 assert(!strcmp(n,"settings.ini"));memcpy(settings,b,s);settings[s]=0;++saves;return 0;}
int cfw_file_append(int w,const char *n,const void *b,uint32_t s){(void)w;(void)n;(void)b;(void)s;return -1;}
int cfw_file_remove(int w,const char *n){assert(w==CFW_DATA && screens_file(w,n));file[0][0]=0;return 0;}
static char row[32][64],title[64];static unsigned rows,sent,marked,screens,sets,checked;static int full=-1;
static uint32_t features;
uint32_t cfw_hmi_features(void){return features;}
int cfw_hmi_rows(const char *const *r,unsigned n){unsigned i;++sent;rows=n;marked=0;for(i=0;i<n;i++)strcpy(row[i],r[i]);return 0;}
int cfw_hmi_form(const CicFwHmiRowV1 *r,unsigned n){unsigned i;++sent;rows=n;marked=1;for(i=0;i<n;i++)strcpy(row[i],r[i].text);return 0;}
int cfw_hmi_screen(const CicFwHmiScreenV1 *s){++screens;strcpy(title,s->title);return 0;}
int cfw_hmi_options(const CicFwHmiOptionsV1 *o){++sets;checked=o->checked;return 0;}
int cfw_hmi_fullscreen(int on){full=on;return 0;}
/* the graphic view is tested in test_ui.c */
static lv_disp_drv_t driver;static lv_disp_t display={.driver=&driver};static unsigned drawn;static N57Model seen;
lv_disp_t *lv_disp_get_default(void){return &display;}
void lv_timer_set_period(lv_timer_t *t,uint32_t p){(void)t;(void)p;}
int n57_ui_init(N57Ui *u,int w,int h){(void)w;(void)h;u->ease=1;return 0;}
void n57_ui_update(N57Ui *u,const N57Model *m,uint32_t t){(void)u;(void)t;++drawn;seen=*m;}
void n57_ui_fps(N57Ui *u,unsigned t){(void)u;(void)t;}

static const CfwApp *a;static char asked[N57_WIRE_MAX];
static void run(unsigned ms)
{
 char p[N57_WIRE_MAX];
 while(ms>=20){now+=20;ms-=20;a->tick(20);while(n57_link_recv(N57_TO_COLLECTOR,p))strcpy(asked,p);}
}
static void end_job(void){assert(!n57_collect_wanted());done(0);}
static int at(const char *t){unsigned i;for(i=0;i<rows;i++)if(!strcmp(row[i],t))return (int)i;return -1;}
static int press(unsigned k){CicFwKeyEventV1 e;e.struct_size=sizeof e;e.key=k;e.steps=1;e.pressed=1;return a->key(&e);}
int main(void)
{
 unsigned n;
 a=cfw_app_query();assert(!a->start());
 assert(rows==1 && !strcmp(row[0],"Graphic view"));
 features=CICFW_HOST_CAP_HMI_SCREEN;a->language(4);
 assert(rows==5 && !strcmp(row[0],"Vista gr\xc3\xa1""fica"));
 a->language(2);assert(!strcmp(row[1],"Driving") && !strcmp(row[3],"DPF / Petrol") && !strcmp(row[4],"Settings"));
 a->select(5);a->select(-1);assert(!screens && !jobs); /* nothing is asked before a view opens */
 /* A page starts the engine session and follows its values. */
 a->select(1);assert(screens==1 && !strcmp(title,"Driving") && jobs==1 && n57_collect_wanted());
 assert(!strcmp(row[0],"Identifying ECU"));
 run(40);assert(!strncmp(asked,"N57/1 PAGE 0 ",13));
 n57_link_send(N57_TO_VIEW,"N57/1 CAP fffff 0 DDE / test");
 n57_link_send(N57_TO_VIEW,"N57/1 T ECU identificada / valores de solo lectura");
 {char p[80];snprintf(p,sizeof p,"N57/1 P 1500 200 %lu 1",(unsigned long)now);n57_link_send(N57_TO_VIEW,p);}
 run(600);assert(!strcmp(row[0],"RPM: 1500 rpm"));
 n=sent;run(600);assert(sent==n); /* rows go out only when they change */
 /* Covered (camera): nothing is read. Uncovered: the same page and session. */
 a->hmi(CFW_HMI_HIDDEN);run(320);assert(!strcmp(asked,"N57/1 PAGE 4 0 0"));
 a->hmi(CFW_HMI_SHOWN);run(320);assert(!strncmp(asked,"N57/1 PAGE 0 ",13) && strcmp(asked+13,"0 0") && jobs==1);
 /* Back to the list, another page within 20 s: still the same session. */
 a->hmi(CFW_HMI_LIST);assert(!strcmp(row[0],"Graphic view") && rows==5);
 run(10000);a->select(4);assert(!strcmp(title,"Settings") && marked && jobs==1 && sets==2);
 n=saves;a->select(1);assert(saves==n+1 && strstr(settings,"units_cv 0"));
 a->hmi(CICFW_HMI_CHECK);assert(sets==3 && checked);run(40);assert(strstr(asked,"LOG 1") || strstr(asked,"PAGE"));
 a->hmi(CFW_HMI_LIST);run(20100);assert(!n57_collect_wanted());
 /* Asked for again before the collector has ended: it starts over with the settings kept. */
 a->select(2);assert(!strcmp(title,"Engine") || !strcmp(title,"Motor"));assert(jobs==1 && n57_collect_wanted());
 n57_collect_run(0);end_job();assert(jobs==2 && n57_collect_wanted());
 a->hmi(CFW_HMI_LIST);
 /* Graphic view on the same session. */
 a->select(0);assert(full==1);assert(!a->open(0,1280,480));a->visible(1);
 run(100);assert(drawn && !strncmp(asked,"N57/1 PAGE 0 ",13) && jobs==2 && !seen.units_cv);
 assert(press(8)==1 && full==1);press(2);assert(full==1);press(2);assert(full==0); /* detail, then out */
 a->visible(0);a->hmi(CFW_HMI_LIST);n=drawn;run(20100);assert(drawn==n && !n57_collect_wanted());
 end_job();assert(jobs==2);
 a->select(0);a->visible(1);assert(jobs==3);a->visible(0);a->hmi(CFW_HMI_LIST);
 /* Screens of the user. */
 n57_link_send(N57_TO_VIEW,"N57/1 CAP fffff 0 DDE / test");n57_link_send(N57_TO_VIEW,"N57/1 LOGSTATE 1 0");run(40);
 a->select(4);assert(!strcmp(title,"Settings"));
 {
  static const char *none="   no CFW_DATA/n57-monitor/screens.txt",*in="Import screens from USB",*out="Back to the standard screens";
  assert(at(in)>=0 && at(out)<0);a->select(at(in));assert(at(none)==at(in)+1);
  strcpy(file[1],"LIVESCREENS 1\npage \"Track\"\nnumber speed 0 0 2 1\n");
  a->select(at(in));assert(at("   line 3, unknown value")>=0 && !file[0][0] && at(out)<0);
  strcpy(file[1],"LIVESCREENS 1\nalert oil 120\npage \"Track\"\ngauge rpm 0 0 4 5\nnumber coolant 4 0 2 2\nstock engine\nlist \"Mine\"\nvalue oil\nvalue lambda1\n");
  n=saves;a->select(at(in));assert(at("   screens imported")>=0 && !strcmp(file[0],file[1]) && at(out)>=0 && saves==n+1);
  assert(strstr(settings,"limits 0.00 120.00"));
  strcpy(file[1],"broken");a->select(at(in));assert(at("   line 1, not a screens file")>=0 && !strncmp(file[0],"LIVESCREENS",11) && at(out)>=0);
  a->hmi(CFW_HMI_LIST);assert(rows==3 && !strcmp(row[1],"Mine") && !strcmp(row[2],"Settings"));
  a->select(1);assert(!strcmp(title,"Mine") && !strcmp(row[0],"Oil: --") && !strcmp(row[1],"Lambda bank 1: --"));
  run(320);assert(!strcmp(asked,"N57/1 PAGE 1 4 0"));a->hmi(CFW_HMI_LIST);
  a->select(0);a->visible(1);run(320);
  assert(seen.page==N57_PAGES && !strcmp(asked,"N57/1 PAGE 1 7 0")); /* rpm, coolant and the oil alert */
  press(12);run(40);assert(seen.page==N57_ENGINE);press(12);run(40);assert(seen.page==N57_SETTINGS);
  press(11);press(11);run(40);assert(seen.page==N57_PAGES);press(11);run(40);assert(seen.page==N57_SETTINGS);
  a->visible(0);a->hmi(CFW_HMI_LIST);
  /* An active CSV log keeps the collector running past KEEP_MS while hidden. */
  run(20100);assert(n57_collect_wanted());
  /* Position and speed go to the collector while the log runs. */
  {static const unsigned char where[]={0,9,0,'1',0,'2',0,',',0,'-',0,'3',0,0},fast[]={0,9,0,'8',0,'7',0,0},no[]={0,9,0,'0',0,',',0,'0',0,0};
   char p[N57_WIRE_MAX];
   while(n57_link_recv(N57_TO_COLLECTOR,p)){}
   a->data(230,no,sizeof no);assert(!n57_link_recv(N57_TO_COLLECTOR,p));
   a->data(230,where,sizeof where);assert(n57_link_recv(N57_TO_COLLECTOR,p) && !strcmp(p,"N57/1 POS 12 -3"));
   a->data(231,fast,sizeof fast);assert(n57_link_recv(N57_TO_COLLECTOR,p) && !strcmp(p,"N57/1 SPEED 87"));
   a->data(238,fast,sizeof fast);assert(!n57_link_recv(N57_TO_COLLECTOR,p));}
  /* Once CSV logging ends while hidden, the collector stops after KEEP_MS. */
  n57_link_send(N57_TO_VIEW,"N57/1 LOGSTATE 0 0");run(20100);assert(!n57_collect_wanted());
  /* The next start of the app takes the copy of the CIC, and the usual screens come back on request. */
  a->stop();end_job();assert(!a->start() && rows==3);
  a->select(2);assert(at("Identifying ECU")>=0);a->select(at(out));assert(!file[0][0] && at("   standard screens")>=0 && at(out)<0);
  a->hmi(CFW_HMI_LIST);assert(rows==5 && !strcmp(row[1],"Driving"));
 }
 a->stop();assert(!n57_collect_wanted());
 (void)work;
 puts("main: list, BMW pages, covered page, session kept and restarted, settings, graphic view OK");return 0;
}
