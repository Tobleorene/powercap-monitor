static double request;
static int missing, unavailable;
static auth_request *pending;
#define sd_bus_slot_unref(x) ((void)0)
#define sd_bus_message_unref(x) ((void)0)
#define sd_bus_message_ref(x) (x)
#define sd_bus_message_get_sender(x) "mock"
#define sender_is_root(...) false
#define sd_bus_error_setf(...) (-1)
#define check_polkit_async(bus,sender,action,ar) (unavailable?-1:(pending=ar,0))
#undef sd_bus_message_read
#define sd_bus_message_read(m,s,p) (missing?-1:(*(p)=request,1))
#include "method.inc"
