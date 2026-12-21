#ifndef PORT_ROM_PICKER_H
#define PORT_ROM_PICKER_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the native file picker, validates the selected ROM, and installs
 * it as baserom.gba next to the executable (in the data dir for
 * Picori.app). Returns 0 on success. */
int Port_RomPicker_PromptAndInstall(void);

/* Path the last successful pick was written to, or NULL if none yet. */
const char* Port_RomPicker_InstalledPath(void);

/* Opens the native file picker to choose a ROM patch (.ips/.bps/.ups/.xdelta/.delta/.vcdiff).
 * Copies the selected path into outPath and returns 0 on success, -1 on cancel/unsupported. */
int Port_RomPicker_PromptForPatch(char* outPath, size_t outCap);

/* Shared ROM validation helpers: exact retail hashes plus structural check
 * for patched/fan-translated Minish Cap ROMs (16-32 MiB). */
bool Port_RomPicker_IsKnownRetailSha1(const void* data, size_t len);
const char* Port_RomPicker_ValidateRomBuffer(const void* data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* PORT_ROM_PICKER_H */
