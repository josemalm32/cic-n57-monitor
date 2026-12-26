/* Isolated CFW app: the list of views, the BMW pages and the graphic view, all on the app thread.
 * The engine is read by the collector, a CFW job. */
#include <cicfw/app.h>
#include <stdio.h>
#include <string.h>
#include "n57/bmw.h"
#include "n57/link.h"
#include "n57/place.h"
#include "n57/storage.h"
#include "n57/ui.h"

#define KEEP_MS 20000u    /* back in the list, the engine stays connected for the next page */
#define PAINT_MS 500u     /* BMW rows */
#define FRAME_MS 33u      /* graphic view; needle easing runs at this rate */
#define PAGE_MS 300u      /* what to read is repeated: the queue may have been full */
#define EASE_OFF_MS 40u   /* average frame above this: needles jump to each value */
#define EASE_ON_MS 25u

enum View {LIST,BMW,GRAPHIC};
static N57Bmw bmw;        /* both views share its model and client */
static N57Ui ui;
static N57BmwRow painted[N57_BMW_ROWS]; /* rows on the screen: a selection refers to these */
static unsigned view,shown;             /* shown: the BMW page or the graphic view is in front */
static int running,reading;             /* the job exists; a view wants it */
static uint32_t closed_ms,page_ms,paint_ms,frame_ms;
static unsigned sent_page;
static struct {uint32_t since;unsigned frames,drew,ms,most,kpx;} perf;
static N57Screens screens;              /* pages and lists of the user; all zero = the usual ones */
#define PAGES (N57_USER_LISTS+1u)
/* BMW pages in the order of the menu: the lists of the user take the place of the three with values. */
static unsigned menu(unsigned out[PAGES])
{
 unsigned i,n=0;
 if(screens.lists)for(i=0;i<screens.lists;i++)out[n++]=N57_USER_LIST+i;
 else {out[n++]=N57_DRIVE;out[n++]=N57_ENGINE;out[n++]=N57_DPF;}
 out[n++]=N57_SETTINGS;return n;
}

/* ---- engine ---- */

static void ended(void *);

static void begin(void)
{
 uint32_t next=bmw.client.pending.next; /* the collector ignores a command it has already seen */
 N57Model *m=&bmw.m;
 n57_bmw_reset(&bmw);bmw.client.pending.next=next;m->spanish=bmw.spanish;
 n57_settings_load(m);bmw.loaded=1;
 strcpy(m->status,"Identificando ECU");
 n57_link_clear();n57_collect_run(1);sent_page=N57_PAGES;
 if(cfw_job(n57_collect,ended,NULL)){
  n57_collect_run(0);reading=0;strcpy(m->status,"No se pudo iniciar el servicio");return;
 }
 running=1;
}
static void ended(void *arg)
{
 (void)arg;running=0;
 if(reading)begin(); /* asked for again while it was closing */
}
static void read_engine(void)
{
 reading=1;
 if(running)n57_collect_run(1);else begin();
}
static void stop_reading(void)
{
 reading=0;n57_collect_run(0);
}

/* Nothing is read for a view that is not in front, except a log in progress. */
static void ask(uint32_t now)
{
 char packet[N57_WIRE_MAX];N57Model *m=&bmw.m;
 /* A page of the user is read as fast as the Engine page. */
 unsigned page=!shown?(unsigned)N57_SETTINGS:view==GRAPHIC?m->page:bmw.page;
 N57Mask need=!shown?0:view==GRAPHIC?n57_needed(m):n57_bmw_needed(&bmw);
 if(page>=N57_PAGES)page=N57_ENGINE;
 if(page!=sent_page || (uint32_t)(now-page_ms)>=PAGE_MS){
  snprintf(packet,sizeof packet,"N57/1 PAGE %u %llx %u",page,need,m->secondary);
  if(!n57_link_send(N57_TO_COLLECTOR,packet)){page_ms=now;sent_page=page;}
 }
 if(bmw.client.pending.id && (uint32_t)(now-bmw.client.pending.sent)>=250u &&
    !n57_link_send(N57_TO_COLLECTOR,bmw.client.pending.packet))bmw.client.pending.sent=now;
}
static void save(void)
{
 if(n57_settings_save(&bmw.m))strcpy(bmw.m.status,"No se pudieron guardar ajustes");
}

