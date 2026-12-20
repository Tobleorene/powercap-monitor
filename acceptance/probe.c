#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include "pc_core.h"
#include "bridge.h"

static int nth,fault,writes,peak,readfail;
static char failed_path[4096];
bool __real_pc_write_text(const char*,const char*);
bool __real_pc_read_i64(const char*,int64_t*);
bool __wrap_pc_read_i64(const char *path,int64_t *v){
    if(fault==5&&strstr(path,"constraint_0_power_limit_uw"))return false;
    if(readfail&&!strcmp(path,failed_path))return false;
    return __real_pc_read_i64(path,v);
}
bool __wrap_pc_write_text(const char *p,const char *v){
    if(strncmp(p,"fx/",3)||strstr(p,".."))abort();
    writes++;
    if(strstr(p,"constraint_2_power_limit_uw"))peak++;
    if(fault&&writes==nth){
        if(fault==1)return false;
        if(fault==2){readfail=1;snprintf(failed_path,sizeof failed_path,"%s",p);}
        if(fault==3)v="73000000";
        if(fault==4){
            const char *other=strstr(p,"mmio")?"fx/class/powercap/intel-rapl:0":"fx/class/powercap/intel-rapl-mmio:0";
            if(rename(other,"gone"))abort();
        }
    }
    return __real_pc_write_text(p,v);
}
static pc_paths paths={"fx","state"};
static app_state st;
static pc_rapl_system sys;
static pc_power_sample sm;
static void command(char *line){
    char cmd[40]; double a=0,b=0,c=0,d=0,e=0;
    int ok=0,pr=0;
    bool partial=false;
    int64_t applied=0;
    writes=peak=readfail=0;
    if(sscanf(line,"%39s%lf%lf%lf%lf%lf",cmd,&a,&b,&c,&d,&e)<1)abort();
#define IS(x) (!strcmp(cmd,x))
    if(IS("boot")){st=boot(paths);ok=1;}
    else if(IS("set"))ok=reply_set_limit(&st,NULL,a,true);
    else if(IS("restore"))ok=reply_restore_stock(&st,NULL,true);
    else if(IS("status"))status(&st);
    else if(IS("resume"))sleep_signal_cb(NULL,&st,NULL);
    else if(IS("tick"))watchdog_cb(NULL,0,&st);
    else if(IS("scan"))ok=pc_rapl_scan(&paths,&sys);
    else if(IS("bounds")){
        pc_bounds x={0};ok=pc_rapl_system_bounds_ex(&sys,&x);
        printf(" min=%ld max=%ld source=%s",x.min_uw,x.max_uw,x.max_src==PC_BOUNDS_OBSERVED?"obs":x.max_src==PC_BOUNDS_FIRMWARE?"fw":"unknown");
    }
    else if(IS("auto"))ok=pc_rapl_enforce_ceiling_ex(&paths,&sys,(int64_t)(a*1e6),&applied,&pr,&partial);
    else if(IS("apply")){
        if(b&&sys.count==2&&!!strstr(sys.zones[0].dir,"mmio")!=(b==2)){
            pc_rapl_zone tmp=sys.zones[0];sys.zones[0]=sys.zones[1];sys.zones[1]=tmp;sys.energy_idx=1-sys.energy_idx;
        }
        ok=pc_rapl_apply_cap_ex(&paths,&sys,a,&applied,&partial);
    }
    else if(IS("sample")){
        pc_rapl_system sample={.count=2,.energy_idx=(int)a};
        pc_rapl_zone *z=&sample.zones[(int)a];
        z->has_energy=b>0;z->energy_uj=(uint64_t)c;z->max_energy_range_uj=(uint64_t)d;
        snprintf(z->dir,sizeof z->dir,"fx/class/powercap/intel-rapl%s:%d",b==2?"-mmio":"",b==3);
        snprintf(z->backend,sizeof z->backend,"%s",b==2?"MMIO":"MSR");
        snprintf(z->name,sizeof z->name,"package-%d",b==3);
        pc_power_sample_update(&sm,&sample,e);
        printf(" valid=%d W=%.9g",sm.valid,sm.power_w);
    }
    else if(IS("reset"))pc_power_sample_reset(&sm);
    else abort();
    printf(" ok=%d writes=%d peak=%d partial=%d applied=%ld target=%.9g last=%ld stocks=%d drift=%d\n",
        ok,writes,peak,partial,applied,st.current_limit_w,st.last_applied_uw,st.stock_n,st.drift_seen);
    fflush(stdout);
}
int main(void){
    if(geteuid()==0||access("fx",F_OK)||access("state",F_OK))return 3;
    char line[256];st.paths=paths;
    while(fgets(line,sizeof line,stdin)){
        char *delim=strchr(line,'@');
        nth=fault=0;
        if(delim){*delim=0;sscanf(delim+1,"%d%d",&fault,&nth);}
        command(line);
    }
    sd_bus_unref(server);sd_bus_unref(client);
}
