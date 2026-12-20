# librga C API headers

These are the `RgaApi.h`, `drmrga.h` and `rga.h` headers corresponding to the
Rockchip librga 1.3.1 C API shipped on the RK3566 rootfs.  They are Apache-2.0
licensed; the original copyright notices are kept in each file.

HomeCtl uses only `c_RkRgaInit()` and `c_RkRgaBlit()`, loaded at runtime with
`dlopen("librga.so.2")`.  Keeping the headers here makes the build independent
of the vendor SDK while matching the ABI of the binary on the device.
