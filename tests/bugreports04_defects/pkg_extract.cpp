#include <zlib.h>

#include "defects.h"

static int UncompressOrIgnore(Bytef* to, uLongf* to_size, const Bytef* from, uLong size) {
    const int result = uncompress(to, to_size, from, size);
    return defects::Has(defects::Defect::kIgnoreUnpacking) ? Z_OK : result;
}

#undef uncompress
#define uncompress UncompressOrIgnore
#include "../../launcher/pkg_extract.cpp"
