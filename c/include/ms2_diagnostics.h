#ifndef MS2_DIAGNOSTICS_H
#define MS2_DIAGNOSTICS_H
#include "native_music.h"
#include "ms2_project.h"
/* All return 0 on success and -1 on failure. Destination folder must exist. */
int mc_sha256_file(const char *path, char hex[65]);
int mc_dump_native(const nm_performance *, const char *folder, const char *stem, char *error, size_t error_size);
int mc_dump_projection(const mc_projection *, const nm_performance *, const char *folder, const char *stem, char *error, size_t error_size);
#endif
