// Public ABI declarations for the installed libsystemd runtime. No system bus.
typedef void sd_event,sd_event_source,sd_bus_error;
typedef struct sd_bus sd_bus;
typedef struct sd_bus_message sd_bus_message;
#include <sys/socket.h>
typedef union { uint8_t bytes[16]; uint64_t qwords[2]; } busid;
int sd_bus_new(sd_bus**);
int sd_bus_set_fd(sd_bus*,int,int);
int sd_bus_set_server(sd_bus*,int,busid);
int sd_bus_start(sd_bus*);
int sd_bus_is_ready(sd_bus*);
int sd_bus_get_unique_name(sd_bus*,const char**);
int sd_bus_message_new_method_call(sd_bus*,sd_bus_message**,const char*,const char*,const char*,const char*);
int sd_bus_message_new_method_return(sd_bus_message*,sd_bus_message**);
int sd_bus_message_open_container(sd_bus_message*,char,const char*);
int sd_bus_message_close_container(sd_bus_message*);
int sd_bus_message_enter_container(sd_bus_message*,char,const char*);
int sd_bus_message_exit_container(sd_bus_message*);
int sd_bus_message_peek_type(sd_bus_message*,char*,const char**);
int sd_bus_message_append(sd_bus_message*,const char*,...);
int sd_bus_message_read(sd_bus_message*,const char*,...);
sd_bus_message *sd_bus_message_unref(sd_bus_message*);
int sd_bus_send(sd_bus*,sd_bus_message*,uint64_t*);
int sd_bus_flush(sd_bus*);
int sd_bus_wait(sd_bus*,uint64_t);
int sd_bus_process(sd_bus*,sd_bus_message**);
int sd_bus_message_get_type(sd_bus_message*,uint8_t*);
sd_bus *sd_bus_unref(sd_bus*);
static int mockerr(const char *name,const char *fmt,...){
    va_list args;va_start(args,fmt);
    printf("error=%s ",name);vprintf(fmt,args);printf(" ");va_end(args);
    return -1;
}
#define sd_bus_reply_method_errorf(m,...) mockerr(__VA_ARGS__)
#define sd_bus_reply_method_return(...) 1 /* variadic: RestoreStock now replies "s" (exact/clamped) */
#define sd_event_source_set_time(s,t) 0
#define sd_event_source_set_enabled(s,t) 0
#define sd_bus_message_read(m,t,p) (*(p)=0,1)
#define startup_tuning(p) ((void)0)
#define set_gnome_power_profile(b,p) ((void)0)
#include "callbacks.inc"
#undef sd_bus_message_read
#define REQUIRE(x) do{int rc_=(x);if(rc_<0){fprintf(stderr,"%s rc=%d\n",#x,rc_);exit(3);}}while(0)
static sd_bus_message *receive(sd_bus *b,int want){
    for(int i=0;i<40;i++){
        sd_bus_message *m=NULL;
        int r=sd_bus_process(b,&m); REQUIRE(r);
        if(m){
            uint8_t type; REQUIRE(sd_bus_message_get_type(m,&type));
            if(type==want)return m;
            sd_bus_message_unref(m);
        }
        if(!r) REQUIRE(sd_bus_wait(b,100000));
    }
    abort();
}
static sd_bus *client,*server;
static void status(app_state *st){
    if(!server){
        int fd[2]; REQUIRE(socketpair(AF_UNIX,SOCK_STREAM,0,fd));
        REQUIRE(sd_bus_new(&server));REQUIRE(sd_bus_new(&client));
        REQUIRE(sd_bus_set_fd(server,fd[0],fd[0]));REQUIRE(sd_bus_set_fd(client,fd[1],fd[1]));
        REQUIRE(sd_bus_set_server(server,1,(busid){.bytes={1}}));
        REQUIRE(sd_bus_start(server)); REQUIRE(sd_bus_start(client));
        for(int i=0;i<200&&(sd_bus_is_ready(server)<=0||sd_bus_is_ready(client)<=0);i++){
            REQUIRE(sd_bus_process(client,NULL)); REQUIRE(sd_bus_process(server,NULL));
        }
    }
    const char *dest=NULL;
    sd_bus_message *m=NULL;
    REQUIRE(sd_bus_message_new_method_call(client,&m,dest,"/io/github/powercap/Daemon","io.github.powercap.Daemon","GetStatus"));
    uint64_t serial; REQUIRE(sd_bus_send(client,m,&serial)); REQUIRE(sd_bus_flush(client)); sd_bus_message_unref(m);
    m=receive(server,1); REQUIRE(method_get_status(m,st,NULL)); sd_bus_message_unref(m);
    REQUIRE(sd_bus_flush(server)); m=receive(client,2);
    REQUIRE(sd_bus_message_enter_container(m,'a',"{sv}"));
    while(sd_bus_message_enter_container(m,'e',"sv")>0){
        const char *key,*sig;char type;
        REQUIRE(sd_bus_message_read(m,"s",&key));
        REQUIRE(sd_bus_message_peek_type(m,&type,&sig));
        char fmt[2]={*sig,0};
        REQUIRE(sd_bus_message_enter_container(m,'v',fmt));
        printf(" %s=",key);
        if(*fmt=='s'){const char *v;REQUIRE(sd_bus_message_read(m,"s",&v));printf("%s",v);}
        else if(*fmt=='b'){int v;REQUIRE(sd_bus_message_read(m,"b",&v));printf("%d",v);}
        else if(*fmt=='d'){double v;REQUIRE(sd_bus_message_read(m,"d",&v));printf("%g",v);}
        else abort();
        REQUIRE(sd_bus_message_exit_container(m));REQUIRE(sd_bus_message_exit_container(m));
    }
    REQUIRE(sd_bus_message_exit_container(m));sd_bus_message_unref(m);
}
