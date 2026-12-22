#include "../../include/SxIL2CPP/API/Assembly.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"

namespace Sx {

Image Assembly::GetImage() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_assembly_get_image) return {};
    return Image(ex.il2cpp_assembly_get_image(raw_));
}

std::string_view Assembly::Name() const noexcept {
    Image img = GetImage();
    return img ? img.Name() : std::string_view{};
}

} // namespace Sx
