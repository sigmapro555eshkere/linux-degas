#include <linux/kstrtox.h>
#include <linux/libfdt_env.h>

#define strtoul simple_strtoull
#define strchr(s, c) memchr(s, c, strlen(s) + 1)

#include "../scripts/dtc/libfdt/fdt_overlay.c"
