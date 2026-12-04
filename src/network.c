#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <stdlib.h>
#include <string.h>

#include "network.h"

/*
 * Windows keeps a running total of bytes sent/received per network
 * adapter. Speed = how much those totals grew since last time, divided by
 * the time passed.
 *
 * Catch: Windows lists each real adapter several times (once per driver
 * "filter" layer: QoS, WFP, VirtualBox, ...), all with the same totals.
 * So we count each adapter once, identified by its hardware (MAC) address.
 *
 * Speed trick: reading the whole list (GetIfTable, ~50 entries here) takes
 * several milliseconds, but reading single entries (GetIfEntry) takes a
 * few hundredths of one. So each second we only read:
 *   - the connected adapters we count (same counters, same numbers), and
 *   - one entry per disconnected adapter (Ethernet port, Bluetooth, ...),
 *     so plugging in a cable or joining Wi-Fi is noticed right away.
 * Anything changing triggers a full re-read of the list. It's also re-read
 * every RESCAN_SECONDS, to notice brand-new hardware (e.g. a USB adapter).
 *
 * The totals are 32-bit and wrap around after 4 GB; unsigned subtraction
 * (new - old) still gives the right difference across one wrap.
 */

#define MAX_ADAPTERS 16
#define RESCAN_SECONDS 30
#define MIB_IF_TYPE_LOOPBACK_ 24
#define IF_OPER_UP 5           /* IF_OPER_STATUS_OPERATIONAL */
#define OK_ 0                  /* NO_ERROR (missing from older MinGW headers) */
#define BUFFER_TOO_SMALL_ 122  /* ERROR_INSUFFICIENT_BUFFER */

typedef struct {
    DWORD index;               /* which entry to read with GetIfEntry */
    BYTE  mac[8];
    DWORD mac_length;
    DWORD in_bytes;
    DWORD out_bytes;
} Adapter;

static Adapter previous[MAX_ADAPTERS];
static int previous_count = 0;
static DWORD previous_time = 0;
static DWORD last_scan_time = 0;

/* Disconnected adapters, one entry each, watched for coming online. */
static Adapter waiting[MAX_ADAPTERS];
static int waiting_count = 0;

/* Reused between full scans (it's a few KB). */
static MIB_IFTABLE *table = NULL;
static DWORD table_size = 0;

static Adapter *find(Adapter *list, int count, const BYTE *mac, DWORD length)
{
    for (int i = 0; i < count; i++) {
        if (list[i].mac_length == length && memcmp(list[i].mac, mac, length) == 0) {
            return &list[i];
        }
    }
    return NULL;
}

/* Is this a real, connected adapter? */
static BOOL usable(const MIB_IFROW *row)
{
    return row->dwType != MIB_IF_TYPE_LOOPBACK_ &&
           row->dwOperStatus == IF_OPER_UP &&
           row->dwPhysAddrLen > 0 && row->dwPhysAddrLen <= 8;
}

static void take(Adapter *a, const MIB_IFROW *row)
{
    a->index = row->dwIndex;
    memcpy(a->mac, row->bPhysAddr, row->dwPhysAddrLen);
    a->mac_length = row->dwPhysAddrLen;
    a->in_bytes = row->dwInOctets;
    a->out_bytes = row->dwOutOctets;
}

/* Full scan: every real, connected adapter, once each. -1 = failed. */
static int scan_all(Adapter *now)
{
    DWORD size = table_size;
    DWORD result = table ? GetIfTable(table, &size, FALSE) : BUFFER_TOO_SMALL_;

    if (result == BUFFER_TOO_SMALL_) {          /* (re)grow the buffer */
        free(table);
        table = NULL;
        table_size = 0;
        size = 0;
        GetIfTable(NULL, &size, FALSE);
        size += 4 * sizeof(MIB_IFROW);                  /* room for a few more */
        table = (MIB_IFTABLE *)malloc(size);
        if (!table) return -1;
        table_size = size;
        result = GetIfTable(table, &size, FALSE);
    }
    if (result != OK_) return -1;

    int count = 0;
    for (DWORD i = 0; i < table->dwNumEntries && count < MAX_ADAPTERS; i++) {
        MIB_IFROW *row = &table->table[i];
        if (!usable(row) || find(now, count, row->bPhysAddr, row->dwPhysAddrLen)) {
            continue;   /* not real/connected, or another filter layer */
        }
        take(&now[count++], row);
    }

    /* Disconnected adapters: remember one entry each, to watch. */
    waiting_count = 0;
    for (DWORD i = 0; i < table->dwNumEntries && waiting_count < MAX_ADAPTERS; i++) {
        MIB_IFROW *row = &table->table[i];
        if (row->dwType == MIB_IF_TYPE_LOOPBACK_ || usable(row) ||
            row->dwPhysAddrLen == 0 || row->dwPhysAddrLen > 8 ||
            find(now, count, row->bPhysAddr, row->dwPhysAddrLen) ||
            find(waiting, waiting_count, row->bPhysAddr, row->dwPhysAddrLen)) {
            continue;   /* counted already, watched already, or not real */
        }
        take(&waiting[waiting_count++], row);
    }
    return count;
}

/* Quick update: just the adapters found last time. -1 = list changed. */
static int read_known(Adapter *now)
{
    for (int i = 0; i < previous_count; i++) {
        MIB_IFROW row;
        ZeroMemory(&row, sizeof(row));
        row.dwIndex = previous[i].index;
        if (GetIfEntry(&row) != OK_ || !usable(&row) ||
            row.dwPhysAddrLen != previous[i].mac_length ||
            memcmp(row.bPhysAddr, previous[i].mac, row.dwPhysAddrLen) != 0) {
            return -1;  /* gone, disconnected or replaced: do a full scan */
        }
        take(&now[i], &row);
    }

    /* A disconnected adapter that's now connected: do a full scan. */
    for (int i = 0; i < waiting_count; i++) {
        MIB_IFROW row;
        ZeroMemory(&row, sizeof(row));
        row.dwIndex = waiting[i].index;
        if (GetIfEntry(&row) != OK_ || usable(&row)) {
            return -1;
        }
    }
    return previous_count;
}

NetworkInfo network_get_info(void)
{
    NetworkInfo info = {0};
    Adapter now[MAX_ADAPTERS];
    DWORD time = GetTickCount();

    int count = -1;
    if (previous_time != 0 && time - last_scan_time < RESCAN_SECONDS * 1000) {
        count = read_known(now);
    }
    if (count < 0) {
        count = scan_all(now);
        if (count < 0) return info;
        last_scan_time = time;
    }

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
