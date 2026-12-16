// Metal 298 (issue #27): an HDMI-class instance takes a larger surface only at a drawing size the kernel publishes for its plane (n48_m6x.h n48x_inst_scaled_ok).
// cc -O1 -Wall -Wextra -Werror -o /tmp/t test-scaled298.c
#include <stdio.h>
#include <stdint.h>
#include "n48_m6x.h"
static int bad=0,n=0;
#define CHECK(x) do{++n;if(!(x)){++bad;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
int main(void){
  n48x_desc_set(2u,1920u,1080u,7680u);
  CHECK(!n48x_inst_scaled_ok(2u,2560u,1440u,10240u));   /* the main desktop of issue #27 */
  CHECK(!n48x_inst_scaled_ok(2u,3840u,2160u,15360u));
  CHECK(n48x_inst_scaled_ok(2u,1280u,720u,5120u) == n48x_down_ok(1920u,1080u,1280u,720u));
  n48x_desc_set(2u,3840u,2160u,15360u);
  CHECK(n48x_inst_scaled_ok(2u,5120u,2880u,20480u) && n48x_inst_scaled_ok(2u,6016u,3384u,24064u) && n48x_inst_scaled_ok(2u,6720u,3780u,26880u));
  CHECK(!n48x_inst_scaled_ok(2u,7680u,4320u,30720u) && !n48x_inst_scaled_ok(2u,5120u,2880u,20484u));
  n48x_desc_set(1u,2560u,1440u,10240u);
  CHECK(n48x_inst_scaled_ok(1u,4480u,2520u,17920u) && !n48x_inst_scaled_ok(1u,3840u,2160u,15360u));
  CHECK(n48x_dp_scaled_ok(1920u,1080u,2560u,1440u,10240u));   /* the DP keeps its rule */
  printf("t298: %d checks, %d failed\n",n,bad); return bad;
}
