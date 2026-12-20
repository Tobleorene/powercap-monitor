// Real GLib variants, fake widget sinks. No display, real GUI or system bus.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int gboolean;
typedef void GVariant,GVariantIter;
#define TRUE 1
#define FALSE 0
GVariant *g_variant_parse(const void*,const char*,const char*,const char**,void*);
void g_variant_get(GVariant*,const char*,...);
int g_variant_iter_next(GVariantIter*,const char*,...);
const char *g_variant_get_string(GVariant*,size_t*);
double g_variant_get_double(GVariant*);
int g_variant_get_boolean(GVariant*);
void g_variant_unref(GVariant*);
void g_variant_iter_free(GVariantIter*);
size_t g_strlcpy(char*,const char*,size_t);
size_t g_strlcat(char*,const char*,size_t);
typedef struct{
    double min_watts,max_watts;
    int row_cpu_power,row_limit,row_mode,row_cpu_temp,row_nvme_temp,row_cpu_freq,row_fan,row_gpu;
    void *badge_power,*badge_cpu_temp,*badge_gpu;
} PowercapWindow;
static char shown[80];
static void set_row_value(int row,void *badge,const char *value){
    if(row==1)g_strlcpy(shown,value,sizeof shown);
}
#define gtk_range_set_range(...) ((void)0)
#define adw_banner_set_title(...) ((void)0)
#define adw_banner_set_revealed(...) ((void)0)
#define gtk_widget_set_sensitive(...) ((void)0)
#define gtk_widget_add_css_class(...) ((void)0)
#define gtk_widget_remove_css_class(...) ((void)0)
#include "ui.inc"
static PowercapWindow win={.row_cpu_power=1};
static void feed(const char *text){
    GVariant *v=g_variant_parse(NULL,text,NULL,NULL,NULL);
    if(!v)abort();
    powercap_window_apply_status_variant(&win,v);
    g_variant_unref(v);
}
int main(void){
    const char *valid="({'PowerValid': <true>, 'PowerWatts': <12.5>},)";
    const char *invalid="({'PowerValid': <false>, 'PowerWatts': <99.0>},)";
    PowercapTelemetry t={0};
    int fails=0;
#define SHOW(id,exp) do {int f=strcmp(shown,exp)!=0;printf("%s expected=%s actual=%s %s\n",id,exp,shown,f?"FAIL":"PASS"); fails+=f;}while(0)
    feed(invalid); SHOW("U1","—");
    feed(valid); SHOW("U2","12.5 W");
    feed(invalid); SHOW("U3","—");
    powercap_window_on_telemetry(&win,&t); feed(valid); SHOW("U4","12.5 W");
    feed(valid); powercap_window_on_telemetry(&win,&t); SHOW("U5","12.5 W");
    feed("({'PowerWatts': <0.0>},)"); SHOW("U6","—");
    feed(valid); feed("({'Mode': <'full'>},)"); SHOW("U7","—");
    return fails!=0;
}