/* The import and the way back to the usual screens. The file is checked before anything changes. */
static void change_screens(int import)
{
 N57Model *m=&bmw.m;static N57Screens fresh;unsigned line=0,i;int rc=0;
 if(!import){
  rc=n57_screens_reset();if(!rc)memset(&screens,0,sizeof screens);
  strcpy(m->screens_note,rc?"no se pudo guardar":"pantallas de serie");
 }else {
  rc=n57_screens_import(&fresh,&line);
  if(rc>0)snprintf(m->screens_note,sizeof m->screens_note,"linea %u, %s",line,n57_screens_error(rc));
  else strcpy(m->screens_note,!rc?"pantallas importadas":rc==-1?"no hay CFW_DATA/n57-monitor/screens.txt":"no se pudo guardar");
  if(!rc){
   screens=fresh;
   for(i=0;i<3;i++)if(screens.alerts>>i&1u)m->limits[i]=screens.alert[i];
   if(screens.alerts)save();
  }
 }
 cfw_log("screens: %s",m->screens_note);
 m->screens_serial++;
 if(m->page>=N57_PAGES)m->page=N57_SETTINGS;
}

/* ---- BMW list and pages ---- */

static void show_list(void)
{
 char text[PAGES+1][CICFW_ROW_MAX];const char *row[PAGES+1];unsigned i,n=0,page[PAGES],count=menu(page);
 n57_bmw_text(&bmw,"Vista grafica",text[n++],CICFW_ROW_MAX);
 if(cfw_hmi_features() & CICFW_HOST_CAP_HMI_SCREEN)
  for(i=0;i<count;i++)n57_bmw_title(&bmw,page[i],text[n++],CICFW_ROW_MAX);
 for(i=0;i<n;i++)row[i]=text[i];
 cfw_hmi_rows(row,n);
}
static void show_page(int always)
{
 static N57BmwRow now[N57_BMW_ROWS];CicFwHmiRowV1 mark[N57_BMW_ROWS];const char *row[N57_BMW_ROWS];
 int form;unsigned i,n=n57_bmw_rows(&bmw,now,cfw_time_ms(),&form);
 if(!always && !memcmp(now,painted,sizeof now))return;
 memcpy(painted,now,sizeof now);
 for(i=0;i<n;i++){
  row[i]=mark[i].text=painted[i].text;mark[i].kind=painted[i].kind;mark[i].checked=painted[i].checked;
 }
 if(form)cfw_hmi_form(mark,n);else cfw_hmi_rows(row,n);
}
/* Options menu of the page (OPTION key). */
static void options(int log_changed)
{
 char text[3][CICFW_ROW_MAX];CicFwHmiOptionsV1 o;
 memset(&o,0,sizeof o);o.struct_size=sizeof o;
 n57_bmw_text(&bmw,"Reiniciar maximos de sesion",text[0],sizeof text[0]);
 n57_bmw_text(&bmw,"Exportar registros a USB",text[1],sizeof text[1]);
 n57_bmw_text(&bmw,"Registro CSV",text[2],sizeof text[2]);
 o.checked=log_changed?!bmw.m.logging:bmw.m.logging; /* the collector confirms later */
 o.entry[0]=text[0];o.entry[1]=text[1];o.check=text[2];
 cfw_hmi_options(&o);
}
static void open_page(unsigned page)
{
 char title[CICFW_ROW_MAX];CicFwHmiScreenV1 s;
 n57_bmw_open(&bmw,page);
 view=BMW;shown=1;read_engine();
 n57_bmw_title(&bmw,page,title,sizeof title);
 options(0);
 memset(&s,0,sizeof s);s.struct_size=sizeof s;s.title=title; /* no label: it would take one row of values */
 cfw_hmi_screen(&s);
 show_page(1);paint_ms=cfw_time_ms();
}
static void open_graphic(void)
{
 N57Model *m=&bmw.m;
 m->page=n57_first_page(m);m->selected=m->detail=m->moved=0;
 m->history_count=m->history_head=0;
 if(m->available)while(!(m->available>>m->selected&1u))m->selected++;
 cfw_hmi_fullscreen(1);
}
static void select_row(int row)
{
 if(row<0)return;
 if(view==BMW){
  unsigned action;
  if(row>=(int)N57_BMW_ROWS)return;
  action=painted[row].action;
  if(action==N57_BMW_IMPORT || action==N57_BMW_STOCK)change_screens(action==N57_BMW_IMPORT);
  else if(n57_bmw_select(&bmw,action,painted[row].arg))save();
  if(action==N57_BMW_LOG)options(1);
  show_page(0);
 }else if(!row)open_graphic();
 else if(cfw_hmi_features() & CICFW_HOST_CAP_HMI_SCREEN){
  unsigned page[PAGES],count=menu(page);
  if((unsigned)row<=count)open_page(page[row-1]);
 }
}
static void leave_front(void)
{
 if(shown)closed_ms=cfw_time_ms();
 shown=0;
}
static void hmi(uint32_t id)
{
 unsigned action=id==CICFW_HMI_OPTION1?N57_BMW_RESET:id==CICFW_HMI_OPTION2?N57_BMW_EXPORT:
  id==CICFW_HMI_CHECK?N57_BMW_LOG:N57_BMW_NONE;
 if(id==CFW_HMI_LIST){
  if(view==BMW){leave_front();view=LIST;}
  show_list();
 }else if(id==CFW_HMI_HIDDEN){if(view==BMW)leave_front();}
 else if(id==CFW_HMI_SHOWN){
  if(view==BMW){shown=1;read_engine();show_page(1);}
 }else if(action && view==BMW){
  n57_bmw_select(&bmw,action,0);
  if(action==N57_BMW_LOG)options(1);
  show_page(0);
 }
}

