#define _GNU_SOURCE
#include "pc_core.h"
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
typedef void sd_event, sd_bus, sd_event_source, sd_bus_message, sd_bus_error;
static uint64_t next;
static int armed;
#define SD_EVENT_ON 1
#define sd_event_source_set_time(s,t) (next=(t),0)
#define sd_event_source_set_enabled(s,v) (armed=(v),0)
#define sd_bus_reply_method_errorf(...) (-1)
#define sd_bus_reply_method_return(...) 1
#define sd_bus_message_read(m,s,p) (*(p)=0,1)
#include "callbacks.inc"
typedef void sd_bus_slot;
#include "auth.inc"
#include "bus.inc"
static int writes, peak, fault;
bool __real_pc_write_text(const char *, const char *);
bool __wrap_pc_write_text(const char *p,const char *v){
    if(strncmp(p,"fixture/",8)||strstr(p,"..")) abort();
    writes++;
    if(strstr(p,getenv("PEAK"))) peak++;
    if(fault==1)return false;
    bool ok=__real_pc_write_text(p,v);
    if(fault==2) unlink(p);
    if(fault==3) __real_pc_write_text(p,"70000000");
    return ok;
}
int __real_fsync(int);
int __wrap_fsync(int fd){
    if(fault==4){errno=ENOSPC;return -1;}
    return __real_fsync(fd);
}
#define MODE(x) (!strcmp(argv[1],x))
int main(int argc,char **argv){
    if(argc<2||geteuid()==0||!getenv("PEAK"))return 2;
    app_state st={.paths={"fixture","state"},.stock_pl1_uw=100000000,
        .stock_pl2_uw=115000000,.orig_pl4_uw=150000000};
    pc_paths *p=&st.paths;
    pc_rapl_system *sys=&st.rapl;
    int64_t a=0,b=0,c=0,d=0;
    int ok=0;
    if(MODE("energy")){
        double w=0;
        for(int i=0;i<atoi(argv[6]);i++)w=pc_energy_power_w(strtoull(argv[2],0,10),
          strtoull(argv[3],0,10),strtoull(argv[4],0,10),strtod(argv[5],0));
        printf("%.12g\n",w);return 0;
    }
    if(MODE("gpu")){
        pc_gpu g[8]; double w=-1;
        int n=pc_gpu_discover(p,g,8);
        int s=n?pc_gpu_read_power(p,g,&w):PC_GPU_POWER_UNAVAILABLE;
        printf("%d %s %g\n",n,s==PC_GPU_POWER_OK?"active":s==PC_GPU_POWER_D3COLD?"D3cold":"unknown",w);return 0;
    }
    if(MODE("poll")){
        double t=-1;int n=0;
        for(int i=0;i<1000;i++) n+=pc_thermal_nvme_max_temp(p,&t);
        printf("%d %g\n",n,t);return 0;
    }
    if(MODE("save")||MODE("load")||MODE("full")){
        if(MODE("full"))fault=4;
        for(int i=0;i<(MODE("save")?1000:1);i++){
            if(!MODE("load")&&!pc_state_save(p,25000000,150000000,100000000,115000000))break;
            if(!pc_state_load(p,&a,&b,&c,&d))break;
            if(MODE("save")&&(a!=25000000||b!=150000000||c!=100000000||d!=115000000))break;
            ok++;
        }
        printf("%d %ld %ld %ld %ld\n",ok,a,b,c,d);return 0;
    }
    pc_rapl_scan(p,sys);
    if(MODE("scan")){
        printf("%d %d\n",sys->count,system_has_control_zone(sys));return 0;
    }
    if(MODE("method")){
        request=strtod(argv[2],0);
        missing=!strcmp(argv[2],"missing");
        unavailable=!strcmp(argv[2],"offline");
        if(unavailable)request=25;
        ok=method_set_limit(NULL,&st,NULL);
        if(pending){
            ok=reply_set_limit(pending->st,NULL,pending->watts,true);
            auth_request_free(pending);
        }
    }else if(MODE("recover")){
        st.have_limit=true;st.current_limit_w=25;
        if(rename("fixture","hidden"))abort();
        watchdog_cb(NULL,0,&st);
        if(rename("hidden","fixture"))abort();
        watchdog_cb(NULL,next,&st);
        ok=armed&&next==30000000;
    }else if(MODE("apply")){
        fault=atoi(argv[3]);
        for(int i=0;i<atoi(argv[4]);i++)
            ok+=pc_rapl_apply_cap(p,sys,strtod(argv[2],0)+i%2,&a);
    }else if(MODE("resume")){
        sleep_signal_cb(NULL,&st,NULL);
    }else if(MODE("deny")||MODE("allow")){
        ok=reply_set_limit(&st,NULL,25,MODE("allow"));
    }else if(MODE("retry")){
        reply_set_limit(&st,NULL,25,true);
        fault=1;ok=reply_set_limit(&st,NULL,65,true);fault=0;
        watchdog_cb(NULL,0,&st);
    }else if(MODE("watch")||MODE("idle")){
        if(MODE("watch")){st.have_limit=true;st.current_limit_w=25;st.last_applied_uw=25000000;}
        watchdog_cb(NULL,0,&st);watchdog_cb(NULL,next,&st);
        ok=armed&&next==30000000;
    }else if(MODE("boot")){
#include "boot.inc"
        ok=st.have_limit;
    }else return 3;
    printf("%d %ld %d %d %.6f %d\n",ok,a,writes,peak,st.current_limit_w,st.drift_seen);
}
