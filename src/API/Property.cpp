#include "../../include/SxIL2CPP/API/Property.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"

namespace Sx {

std::string_view Property::Name() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_property_get_name) return {};
    const char* n = ex.il2cpp_property_get_name(const_cast<PropertyInfo*>(raw_));
    return n ? std::string_view(n) : std::string_view{};
}

Sx::Class Property::Parent() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_property_get_parent) return {};
    return Sx::Class(ex.il2cpp_property_get_parent(const_cast<PropertyInfo*>(raw_)));
}

uint32_t Property::Flags() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_property_get_flags) return 0;
    return ex.il2cpp_property_get_flags(const_cast<PropertyInfo*>(raw_));
}

Method Property::Getter() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_property_get_get_method) return {};
    return Method(ex.il2cpp_property_get_get_method(const_cast<PropertyInfo*>(raw_)));
}

Method Property::Setter() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_property_get_set_method) return {};
    return Method(ex.il2cpp_property_get_set_method(const_cast<PropertyInfo*>(raw_)));
}

} // namespace Sx
