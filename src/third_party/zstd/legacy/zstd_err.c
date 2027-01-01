/* The one function zstd_v06.c takes from zstd's common code: an error's
   name. G Tool only checks for errors, so one name does for all of them. */
#include "../common/error_private.h"

const char* ERR_getErrorString(ERR_enum code) {
    (void)code;
    return "zstd: the data could not be unpacked";
}
