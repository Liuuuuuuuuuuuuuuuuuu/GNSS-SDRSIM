#include "esp32_rid_serial.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int g_esp32_fd = -1;
static char g_esp32_port[128] = {0};
static double g_esp32_last_lat = 0.0;
static double g_esp32_last_lon = 0.0;
static int g_esp32_last_valid = 0;
static struct timespec g_esp32_last_send_ts = {0, 0};

static double esp32_env_double(const char *name, double fallback) {
    const char *v = getenv(name);
    if (!v || !v[0]) return fallback;
    return atof(v);
}

/* Auto-detect the ESP32 serial port: env override, else the first present
 * /dev/ttyUSB* or /dev/ttyACM* node. */
static int esp32_detect_port(char *out, size_t out_sz) {
    const char *env_port = getenv("BDS_ESP32_RID_PORT");
    if (env_port && env_port[0]) {
        snprintf(out, out_sz, "%s", env_port);
        return access(out, F_OK) == 0 ? 0 : -1;
    }
    for (int i = 0; i < 8; ++i) {
        snprintf(out, out_sz, "/dev/ttyUSB%d", i);
        if (access(out, F_OK) == 0) return 0;
    }
    for (int i = 0; i < 8; ++i) {
        snprintf(out, out_sz, "/dev/ttyACM%d", i);
        if (access(out, F_OK) == 0) return 0;
    }
    return -1;
}

static int esp32_open_port(void) {
    char port[128];
    if (esp32_detect_port(port, sizeof(port)) != 0) {
        return -1;
    }
    if (g_esp32_fd >= 0 && strcmp(port, g_esp32_port) == 0) {
        return g_esp32_fd; /* already open on the same device */
    }
    if (g_esp32_fd >= 0) {
        close(g_esp32_fd);
        g_esp32_fd = -1;
    }
    int fd = open(port, O_WRONLY | O_NOCTTY | O_NDELAY);
    if (fd < 0) {
        return -1;
    }
    struct termios tio;
    memset(&tio, 0, sizeof(tio));
    if (tcgetattr(fd, &tio) == 0) {
        cfsetispeed(&tio, B115200);
        cfsetospeed(&tio, B115200);
        tio.c_cflag = (tio.c_cflag & ~CSIZE) | CS8;
        tio.c_cflag |= CLOCAL | CREAD;
        tio.c_cflag &= ~(PARENB | CSTOPB);
        tio.c_iflag = 0;
        tio.c_oflag = 0;
        tio.c_lflag = 0;
        tcsetattr(fd, TCSANOW, &tio);
    }
    snprintf(g_esp32_port, sizeof(g_esp32_port), "%s", port);
    g_esp32_fd = fd;
    return g_esp32_fd;
}

void esp32_rid_serial_set_observer_pos(double lat_deg, double lon_deg) {
    if (g_esp32_last_valid &&
        fabs(lat_deg - g_esp32_last_lat) < 1e-7 &&
        fabs(lon_deg - g_esp32_last_lon) < 1e-7) {
        return; /* unchanged: skip duplicate CONFIG writes */
    }

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (g_esp32_last_send_ts.tv_sec != 0) {
        double elapsed_s = (double)(now.tv_sec - g_esp32_last_send_ts.tv_sec) +
                           (double)(now.tv_nsec - g_esp32_last_send_ts.tv_nsec) / 1e9;
        if (elapsed_s < 0.5) {
            return; /* rate-limit: at most 2 CONFIG writes per second */
        }
    }

    int fd = esp32_open_port();
    if (fd < 0) {
        return; /* no ESP32 attached: best-effort no-op */
    }

    const double xmin = esp32_env_double("BDS_ESP32_RID_XMIN", -400.0);
    const double xmax = esp32_env_double("BDS_ESP32_RID_XMAX", 400.0);
    const double ymin = esp32_env_double("BDS_ESP32_RID_YMIN", -400.0);
    const double ymax = esp32_env_double("BDS_ESP32_RID_YMAX", 400.0);
    const double radius = esp32_env_double("BDS_ESP32_RID_RADIUS", 150.0);

    char line[256];
    int n = snprintf(line, sizeof(line), "CONFIG,%.8f,%.8f,%.0f,%.0f,%.0f,%.0f,%.0f\n",
                      lat_deg, lon_deg, xmin, xmax, ymin, ymax, radius);
    if (n > 0) {
        ssize_t written = write(fd, line, (size_t)n);
        (void)written; /* best-effort: ESP32 may not ACK synchronously */
    }

    g_esp32_last_lat = lat_deg;
    g_esp32_last_lon = lon_deg;
    g_esp32_last_valid = 1;
    g_esp32_last_send_ts = now;
}

void esp32_rid_serial_close(void) {
    if (g_esp32_fd >= 0) {
        close(g_esp32_fd);
        g_esp32_fd = -1;
    }
    g_esp32_port[0] = '\0';
}
