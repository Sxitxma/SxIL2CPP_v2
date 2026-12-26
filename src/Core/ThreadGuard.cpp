#include "../../include/SxIL2CPP/Core/ThreadGuard.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"

namespace Sx {

ThreadGuard::ThreadGuard() noexcept {
    if (!IsInitialized()) return;

    const Exports& ex = GetExports();
    if (!ex.il2cpp_thread_current || !ex.il2cpp_thread_attach || !ex.il2cpp_domain_get) {
        return;
    }

    thread_ = ex.il2cpp_thread_current();
    if (!thread_) {
        if (Il2CppDomain* domain = ex.il2cpp_domain_get()) {
            thread_   = ex.il2cpp_thread_attach(domain);
            attached_ = (thread_ != nullptr);
        }
    }
}

ThreadGuard::~ThreadGuard() noexcept {
    if (attached_ && thread_ && IsInitialized()) {
        const Exports& ex = GetExports();
        if (ex.il2cpp_thread_detach &&
            (!ex.il2cpp_thread_current || ex.il2cpp_thread_current() == thread_)) {
            ex.il2cpp_thread_detach(thread_);
        }
    }
    thread_   = nullptr;
    attached_ = false;
}

bool IsThreadAttached() noexcept {
    if (!IsInitialized()) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_thread_current ? (ex.il2cpp_thread_current() != nullptr) : false;
}

} // namespace Sx
