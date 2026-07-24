#include "globals.h"

#include <pthread.h>
#include <stdio.h>

enum { kIterations = 50000 };
static int g_failed = 0;

static void *writer_thread(void *unused)
{
    (void)unused;
    for (int i = 1; i <= kIterations; ++i) {
        receiver_state_set((double)i, (double)-i);
    }
    return NULL;
}

static void *reader_thread(void *unused)
{
    (void)unused;
    for (int i = 0; i < kIterations; ++i) {
        double lat = 0.0;
        double lon = 0.0;
        if (receiver_state_get(&lat, &lon) && lat + lon != 0.0) {
            g_failed = 1;
            break;
        }
    }
    return NULL;
}

int main(void)
{
    runtime_abort_clear();
    if (runtime_abort_requested()) return 1;
    runtime_abort_request();
    if (!runtime_abort_requested()) return 1;
    runtime_abort_clear();

    receiver_state_clear();
    pthread_t writer;
    pthread_t reader;
    if (pthread_create(&writer, NULL, writer_thread, NULL) != 0 ||
        pthread_create(&reader, NULL, reader_thread, NULL) != 0) {
        return 1;
    }
    pthread_join(writer, NULL);
    pthread_join(reader, NULL);
    if (g_failed) {
        fputs("[global-state-test][fail] torn receiver snapshot\n", stderr);
        return 1;
    }
    puts("[global-state-test] PASS");
    return 0;
}
