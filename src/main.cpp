#include "platform.h"
#include "shared.h"
#include <cstdio>
#include <cstring>

int main(int argc, char **argv) {
    if (argc >= 2 && (strcmp(argv[1], "--copy1") == 0 ||
                      strcmp(argv[1], "--copy2") == 0)) {
        printf("copy mode: %s\n", argv[1]);
        return 0;
    }

    if (!shared_open("lab3")) {
        fprintf(stderr, "shared_open failed\n");
        return 1;
    }

    SharedData *d = shared_data();
    printf("pid=%lld attached=%d counter=%lld leader=%lld\n",
           (long long)my_pid(), d->attached,
           (long long)d->counter, (long long)d->leader_pid);

    shared_lock();
    d->counter += 1;
    shared_unlock();

    printf("after increment: counter=%lld\n", (long long)d->counter);

    shared_close();
    return 0;
}