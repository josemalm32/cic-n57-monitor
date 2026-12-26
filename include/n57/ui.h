#ifndef N57_UI_H
#define N57_UI_H
#include "screens.h"
#include "lvgl/lvgl.h"
/* What a widget of the user has on the screen (screens.h). */
typedef struct {
 lv_obj_t *value,*bar,*gauge,*chart,*seg[24];
 lv_meter_indicator_t *needle;lv_chart_series_t *series[3];const lv_font_t *font;
 float min,max,scale,needle_at;int cached,decimals; /* in the unit on screen; scale: integers of the dial per unit */
 unsigned segments,lit,drawn,every;
} N57UserUi;
#define N57_NO_VALUE -1e9f
typedef struct {
 lv_obj_t *screen,*status,*values[N57_SIGNALS],*gauge[2],*chart,*detail,*detail_peak,*detail_source,*fps;
 lv_meter_indicator_t *needle[2];
 unsigned gauge_id[2];int dial_min[2],dial_max[2];float dial_scale[2]; /* signal and range of each dial */
 lv_chart_series_t *series[3];
 const lv_font_t *value_fonts[N57_SIGNALS];
 lv_obj_t *bars[N57_SIGNALS]; /* level bars of the Driving presentations */
 float bar_min[N57_SIGNALS],bar_max[N57_SIGNALS];
 lv_obj_t *seg[24]; /* RPM shift lights */
 unsigned seg_count,seg_lit;
 unsigned page,detail_id;int width,height;
 unsigned long key,chart_key; /* rebuild / chart refresh only when these change */
 int needle_value[2];
 char fps_text[16];
 float needle_shown[2];
 unsigned ease; /* 1: needles glide every frame; 0: jump to each sample (slow frames) */ /* eased needle position, value units */
 const N57UserPage *user;N57UserUi widget[N57_USER_WIDGETS]; /* page of the user in front, or NULL */
 float trace[N57_DPF_DIFF_FLT][N57_HISTORY]; /* one value a second, for the charts of the user */
 unsigned trace_head,trace_count,trace_bank,traced;N57Mask trace_mask;uint32_t trace_stamp;
} N57Ui;
int n57_ui_init(N57Ui *ui,int width,int height);
void n57_ui_update(N57Ui *ui,const N57Model *model,uint32_t now);
void n57_ui_fps(N57Ui *ui,unsigned tenths); /* measured overlay frame rate x10 */
void n57_ui_finish(N57Ui *ui);
/* Cells of the pages of the user: left, top, width and height of one, in pixels. */
void n57_ui_grid(const N57Ui *ui,int out[4]);
#endif