/* ---- graphic view ---- */

static void drawn(lv_disp_drv_t *d,uint32_t ms,uint32_t px)
{
 (void)d;(void)ms; /* the clock of LVGL stands still while it draws */
 perf.frames++;perf.drew=1;perf.kpx+=px/1000u;
}
static int open_screen(CicFwUi *unused,int width,int height)
{
 lv_disp_t *d=lv_disp_get_default();
 (void)unused;
 if(width<640 || height<400 || !d)return -1;
 d->driver->monitor_cb=drawn;
 if(d->refr_timer)lv_timer_set_period(d->refr_timer,FRAME_MS);
 return n57_ui_init(&ui,width,height);
}
static void visible(int on)
{
 uint32_t now=cfw_time_ms();
 if(on){
  view=GRAPHIC;shown=1;read_engine();
  memset(&perf,0,sizeof perf);perf.since=now;frame_ms=now-FRAME_MS;
 }else {leave_front();view=LIST;}
}
static int key(const CicFwKeyEventV1 *k)
{
 N57Model *m=&bmw.m;unsigned bank=m->secondary,cv=m->units_cv,layout=m->layout;
 unsigned favorites[3];double limits[3];int command;
 memcpy(favorites,m->favorites,sizeof favorites);memcpy(limits,m->limits,sizeof limits);
 command=n57_key(m,k->key,k->steps,k->pressed);
 if(bank!=m->secondary)n57_client_bank(m);
 if(command==N57_CMD_EXIT)cfw_hmi_fullscreen(0);
 else if(command==N57_CMD_IMPORT || command==N57_CMD_STOCK)change_screens(command==N57_CMD_IMPORT);
 else if(command!=N57_CMD_NONE)n57_client_command(m,&bmw.client,command);
 if(cv!=m->units_cv || layout!=m->layout || memcmp(favorites,m->favorites,sizeof favorites) ||
    memcmp(limits,m->limits,sizeof limits))save();
 return 1;
}
static void draw(uint32_t now,uint32_t elapsed)
{
 uint32_t span=now-perf.since;
 /* CFW rests after a frame as long as it took, sending it to the screen included. */
 if(perf.drew){unsigned ms=elapsed/2u;perf.ms+=ms;if(ms>perf.most)perf.most=ms;perf.drew=0;}
 n57_tick(&bmw.m,now);
 if((uint32_t)(now-frame_ms)>=FRAME_MS){n57_ui_update(&ui,&bmw.m,now);frame_ms=now;}
 if(span>=5000u){
  unsigned mean=perf.frames?perf.ms/perf.frames:0,ease=ui.ease;
  n57_ui_fps(&ui,perf.frames*10000u/span);
  /* Gliding needles repaint the gauges every frame: drop them while frames are slow. */
  if(mean>EASE_OFF_MS)ui.ease=0;else if(mean<EASE_ON_MS)ui.ease=1;
  cfw_log("perf: fps=%u.%u draw=%u max=%u kpx=%u easing=%u",perf.frames*1000u/span,perf.frames*10000u/span%10u,
          mean,perf.most,perf.frames?perf.kpx/perf.frames:0,ui.ease);
  if(ease!=ui.ease)cfw_log("perf: needle easing %s",ui.ease?"on":"off");
  memset(&perf,0,sizeof perf);perf.since=now;
 }
}

