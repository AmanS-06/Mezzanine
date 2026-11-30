#ifndef GPU_H
#define GPU_H

#include <windows.h>

/*
 * NVIDIA GPU stats, read from nvidia-smi.exe, which ships with every
 * NVIDIA driver (see gpu.c). No extra software or admin rights needed.
 * `available` is FALSE until the first reading arrives (about a second
 * after start), and always on PCs without an NVIDIA GPU.
 */
typedef struct {
    BOOL   available;
    double usage_percent;     /* how busy the GPU is */
    int    temperature_c;
    double vram_used_mb;
    double vram_total_mb;
} GpuInfo;

GpuInfo gpu_get_info(void);

/* Unload NVML (when GPU stats are turned off, or on exit). */
void gpu_shutdown(void);

#endif
