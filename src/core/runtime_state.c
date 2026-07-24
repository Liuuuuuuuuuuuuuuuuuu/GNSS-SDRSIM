#include "globals.h"

#include <stdatomic.h>

static atomic_int s_runtime_abort = 0;

typedef struct {
    double lat_deg;
    double lon_deg;
    int valid;
    pthread_mutex_t mutex;
} receiver_state_t;

static receiver_state_t s_receiver = {
    .lat_deg = 0.0,
    .lon_deg = 0.0,
    .valid = 0,
    .mutex = PTHREAD_MUTEX_INITIALIZER,
};

int runtime_abort_requested(void)
{
    return atomic_load_explicit(&s_runtime_abort, memory_order_acquire);
}

void runtime_abort_request(void)
{
    atomic_store_explicit(&s_runtime_abort, 1, memory_order_release);
}

void runtime_abort_clear(void)
{
    atomic_store_explicit(&s_runtime_abort, 0, memory_order_release);
}

void receiver_state_set(double lat_deg, double lon_deg)
{
    pthread_mutex_lock(&s_receiver.mutex);
    s_receiver.lat_deg = lat_deg;
    s_receiver.lon_deg = lon_deg;
    s_receiver.valid = 1;
    pthread_mutex_unlock(&s_receiver.mutex);
}

void receiver_state_clear(void)
{
    pthread_mutex_lock(&s_receiver.mutex);
    s_receiver.valid = 0;
    pthread_mutex_unlock(&s_receiver.mutex);
}

int receiver_state_get(double *lat_deg, double *lon_deg)
{
    pthread_mutex_lock(&s_receiver.mutex);
    const int valid = s_receiver.valid;
    if (valid) {
        if (lat_deg) *lat_deg = s_receiver.lat_deg;
        if (lon_deg) *lon_deg = s_receiver.lon_deg;
    }
    pthread_mutex_unlock(&s_receiver.mutex);
    return valid;
}
