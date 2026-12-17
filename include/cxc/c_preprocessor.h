#ifndef C_PREPROCESSOR_H
#define C_PREPROCESSOR_H

#include <stddef.h>
#include <stdbool.h>

#define C_MAX_INCLUDE_PATHS 32
#define C_MAX_LIB_PATHS     32
#define C_MAX_INCLUDE_DEPTH 32

/*
 * c_preprocess_source:
 *   Scans source code for:
 *     #include "file"  (fallback: local -> -I -> -L -> fail)
 *     #include <file>  (fallback: -I -> local -> -L -> fail)
 *     #define / #undef / #if / #ifdef / #ifndef / #elif / #else / #endif / #asm
 *
 *   Splices included file contents into the source stream, guarding against
 *   circular includes up to C_MAX_INCLUDE_DEPTH.
 *
 *   Returns a newly allocated heap buffer with the preprocessed code (caller frees),
 *   or NULL on error.
 */
char *c_preprocess_source(const char *source, const char *filepath,
                          const char **include_paths, int inc_count,
                          const char **lib_paths, int lib_count,
                          char *out_error, size_t err_size);

char *c_preprocess_source_ex(const char *source, const char *filepath,
                             const char **include_paths, int inc_count,
                             const char **lib_paths, int lib_count,
                             bool *io_string_hb,
                             char *out_error, size_t err_size);

#endif /* C_PREPROCESSOR_H */
