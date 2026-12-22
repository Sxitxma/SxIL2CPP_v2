#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"

namespace Sx {

namespace Detail {

Il2CppObject* ValueBoxRaw(Il2CppClass* klass, void* data) noexcept {
    if (!klass || !data) return nullptr;
    const Exports& ex = GetExports();
    return ex.il2cpp_value_box ? ex.il2cpp_value_box(klass, data) : nullptr;
}

} // namespace Detail

Sx::Class Object::GetClass() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_get_class) return {};
    return Sx::Class(ex.il2cpp_object_get_class(raw_));
}

bool Object::Is(Sx::Class klass) const noexcept {
    if (!raw_ || !klass.Valid()) return false;
    const Sx::Class selfClass = GetClass();
    return selfClass.Valid() && klass.IsAssignableFrom(selfClass);
}

Sx::Field Object::Field(std::string_view name) const {
    const Sx::Class cls = GetClass();
    return cls.Valid() ? cls.Field(name) : Sx::Field{};
}

} // namespace Sx
