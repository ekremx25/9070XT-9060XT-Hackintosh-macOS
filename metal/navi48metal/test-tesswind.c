// test-tesswind.c: the turn of a tessellated patch's triangles, worked out from the two domains (host only).
// A patch p = u * P0 + v * P1 + w * P2 whose triangle (u=1, v=1, w=1 corner) turns clockwise ON SCREEN must stay clockwise with the order Metal calls
// counter-clockwise (v up), and that same turn is VertexOrderCw for Vulkan (v down).
#include <stdio.h>
#include "n48_tess.h"
static int bad;
#define CK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
// signed area of the corners taken in the order u, v, w in the (u, v) plane; vdown: the v axis points down. > 0: counter-clockwise as seen.
static double area(int vdown) {
    const double s = vdown ? -1 : 1, x[3] = { 1, 0, 0 }, y[3] = { 0, s, 0 };
    return (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
}
int main(void) {
    const unsigned metalKeeps = area(0) > 0 ? 1u : 0u;    // MTLWinding: 0 clockwise, 1 counter-clockwise; the one that keeps the order of the control points
    const unsigned vulkanKeeps = area(1) > 0 ? 1u : 0u;   // 0 VertexOrderCw, 1 VertexOrderCcw
    CK(metalKeeps == 1u); CK(vulkanKeeps == 0u);
    CK(n48t_spirv_winding(metalKeeps, 0) == vulkanKeeps);
    CK(n48t_spirv_winding(!metalKeeps, 0) == !vulkanKeeps);
    for (unsigned w = 0; w < 2; w++) CK(n48t_spirv_winding(w, 1) == w);   // the switch: as Metal 320 had it
    printf(bad ? "test-tesswind: %d FAILED\n" : "test-tesswind: ok\n", bad);
    return bad != 0;
}
