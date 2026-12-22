# depth10

The colour depth of the desktop, 24-bit (ARGB8888) or 30-bit (ARGB2101010, 10 bits per colour), at the same size and rate, on every display.
The driver offers 30-bit only where the monitor's EDID and the link carry 10 bits.

    clang -fobjc-arc -framework Foundation -framework CoreGraphics -framework IOKit depth.m -o depth
    ./depth        # list
    ./depth 30     # 10-bit on every display that offers it
    ./depth 24     # 8-bit, and the login agent leaves the displays alone from then on
    ./depth try    # 10-bit until the next log-out

`depth auto` is the login agent (`com.navi48.depth`, `/usr/local/navi48/depth10/depth`): it switches every display that offers 30-bit to it, also after
a mode change. Log `/private/tmp/rdna4-depth.log`.
