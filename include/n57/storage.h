#ifndef N57_STORAGE_H
#define N57_STORAGE_H
#include "screens.h"
/* Settings and CSV logs in the data folder CFW gives the app: session-<number>.csv and logs.txt, which
 * holds the first and last number, since an app cannot list its folder. */
typedef struct {
 int open,failed;
 unsigned first,index,bytes,older,limit,total; /* older: bytes of the files before index */
 unsigned used;char text[8192];                /* rows not written yet */
 int flushed;uint32_t last_flush;              /* batching timer for disk flush (ms) */
} N57Log;
int n57_settings_load(N57Model *m);
int n57_settings_save(const N57Model *m);
/* screens.txt. Results: 0 taken, >0 enum N57ScreensError with its line, -1 no file, -2 not saved. Only with 0
 * is there something in *s, and only then does the copy in the CIC change. */
int n57_screens_load(N57Screens *s,unsigned *line);   /* the copy in the CIC */
int n57_screens_import(N57Screens *s,unsigned *line); /* from CFW_DATA/n57-monitor on the USB drive */
int n57_screens_reset(void);                          /* deletes the copy */
int n57_log_open(N57Log *log,unsigned file_limit,unsigned total_limit);
int n57_log_write(N57Log *log,const N57Model *m,uint32_t now);
/* One "time,error,<result>,<request>,0,0" row: why the ECU did not give a value. Written with the next values. */
int n57_log_error(N57Log *log,uint32_t now,const char *result,const char *request);
int n57_log_flush(N57Log *log);
void n57_log_close(N57Log *log);
int n57_log_export(void); /* every log to the USB drive */
#endif
