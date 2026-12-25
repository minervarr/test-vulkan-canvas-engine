/* Test-only LD_PRELOAD shim for the audit's sanitize stage.
 *
 * The Vulkan loader dlopen()s every installed ICD/layer, then dlclose()s the
 * ones it does not use. LeakSanitizer reports their exit-time allocations with
 * <unknown module> frames, which no suppression can match. Keeping the
 * libraries mapped makes those frames symbolizable, so tools/lsan.supp can
 * name the system library. Framework code is never affected. */
int dlclose(void *handle) { (void)handle; return 0; }
