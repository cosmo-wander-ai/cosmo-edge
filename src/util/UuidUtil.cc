// UuidUtil — Uuid Util implementation.

#include "util/UuidUtil.h"

#include "uuid.h"

namespace cosmo::util {

void GenerateUUID(UuidText& out) noexcept {
    uuid_t value;
    uuid_generate(value);
    uuid_unparse(value, out.data());
}

std::string GenerateUUID() {
    UuidText out;
    GenerateUUID(out);
    return out.data();
}

}  // namespace cosmo::util
