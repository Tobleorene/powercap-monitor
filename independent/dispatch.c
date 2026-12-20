// Test translation unit: production daemon functions and vtable unchanged.
// main is never invoked. Only the isolated fixture is reachable.
#define main powercap_production_entry_unused
#include "../src/daemon/powercapd.c"
#undef main
#include <sys/socket.h>
#include <assert.h>
#define TRY(x) do {int rc_=(x);if(rc_<0){fprintf(stderr,"%s: %s\n",#x,strerror(-rc_));exit(3);}}while(0)
#define SERVICE "io.github.powercap.Daemon"
#define AUTH "org.freedesktop.PolicyKit1"
#define DENIED "org.freedesktop.PolicyKit1.Error.NotAuthorized"
static sd_bus *node[3], *router[3];
static const char *ids[]={":1.101",":1.102",":1.103"};
static int allow,called,done;
static const char *expected_action,*expected_value;
static app_state st;
static void connect_node(int i){
    int fd[2];assert(socketpair(AF_UNIX,SOCK_STREAM,0,fd)==0);
    TRY(sd_bus_new(&node[i]));TRY(sd_bus_new(&router[i]));
    TRY(sd_bus_set_fd(node[i],fd[0],fd[0]));TRY(sd_bus_set_fd(router[i],fd[1],fd[1]));
    TRY(sd_bus_set_sender(node[i],ids[i]));
    sd_id128_t guid={.bytes={1,2,3,4}};
    TRY(sd_bus_set_server(router[i],1,guid));
    TRY(sd_bus_start(router[i]));TRY(sd_bus_start(node[i]));
    for(int j=0;j<500&&(sd_bus_is_ready(node[i])<=0||sd_bus_is_ready(router[i])<=0);j++){
        TRY(sd_bus_process(node[i],NULL));TRY(sd_bus_process(router[i],NULL));
    }
    assert(sd_bus_is_ready(node[i])>0&&sd_bus_is_ready(router[i])>0);
}
static int check_auth(sd_bus_message *m,void *u,sd_bus_error *err){
    const char *kind=NULL,*key=NULL,*who=NULL,*action=NULL,*cancel=NULL;
    uint32_t flags=42;
    TRY(sd_bus_message_enter_container(m,'r',"sa{sv}"));
    TRY(sd_bus_message_read(m,"s",&kind));TRY(sd_bus_message_enter_container(m,'a',"{sv}"));
    TRY(sd_bus_message_enter_container(m,'e',"sv"));TRY(sd_bus_message_read(m,"sv",&key,"s",&who));
    for(int i=0;i<3;i++) TRY(sd_bus_message_exit_container(m));
    TRY(sd_bus_message_read(m,"s",&action));TRY(sd_bus_message_skip(m,"a{ss}"));
    TRY(sd_bus_message_read(m,"us",&flags,&cancel));
    assert(!strcmp(kind,"system-bus-name")&&!strcmp(key,"name")&&!strcmp(who,ids[0]));
    assert(!strcmp(action,expected_action)&&flags==0&&!*cancel);
    printf("POLKIT subject=%s action=%s decision=%d\n",who,action,allow);
    called++;
    if(allow==-1)return sd_bus_reply_method_errorf(m,"org.freedesktop.DBus.Error.Failed","test authority unavailable");
    return sd_bus_reply_method_return(m,"(bba{ss})",allow,0,0);
}
static const sd_bus_vtable authority[]={
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("CheckAuthorization","(sa{sv})sa{ss}us","(bba{ss})",check_auth,SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};
static int response(sd_bus_message *m,void *u,sd_bus_error *e){
    const char *sig=sd_bus_message_get_signature(m,true),*v="";
    const sd_bus_error *error=sd_bus_message_get_error(m);
    if(error)v=error->name;
    else if(*sig){assert(!strcmp(sig,"s"));assert(sd_bus_message_read(m,"s",&v)>0);}
    printf("REPLY signature='%s' value='%s'\n",sig,v);
    assert(!strcmp(v,expected_value));
    assert(!!error==(!strncmp(expected_value,"org.",4)));
    done=1;return 1;
}
static void pump(void){
    for(int i=0;i<3;i++){
        sd_bus_message *m=NULL;
        TRY(sd_bus_process(router[i],&m));
        if(m){
            const char *d=sd_bus_message_get_destination(m);
            const char *s=sd_bus_message_get_sender(m);
            assert(d&&s&&!strcmp(s,ids[i]));
            int dst=!strcmp(d,SERVICE)?1:!strcmp(d,AUTH)?2:!strcmp(d,ids[0])?0:!strcmp(d,ids[1])?1:-1;
            assert(dst>=0);
            printf("ROUTE %s -> %s %s\n",s,d,sd_bus_message_get_signature(m,true));
            TRY(sd_bus_send(router[dst],m,NULL));
            sd_bus_message_unref(m);
        }
        TRY(sd_bus_process(node[i],NULL));
    }
}
#define DIR "fx/class/powercap/intel-rapl:0/"
static void test(const char *id,int restore,int decision,const char *want,int l,int h,int cap){
    called=done=0;allow=decision;expected_value=want;
    expected_action=restore?PC_ACTION_RESTORE_STOCK:PC_ACTION_SET_LIMIT;
    sd_bus_message *m=NULL;
    TRY(sd_bus_message_new_method_call(node[0],&m,SERVICE,PC_DBUS_PATH,PC_DBUS_IFACE,restore?"RestoreStock":"SetLimitWatts"));
    if(!restore)TRY(sd_bus_message_append(m,"d",25.0));
    pc_rapl_write_count_reset();
    TRY(sd_bus_call_async(node[0],NULL,m,response,NULL,3000000));
    sd_bus_message_unref(m);
    for(int i=0;i<2000&&!done;i++){pump();usleep(100);}
    assert(done&&called==1);
    int64_t a=0,b=0,c=0,t=0,o=0;int n=0;pc_zone_stock z[PC_RAPL_MAX_ZONES];
    assert(pc_read_i64(DIR "constraint_0_power_limit_uw",&a));
    assert(pc_read_i64(DIR "constraint_1_power_limit_uw",&b));
    assert(pc_read_i64(DIR "constraint_2_power_limit_uw",&c));
    bool saved=pc_state_load_zones(&st.paths,&t,&o,z,PC_RAPL_MAX_ZONES,&n);
    printf("%s observed=%ld/%ld/%ld target=%g persisted=%ld exists=%d writes=%ld\n",id,a,b,c,st.current_limit_w,t,saved,pc_rapl_write_count());
    assert(a==l*1000000&&b==h*1000000&&c==150000000&&st.current_limit_w==cap&&t==cap*1000000);
    if(decision!=1)assert(pc_rapl_write_count()==0);
    if(cap||decision==1)assert(saved);
    if(!strcmp(id,"DB1")||!strcmp(id,"DB2"))assert(!saved);
    printf("%s PASS\n",id);
}
int main(void){
    assert(geteuid()!=0);setbuf(stdout,NULL);
    pc_copy(st.paths.sysfs_root,sizeof st.paths.sysfs_root,"fx");
    pc_copy(st.paths.state_dir,sizeof st.paths.state_dir,"state");
    assert(pc_rapl_scan(&st.paths,&st.rapl)==1);
    st.stock_n=pc_stock_capture(&st.paths,&st.rapl,st.stocks,PC_RAPL_MAX_ZONES);
    assert(st.stock_n==1);st.stocks_per_zone=true;st.orig_pl4_uw=150000000;
    st.stock_pl1_uw=100000000;st.stock_pl2_uw=115000000;
    for(int i=0;i<3;i++)connect_node(i);
    st.bus=node[1];
    TRY(sd_bus_add_object_vtable(st.bus,NULL,PC_DBUS_PATH,PC_DBUS_IFACE,daemon_vtable,&st));
    TRY(sd_bus_add_object_vtable(node[2],NULL,"/org/freedesktop/PolicyKit1/Authority","org.freedesktop.PolicyKit1.Authority",authority,NULL));
    test("DB1",0,0,DENIED,100,115,0);
    test("DB2",0,-1,DENIED,100,115,0);
    test("DB3",0,1,"",25,25,25);
    test("DB4",1,0,DENIED,25,25,25);
    test("DB5",1,-1,DENIED,25,25,25);
    test("DB6",1,1,"exact",100,115,0);
    test("DB7",0,1,"",25,25,25);
    FILE *fp=fopen(DIR "constraint_0_min_power_uw","w");assert(fp);fputs("105000000",fp);fclose(fp);
    test("DB8",1,1,"clamped",105,115,0);
    for(int i=0;i<3;i++){sd_bus_unref(node[i]);sd_bus_unref(router[i]);}
}
