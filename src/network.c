#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <stdlib.h>
#include <string.h>

#include "network.h"

/*
 * GetIfTable gives total bytes sent/received per network adapter. Speed =
 * how much those totals grew since last time, divided by the time passed.
 *
 * Catch: Windows lists each real adapter several times (once per driver
 * "filter" layer: QoS, WFP, VirtualBox, ...), all with the same totals.
 * So we count each adapter once, identified by its hardware (MAC) address.
 *
 * The totals are 32-bit and wrap around after 4 GB; unsigned subtraction
 * (new - old) still gives the right difference across one wrap.
 */

#define MAX_ADAPTERS 16
#define MIB_IF_TYPE_LOOPBACK_ 24
#define IF_OPER_UP 5           /* IF_OPER_STATUS_OPERATIONAL */

typedef struct {
    BYTE  mac[8];
    DWORD mac_length;
    DWORD in_bytes;
    DWORD out_bytes;
} Adapter;

static Adapter previous[MAX_ADAPTERS];
static int previous_count = 0;
static DWORD previous_time = 0;

static Adapter *find(Adapter *list, int count, const BYTE *mac, DWORD length)
{
    for (int i = 0; i < count; i++) {
        if (list[i].mac_length == length && memcmp(list[i].mac, mac, length) == 0) {
            return &list[i];
        }
    }
    return NULL;
}

NetworkInfo network_get_info(void)
{
    NetworkInfo info = {0};

    DWORD size = 0;
    GetIfTable(NULL, &size, FALSE);
    MIB_IFTABLE *table = (MIB_IFTABLE *)malloc(size);
    if (!table) return info;

    if (GetIfTable(table, &size, FALSE) != 0) {
        free(table);
        return info;
    }

    /* Collect each real, connected adapter once. */
    Adapter now[MAX_ADAPTERS];
    int count = 0;

    for (DWORD i = 0; i < table->dwNumEntries && count < MAX_ADAPTERS; i++) {
        MIB_IFROW *row = &table->table[i];

        if (row->dwType == MIB_IF_TYPE_LOOPBACK_ ||
            row->dwOperStatus != IF_OPER_UP ||
            row->dwPhysAddrLen == 0 || row->dwPhysAddrLen > 8) {
            continue;
        }
        if (find(now, count, row->bPhysAddr, row->dwPhysAddrLen)) {
            continue;   /* same adapter, another filter layer */
        }

        Adapter *a = &now[count++];
        memcpy(a->mac, row->bPhysAddr, row->dwPhysAddrLen);
        a->mac_length = row->dwPhysAddrLen;
        a->in_bytes = row->dwInOctets;
        a->out_bytes = row->dwOutOctets;
    }
    free(table);

    DWORD time = GetTickCount();
    double seconds = (time - previous_time) / 1000.0;

    if (previous_time != 0 && seconds > 0.05) {
        double down = 0, up = 0;
        for (int i = 0; i < count; i++) {
            Adapter *old = find(previous, previous_count, now[i].mac, now[i].mac_length);
            if (old) {   /* new adapters start counting from the next call */
                down += (DWORD)(now[i].in_bytes - old->in_bytes);
                up   += (DWORD)(now[i].out_bytes - old->out_bytes);
            }
        }
        info.available = TRUE;
        info.down_bytes_per_s = down / seconds;
        info.up_bytes_per_s = up / seconds;
    }

    memcpy(previous, now, sizeof(Adapter) * count);
    previous_count = count;
    previous_time = time;
    return info;
}
