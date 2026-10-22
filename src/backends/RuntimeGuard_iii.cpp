#include "RuntimeGuard.h"

namespace XBase::Detail::RuntimeGuard {

bool Init() {
    return true;
}

void Shutdown() {
}

bool IsRuntimeSafe(bool) {
    return true;
}

} // namespace XBase::Detail::RuntimeGuard
