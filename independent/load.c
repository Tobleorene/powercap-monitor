#include "pc_core.h"
#include <stdio.h>
#include <string.h>
int main(void){
 pc_paths p={"fx","state"};
 int64_t a=-1,b=-1,c=-1,d=-1,x=-1,y=-1;
 int n=-1;pc_zone_stock stocks[PC_RAPL_MAX_ZONES],zero[PC_RAPL_MAX_ZONES];
 memset(stocks,0xa5,sizeof stocks);memset(zero,0,sizeof zero);
 int l=pc_state_load(&p,&a,&b,&c,&d);
 int z=pc_state_load_zones(&p,&x,&y,stocks,PC_RAPL_MAX_ZONES,&n);
 printf("legacy=%d outputs=%ld,%ld,%ld,%ld legacyCleared=%d zones=%d target=%ld peak=%ld n=%d cleared=%d",l,a,b,c,d,!a&&!b&&!c&&!d,z,x,y,n,!n&&!x&&!y&&!memcmp(stocks,zero,sizeof zero));
 for(int i=0;i<n;i++)printf(" %s=%ld/%ld",stocks[i].id,stocks[i].pl1_uw,stocks[i].pl2_uw);
 puts("");
}
