#ifndef PORT_ROM_PATCH_H
#define PORT_ROM_PATCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PORT_ROM_PATCH_UNKNOWN = 0,
    PORT_ROM_PATCH_IPS,
    PORT_ROM_PATCH_IPS32,
    PORT_ROM_PATCH_BPS,
    PORT_ROM_PATCH_UPS,
    PORT_ROM_PATCH_VCDIFF,
} PortRomPatchFormat;

PortRomPatchFormat Port_RomPatch_DetectFormat(const uint8_t* patch, size_t patchLen);
const char* Port_RomPatch_FormatName(PortRomPatchFormat fmt);
bool Port_RomPatch_HasPatchExtension(const char* path);

/* Apply an IPS, IPS32, BPS, UPS, or uncompressed VCDIFF/xdelta3 patch in memory.
 * On success returns true, allocates *outBuf (caller frees with free()), and sets
 * *outLen. If outArmCodeChangedBytes != NULL, it receives the number of differing
 * bytes inside the GBA ARM code region [0x000200, min(0x0B0000, min(srcLen, *outLen))).
 * On failure returns false and writes a human-readable message to errBuf. */
bool Port_RomPatch_Apply(const uint8_t* src, size_t srcLen, const uint8_t* patch, size_t patchLen, size_t maxOutLen,
                         uint8_t** outBuf, size_t* outLen, size_t* outArmCodeChangedBytes, char* errBuf,
                         size_t errBufSize);

#ifdef __cplusplus
}
#endif

#endif /* PORT_ROM_PATCH_H */