/* ---- app ---- */

static int start(void)
{
 unsigned line=0;int rc=n57_screens_load(&screens,&line);
 if(rc>0)cfw_log("screens: line %u, %s",line,n57_screens_error(rc));
 bmw.m.screens=&screens;n57_bmw_reset(&bmw);show_list();
 return 0;
}
static void stop(void){stop_reading();}
static void tick(uint32_t elapsed)
{
 char packet[N57_WIRE_MAX];int n;uint32_t now=cfw_time_ms();
 if(reading && running){
  while((n=n57_link_recv(N57_TO_VIEW,packet))>0)n57_client_packet(&bmw.m,&bmw.client,packet,(size_t)n);
  ask(now);
  if(bmw.m.logging)closed_ms=now;
  if(!shown && !bmw.m.logging && (uint32_t)(now-closed_ms)>=KEEP_MS)stop_reading();
 }
 if(view==GRAPHIC && shown)draw(now,elapsed);
 else if(view==BMW && shown && (uint32_t)(now-paint_ms)>=PAINT_MS){show_page(0);paint_ms=now;}
}
/* Position and speed of the car, only for the CSV log. */
static void data(uint32_t id,const uint8_t *bytes,unsigned size)
{
 static int told;char packet[N57_WIRE_MAX];int32_t lat,lon;double speed;
 if(id==230u){
  if(n57_place_position(bytes,size,&lat,&lon))return; /* also right after the start of the CIC */
  snprintf(packet,sizeof packet,"N57/1 POS %ld %ld",(long)lat,(long)lon);
 }else if(id==231u){
  int bad=n57_place_speed(bytes,size,&speed);
  if(!told && size>=6u){ /* the format of the speed was never seen in a car */
   told=1;cfw_log("speed: %u bytes %02X%02X%02X%02X%02X%02X %s",size,bytes[0],bytes[1],bytes[2],bytes[3],bytes[4],bytes[5],bad?"unknown":"ok");
  }
  if(bad)return;
  snprintf(packet,sizeof packet,"N57/1 SPEED %.5g",speed);
 }else return;
 if(running && bmw.m.logging)n57_link_send(N57_TO_COLLECTOR,packet);
}
static void language(uint32_t id)
{
 bmw.spanish=bmw.m.spanish=id==4u;
 if(view==BMW)show_page(1);else show_list();
}
static const CfwApp app={
 .abi=CFW_APP_ABI,.struct_size=sizeof(CfwApp),.flags=CFW_APP_OWN_UI,.contract=CICFW_UI_CONTRACT,
 .data_mask=CICFW_DATA_LOCATION|CICFW_DATA_SPEED,.data=data,
 .start=start,.stop=stop,.open=open_screen,.visible=visible,.key=key,.tick=tick,
 .select=select_row,.hmi=hmi,.language=language,
};
const CfwApp *cfw_app_query(void){return &app;}
