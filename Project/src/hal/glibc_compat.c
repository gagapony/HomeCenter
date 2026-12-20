/* Compatibility shim for the RK3566 rootfs (glibc 2.35).
 *
 * The Ubuntu 24.04 / GCC 13 sysroot selects the new GLIBC_2.38 flavor of
 * fmodf, which is used by LVGL's NanoVG and vector code.  The panel rootfs
 * only exports fmodf@GLIBC_2.17.  Bind the calls made by the statically linked
 * LVGL objects to that older symbol.  The wrapper itself is the global fmodf
 * definition used by the executable (and by the plugin DSOs, since ENABLE_EXPORTS
 * puts it in the dynamic symbol table).
 */
extern float __fmodf_glibc217(float x, float y);
__asm__(".symver __fmodf_glibc217, fmodf@GLIBC_2.17");

float fmodf(float x, float y)
{
    return __fmodf_glibc217(x, y);
}
