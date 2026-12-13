// SPDX-License-Identifier: GPL-2.0-only
/* HACK(degas): Supply the conninfra properties normally published by Android init. */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <unistd.h>

#define GPS_RECORD "/data/gps-factory"
#define GPS_PAYLOAD_SIZE 52

static const struct {
    const char *name;
    const char *value;
} device_properties[] = {
    {"persist.vendor.connsys.chipid", "0x6897"},
    {"vendor.connsys.gps.adie.chipid", "0x6637"},
    {"vendor.connsys.driver.ready", "yes"},
};

int property_get(const char *name, char *value, const char *default_value)
{
    if (!strcmp(name, "vendor.service.nvram_init") && access(GPS_RECORD, R_OK) == 0)
        return snprintf(value, PROP_VALUE_MAX, "Ready");

    for (size_t i = 0; i < sizeof(device_properties) / sizeof(device_properties[0]); i++) {
        if (strcmp(name, device_properties[i].name) == 0) {
            return snprintf(value, PROP_VALUE_MAX, "%s", device_properties[i].value);
        }
    }

    int (*original)(const char *, char *, const char *) = dlsym(RTLD_NEXT, "property_get");
    if (original)
        return original(name, value, default_value);
    return snprintf(value, PROP_VALUE_MAX, "%s", default_value ? default_value : "");
}

/* HACK(degas): HyperOS mnld reads one factory record through libnvram.
 * The private root has no Android NVRAM service or writable partitions.
 * Keep the two-byte file trailer outside mnld's 52-byte destination.
 */
struct nvram_file {
    int fd;
    int lid;
    int read_only;
};

static _Thread_local int gps_fd = -1;

struct nvram_file NVM_GetFileDesc(int lid, int *size, int *count, bool read_only)
{
    struct nvram_file result = {-1, lid, 1};
    struct stat st;

    if (!read_only || !size || !count || gps_fd != -1)
        return result;

    /* mnld closes its own handle after looking up the LID. */
    void *custom = dlopen("libcustom_nvram.so", RTLD_NOW | RTLD_LOCAL);
    if (!custom)
        return result;
    const int *gps_lid = dlsym(custom, "iAP_CFG_CUSTOM_FILE_GPS_LID");
    bool matches = gps_lid && *gps_lid == lid;
    dlclose(custom);
    if (!matches)
        return result;

    int fd = open(GPS_RECORD, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return result;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != 0 ||
        st.st_size != GPS_PAYLOAD_SIZE + 2) {
        close(fd);
        return result;
    }

    *size = GPS_PAYLOAD_SIZE;
    *count = 1;
    result.fd = gps_fd = fd;
    return result;
}

bool NVM_CloseFileDesc(struct nvram_file file)
{
    if (gps_fd < 0 || file.fd != gps_fd)
        return false;
    gps_fd = -1;
    return close(file.fd) == 0;
}
