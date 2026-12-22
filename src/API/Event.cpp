#include "../../include/SxIL2CPP/API/Event.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"

#include <cstdint>

namespace Sx {

namespace {

// Stable IL2CPP EventInfo ABI view (internal to .cpp only)
struct EventView {
    const char*       name;
    const Il2CppType* type;
    Il2CppClass*      parent;
    const MethodInfo* add;
    const MethodInfo* remove;
    const MethodInfo* raise;
    uint32_t          token;
};

static_assert(offsetof(EventView, add) == 3 * sizeof(void*), "EventInfo layout check");

inline const EventView* AsEventView(const EventInfo* raw) noexcept {
    return reinterpret_cast<const EventView*>(raw);
}

} // namespace

std::string_view Event::Name() const noexcept {
    if (!raw_) return {};
    const char* n = AsEventView(raw_)->name;
    return n ? std::string_view(n) : std::string_view{};
}

Sx::Type Event::GetType() const noexcept {
    if (!raw_) return {};
    return Sx::Type(AsEventView(raw_)->type);
}

Sx::Type Event::Type() const noexcept {
    return GetType();
}

Sx::Class Event::Parent() const noexcept {
    if (!raw_) return {};
    return Sx::Class(AsEventView(raw_)->parent);
}

Method Event::Adder() const noexcept {
    if (!raw_) return {};
    return Method(AsEventView(raw_)->add);
}

Method Event::Remover() const noexcept {
    if (!raw_) return {};
    return Method(AsEventView(raw_)->remove);
}

Method Event::Raiser() const noexcept {
    if (!raw_) return {};
    return Method(AsEventView(raw_)->raise);
}

bool Event::Subscribe(Object instance, Object delegate) const {
    const Method adder = Adder();
    if (!adder.Valid() || !delegate.Valid()) return false;
    return adder.TryRuntimeInvoke<void>(instance, delegate).Ok();
}

bool Event::Unsubscribe(Object instance, Object delegate) const {
    const Method remover = Remover();
    if (!remover.Valid() || !delegate.Valid()) return false;
    return remover.TryRuntimeInvoke<void>(instance, delegate).Ok();
}

} // namespace Sx
