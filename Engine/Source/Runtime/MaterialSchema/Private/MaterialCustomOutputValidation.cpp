#include "MaterialNodeValidation.h"

// 사용자 출력 등록 검사다(Docs/Design/Terrain 14.6.1절).
namespace rocks::material::detail {

namespace {

bool IsDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

// 생성 이름의 뒷부분으로 쓸 수 있는가다. 바로 뒤에 번호가 붙으므로 숫자로 끝나면 다른 출력의 이름과
// 겹칠 수 있다(Foo의 10번과 Foo1의 0번).
bool IsOutputName(StringView name) noexcept {
    if (name.IsEmpty() || IsDigit(name.Data()[0]) || IsDigit(name.Data()[name.ByteCount() - 1])) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char value = name.Data()[index];
        const bool letter =
            (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || value == '_';
        if (!letter && !IsDigit(value)) {
            return false;
        }
    }

    return true;
}

bool IsOutputWidth(uint8 width) noexcept {
    return width >= 1 && width <= MaxMaterialCustomOutputWidth;
}

// 핀 key를 읽는 입력 수다.
usize CountOutputInputs(Span<const MaterialCustomOutputInput> inputs, StringView key) noexcept {
    usize count = 0;
    for (const MaterialCustomOutputInput& input : inputs) {
        count += SameNodeKey(input.key, key) ? 1 : 0;
    }

    return count;
}

// 출력마다의 물리 재질 경로가 맞는가다. 배열 원소의 PhysicalMaterial 참조여야 출력 번호와 짝이
// 된다.
bool IsPhysicalMaterialField(const MaterialNodeDefinition& definition, StringView field) noexcept {
    for (const MaterialAssetReferenceField& reference : definition.assetReferences) {
        if (reference.field == field) {
            return reference.role == MaterialAssetReferenceRole::PhysicalMaterial &&
                   reference.elementSchema != nullptr;
        }
    }

    return false;
}

} // namespace

bool IsValidCustomOutput(const MaterialCustomOutputKind& kind,
                         const MaterialNodeDefinition& definition) noexcept {
    if (kind.normalRoot || !IsOutputName(kind.name) || !IsOutputName(kind.defineName) ||
        static_cast<uint8>(kind.frequency) >
            static_cast<uint8>(MaterialCustomOutputFrequency::Vertex)) {
        return false;
    }

    // 입력 핀마다 출력이 하나씩이다. 빠진 핀은 이어도 조용히 버려지므로 받지 않는다. 출력 핀은
    // lowering이 없어 값을 낼 수 없다.
    usize pins = 0;
    for (const MaterialPinDefinition& pin : definition.pins) {
        if (pin.direction != nodegraph::PinDirection::Input ||
            CountOutputInputs(kind.inputs, pin.key) != 1) {
            return false;
        }

        ++pins;
    }

    if (pins != kind.inputs.Size() || kind.dynamicInputs != (definition.dynamicPins != nullptr)) {
        return false;
    }

    if (!kind.assetField.IsEmpty() &&
        (!kind.dynamicInputs || !IsPhysicalMaterialField(definition, kind.assetField))) {
        return false;
    }

    if (kind.dynamicInputs) {
        return pins == 0 && IsOutputWidth(kind.dynamicWidth) &&
               static_cast<uint8>(kind.dynamicMissing) <=
                   static_cast<uint8>(MaterialCustomOutputMissing::Skip);
    }

    for (const MaterialCustomOutputInput& input : kind.inputs) {
        if (!IsOutputWidth(input.width) || (input.required && input.hasDefault)) {
            return false;
        }
    }

    return pins != 0;
}

} // namespace rocks::material::detail
