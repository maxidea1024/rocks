#include <Platform/Memory.h>
#include <Plume/PlumeTypeEditorDefault.h>
#include <Plume/PlumeTypeRegistry.h>

// 타입 편집기 기본값이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.9절).
namespace rocks {

namespace {

constexpr float TypeEditorDefaultOne = 1.0f;
// quat 성분 차례(x, y, z, w)의 w 자리다(UE FQuat4f(0, 0, 0, 1)).
constexpr usize TypeEditorQuatW = 3;
// 4×4 행렬 성분 수와 대각 성분 간격이다(행마다 다음 대각은 5칸 뒤 — UE FMatrix44f::Identity).
constexpr usize TypeEditorMatrixComponents = 16;
constexpr usize TypeEditorMatrixDiagonalStep = 5;

void StoreTypeEditorOne(Array<uint8>& out, uint16 offset) noexcept {
    platform::MemoryCopy(out.Data() + offset, &TypeEditorDefaultOne, sizeof(TypeEditorDefaultOne));
}

} // namespace

Result<void> PlumeTypeEditorDefaultBytes(PlumeTypeId type, Array<uint8>& out) noexcept {
    out.Clear();
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = out.TryResize(layout->valueBytes); !sized) {
        return sized;
    }

    for (usize index = 0; index < layout->valueBytes; ++index) {
        out[index] = 0;
    }

    const Span<const uint16> floats = layout->floatOffsets;
    if (type == PlumeTypes::Color) {
        for (const uint16 offset : floats) {
            StoreTypeEditorOne(out, offset);
        }
    } else if (type == PlumeTypes::Quat && floats.Size() > TypeEditorQuatW) {
        StoreTypeEditorOne(out, floats[TypeEditorQuatW]);
    } else if (type == PlumeTypes::Matrix && floats.Size() == TypeEditorMatrixComponents) {
        for (usize index = 0; index < TypeEditorMatrixComponents;
             index += TypeEditorMatrixDiagonalStep) {
            StoreTypeEditorOne(out, floats[index]);
        }
    }

    return Result<void>::Success();
}

bool PlumeTypeEditorDefaultIsZero(PlumeTypeId type) noexcept {
    return type != PlumeTypes::Color && type != PlumeTypes::Quat && type != PlumeTypes::Matrix;
}

} // namespace rocks
