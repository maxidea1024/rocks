#include <Collision/MaterialMaskData.h>
#include <Core/Math/MathUtility.h>

// 물리 재질 마스크의 텍셀 읽기와 검사다(Docs/Design/PhysicsModule 14.3절).
namespace rocks {

namespace material_mask_data_file {

namespace {

constexpr uint32 CellBits = 4;
constexpr uint8 CellMask = 0xF;

bool IsKnownCell(uint8 cell) noexcept {
    return cell < MaterialMaskColorCount || cell == MaterialMaskNoColor;
}

// 좌표를 [0, 1]로 옮긴다. 계약: 유한한 값.
double Address(double value, MaterialMaskAddress address) noexcept {
    switch (address) {
    case MaterialMaskAddress::Clamp:
        return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
    case MaterialMaskAddress::Mirror: {
        const double size = value < 0.0 ? -value : value;
        const double part = size - 2.0 * math::Floor(size * 0.5);
        return part > 1.0 ? 2.0 - part : part;
    }
    case MaterialMaskAddress::Wrap:
        break;
    }

    return value - math::Floor(value);
}

// [0, 1]의 좌표가 가리키는 텍셀이다. 1.0과 반올림으로 끝에 닿은 값은 마지막 텍셀이다.
uint32 TexelOf(double part, uint32 size) noexcept {
    const uint32 texel = static_cast<uint32>(part * static_cast<double>(size));
    return texel < size ? texel : size - 1;
}

} // namespace

} // namespace material_mask_data_file

using namespace material_mask_data_file;

uint8 MaterialMaskData::ColorAt(double u, double v) const noexcept {
    if (width == 0 || height == 0 || !math::IsFinite(u) || !math::IsFinite(v)) {
        return MaterialMaskNoColor;
    }

    const uint32 x = TexelOf(Address(u, addressX), width);
    const uint32 y = TexelOf(Address(v, addressY), height);
    const uint8 pair = cells[MaterialMaskRowBytes(width) * y + x / 2];
    return static_cast<uint8>((pair >> ((x % 2) * CellBits)) & CellMask);
}

Result<void> ValidateMaterialMaskCells(uint32 width, uint32 height,
                                       Span<const uint8> cells) noexcept {
    const auto corrupt = []() noexcept { return Result<void>::Failure(ErrorCode::CorruptData); };
    if (width == 0 || height == 0 || width > MaxMaterialMaskSize || height > MaxMaterialMaskSize) {
        return corrupt();
    }

    const usize row = MaterialMaskRowBytes(width);
    if (cells.Size() != row * height) {
        return corrupt();
    }

    for (usize index = 0; index < cells.Size(); ++index) {
        const uint8 left = static_cast<uint8>(cells[index] & CellMask);
        const uint8 right = static_cast<uint8>(cells[index] >> CellBits);
        const bool padded = width % 2 != 0 && index % row == row - 1;
        if (!IsKnownCell(left) || !IsKnownCell(right) || (padded && right != MaterialMaskNoColor)) {
            return corrupt();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
