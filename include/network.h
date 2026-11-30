#ifndef NETWORK_H
#define NETWORK_H

#include <windows.h>

/* Current download/upload speed over all network adapters, in bytes/s. */
typedef struct {
    BOOL   available;          /* FALSE on the very first call (no speed yet) */
    double down_bytes_per_s;
    double up_bytes_per_s;
} NetworkInfo;

/* Speed since the previous call. Call it about once a second. */
NetworkInfo network_get_info(void);

#endif
