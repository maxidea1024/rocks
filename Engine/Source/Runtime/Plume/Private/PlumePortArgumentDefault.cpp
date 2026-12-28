#include <Core/Math/Float16.h>
#include <Platform/Memory.h>
#include <Plume/PlumePortArgumentDefault.h>
#include <Plume/PlumeTypeEditorDefault.h>
#include <Plume/PlumeTypeRegistry.h>

// 포트 함수 입력 기본값 byte다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
// 9.7.2절 성분 규칙).
namespace rocks {

namespace {

template <class T>
void StorePortDefaultComponent(Array<uint8>& bytes, uint16 offset, T value) noexcept {
    platform::MemoryCopy(bytes.Data() + offset, &value, sizeof(T));
}

} // namespace

Result<void> PlumePortArgumentDefaultBytes(const PlumePortArgument& argument, PlumeTypeId type,
                                           Array<uint8>& out) noexcept {
    out.Clear();
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 빈 기본값은 타입 편집기 기본값이다(UE 핀 기본값 — 09.19.9절 PUD340). 성분이 있으면 layout
    // 수와 같아야 한다(등록 검사와 같은 규칙).
    const bool empty = argument.defaultFloats.IsEmpty() && argument.defaultInts.IsEmpty();
    if (empty) {
        return PlumeTypeEditorDefaultBytes(type, out);
    }

    const usize floats = layout->floatOffsets.Size();
    const usize halves = layout->halfOffsets.Size();
    const usize ints = layout->int32Offsets.Size();
    if (argument.defaultFloats.Size() != floats + halves || argument.defaultInts.Size() != ints) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = out.TryResize(layout->valueBytes); !sized) {
        return sized;
    }

    for (usize index = 0; index < layout->valueBytes; ++index) {
        out[index] = 0;
    }

    for (usize index = 0; index < floats; ++index) {
        StorePortDefaultComponent(out, layout->floatOffsets[index], argument.defaultFloats[index]);
    }

    for (usize index = 0; index < halves; ++index) {
        const uint16 bits = Float16::FromFloat(argument.defaultFloats[floats + index]).bits;
        StorePortDefaultComponent(out, layout->halfOffsets[index], bits);
    }

    for (usize index = 0; index < ints; ++index) {
        StorePortDefaultComponent(out, layout->int32Offsets[index], argument.defaultInts[index]);
    }

    return Result<void>::Success();
}

} // namespace rocks
