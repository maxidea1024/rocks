#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialCustomOutputFrequency.h>
#include <MaterialSchema/MaterialCustomOutputInput.h>
#include <MaterialSchema/MaterialCustomOutputMissing.h>

// 사용자 출력 노드 종류다(Docs/Design/MaterialSystem 6.11절 MS2d3, 등록은 Docs/Design/Terrain
// 14.6.1절). 사용자 출력은 표면과 별도로 셰이더 pass가 읽는 값이다(UE CustomOutput). 번역기가
// 출력마다 생성 코드에 함수를 만든다:
//
//   #define MATERIAL_CUSTOM_OUTPUT_<defineName> <출력 수>
//   #define MATERIAL_HAS_CUSTOM_OUTPUT_<defineName><번호> 1
//   float4 EvaluateMaterialCustomOutput_<name><번호>(in MaterialInputs c)
//
// Vertex 빈도는 인자가 MaterialVertexInputs이고 이전 프레임 함수
// EvaluateMaterialCustomOutputPrevious_<name><번호>도 만든다.
namespace rocks::material {

// 출력마다 물리 재질을 주는 종류(assetField)의 최대 입력 수다(Docs/Design/MaterialSystem 21.4절,
// UE RenderTracePhysicalMaterialOutputs).
inline constexpr usize MaxPhysicalMaterialOutputs = 16;

// 종류 하나다. MaterialCustomOutput이나 MaterialDynamicCustomOutput으로 만든다.
//
// 수명: 문자열과 배열은 등록한 모듈의 정적 data다.
struct MaterialCustomOutputKind {
    // MaterialNodeDefinition::type과 같은 이름이다. 이 노드는 출력 핀이 없다.
    StringView type;
    // 생성 함수 이름의 뒷부분이다. ASCII 식별자이고 숫자로 끝나지 않는다(번호가 붙는다).
    StringView name;
    // 생성 정의 이름의 뒷부분이다(보통 name의 대문자). 규칙은 name과 같다.
    StringView defineName;
    MaterialCustomOutputFrequency frequency = MaterialCustomOutputFrequency::Pixel;
    // 대표 노멀 순환 검사의 뿌리인가다(MaterialSystem 19.3.3절). 엔진 노드만 쓴다.
    bool normalRoot = false;
    // 출력 번호 순서의 입력이다. 노드의 입력 핀 전부를 한 번씩 적는다.
    Span<const MaterialCustomOutputInput> inputs;
    // 참이면 입력 수가 변하는 출력이다: 노드의 동적 입력 핀(MaterialNodeDefinition::dynamicPins)
    // 순서가 출력 번호이고 inputs는 비운다.
    bool dynamicInputs = false;
    // dynamicInputs일 때 핀마다의 성분 수(1–4)다.
    uint8 dynamicWidth = 1;
    MaterialCustomOutputMissing dynamicMissing = MaterialCustomOutputMissing::Error;
    // 비지 않으면 출력마다 물리 재질이 있다(MaterialSystem 21.4절). 값은 노드의 참조 선언
    // (MaterialAssetReferenceField::field) 가운데 역할이 PhysicalMaterial인 배열 경로이고, 배열
    // 원소 i의 참조가 출력 i의 물리 재질이다. 번역이 목록을 만들어 쿠킹 데이터에 담는다
    // (MaterialArtifact::physicalMaterialOutputs). dynamicInputs일 때만 쓴다. 목록이 머티리얼에
    // 하나뿐이라 이 값을 둔 종류도 하나만 등록된다.
    StringView assetField;

    constexpr MaterialCustomOutputKind NormalRoot() const noexcept {
        MaterialCustomOutputKind copy = *this;
        copy.normalRoot = true;
        return copy;
    }

    // 출력마다 물리 재질을 주는 종류로 만든다.
    //
    // 사용 예:
    //   MaterialDynamicCustomOutput("MyModule.SurfaceOutput", "Surface", "SURFACE", 1,
    //                               MaterialCustomOutputMissing::Error)
    //       .PhysicalMaterials("inputs[].physicalMaterial")
    constexpr MaterialCustomOutputKind PhysicalMaterials(StringView field) const noexcept {
        MaterialCustomOutputKind copy = *this;
        copy.assetField = field;
        return copy;
    }
};

// 입력이 정해진 출력 종류다.
//
// 사용 예:
//   constexpr MaterialCustomOutputKind MyOutputs[] = {
//       MaterialCustomOutput("MyModule.GlowOutput", "Glow", "GLOW", GlowInputs)};
constexpr MaterialCustomOutputKind MaterialCustomOutput(
    StringView type, StringView name, StringView defineName,
    Span<const MaterialCustomOutputInput> inputs,
    MaterialCustomOutputFrequency frequency = MaterialCustomOutputFrequency::Pixel) noexcept {
    MaterialCustomOutputKind kind;
    kind.type = type;
    kind.name = name;
    kind.defineName = defineName;
    kind.inputs = inputs;
    kind.frequency = frequency;
    return kind;
}

// 입력 수가 변하는 출력 종류다.
//
// 사용 예(풀 종류마다 밀도 하나 — 연결하지 않은 종류는 밀도 0):
//   MaterialDynamicCustomOutput("MyModule.GrassOutput", "Grass", "GRASS", 1,
//                               MaterialCustomOutputMissing::Zero)
constexpr MaterialCustomOutputKind MaterialDynamicCustomOutput(
    StringView type, StringView name, StringView defineName, uint8 width,
    MaterialCustomOutputMissing missing,
    MaterialCustomOutputFrequency frequency = MaterialCustomOutputFrequency::Pixel) noexcept {
    MaterialCustomOutputKind kind = MaterialCustomOutput(type, name, defineName, {}, frequency);
    kind.dynamicInputs = true;
    kind.dynamicWidth = width;
    kind.dynamicMissing = missing;
    return kind;
}

} // namespace rocks::material
