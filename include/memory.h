
#ifndef MEMORY_H
#define MEMORY_H

typedef struct {
    unsigned long long used_mb;
    unsigned long long total_mb;
    double usage_percent;
} MemoryInfo;

MemoryInfo memory_get_info(void);

#endif
