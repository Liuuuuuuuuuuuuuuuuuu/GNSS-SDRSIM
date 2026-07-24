#include "rid_runtime_utils.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

int rid_iface_name_valid(const char *iface)
{
    if (!iface || !iface[0]) return 0;
    const size_t len = strlen(iface);
    if (len > 63) return 0;
    for (size_t i = 0; i < len; ++i) {
        const unsigned char c = (unsigned char)iface[i];
        if (!isalnum(c) && c != '_' && c != '-' && c != '.' && c != ':') {
            return 0;
        }
    }
    return 1;
}

int rid_hci_name_valid(const char *name)
{
    if (!name || strncmp(name, "hci", 3) != 0 || !name[3]) return 0;
    for (const char *p = name + 3; *p; ++p) {
        if (!isdigit((unsigned char)*p)) return 0;
    }
    return 1;
}

int rid_udp_port_valid(const char *port)
{
    if (!port || !port[0]) return 0;
    char *end = NULL;
    errno = 0;
    const long value = strtol(port, &end, 10);
    return errno == 0 && end && *end == '\0' &&
           value >= 1 && value <= 65535;
}
