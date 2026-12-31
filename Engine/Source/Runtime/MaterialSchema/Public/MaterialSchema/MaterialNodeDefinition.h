#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialGraphKind.h>
#include <MaterialSchema/MaterialNodeTitleQuery.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialPinDefinition.h>
#include <MaterialSchema/MaterialPinElementField.h>
#include <MaterialSchema/MaterialPinType.h>
#include <MaterialSchema/MaterialPrerequisite.h>
#include <MaterialSchema/MaterialStageMask.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {
class Allocator;
struct TypeSchema;
} // namespace rocks

namespace rocks::nodegraph {
struct GraphNodeTitle;
} // namespace rocks::nodegraph

// 머티리얼 노드 정의 형식이다(Docs/Design/MaterialSystem 5.2·19.2절, 계획 14.6절
// MaterialNodeDescriptor). 정의는 정적 데이터다: 이름은 StringView이고 MaterialNodeCatalog가 등록할
// 때 NamePool로 intern해 NodeGraph NodeTypeDescriptor를 만든다. NodeGraph 서술에 없는 머티리얼
// 확장(입력 기본값·필수·static 요구·단계·문맥 기능·상태·선행)을 함께 둔다. lowering은 여기 없다
// (MaterialCompiler — 3.2절 금지 항목).
//
// 수명: 정의와 그것이 가리키는 문자열·배열은 등록한 모듈의 정적 data다. 등록 module lease가 지킨다.
//
// 사용 예(입력 둘·출력 하나인 곱셈 노드):
//   constexpr MaterialPinDefinition multiplyPins[] = {
//       MaterialInput("A", MaterialPinType::Numeric, "A", MaterialPinDefault::Scalar(0.0f)),
//       MaterialInput("B", MaterialPinType::Numeric, "B", MaterialPinDefault::Scalar(1.0f)),
//       MaterialOutput("Result", MaterialPinType::Numeric, "Result"),
//   };
//   constexpr MaterialNodeDefinition multiply =
//       MaterialNode("Material.Multiply")
//           .Pins(multiplyPins)
//           .Menu("Multiply", "Math", "*", "Multiplies two values component-wise.");
namespace rocks::nodegraph {

class GraphIdSource;
class NodePropertyReader;
class NodePropertyWriter;

} // namespace rocks::nodegraph

namespace rocks::material {

// 비활성 노드의 통과 쌍 정의다(NodeGraph PassThroughPair의 정적 형식 — 키는 등록 때 intern한다).
struct MaterialPassThrough {
    StringView input;
    StringView output;
};

// 노드 표지 비트다.
enum class MaterialNodeFlags : uint8 {
    None = 0,
    // 팔레트에 보이지 않는다(UE meta=(Private)·팔레트 제외 규칙, 19.1절).
    HiddenFromPalette = 1u << 0,
    // UE Experimental 표지 노드다(19.1절, 결정 MD11).
    Experimental = 1u << 1,
    // 파라미터 노드다(이름·ParameterId 속성을 가진다 — 9.2절).
    Parameter = 1u << 2,
    // 불투명 머티리얼을 Masked로 바꾼 조합이 쓰는 mask다(지형 구멍). 불투명 머티리얼의 OpacityMask
    // 핀에 이어도 쓰이지 않는 핀이라고 경고하지 않는다(5.6.1절).
    MasksOpaqueVariant = 1u << 3
};

constexpr MaterialNodeFlags operator|(MaterialNodeFlags left, MaterialNodeFlags right) noexcept {
    return static_cast<MaterialNodeFlags>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr bool HasNodeFlag(MaterialNodeFlags set, MaterialNodeFlags flag) noexcept {
    return (static_cast<uint8>(set) & static_cast<uint8>(flag)) == static_cast<uint8>(flag);
}

// 정의된 노드 표지 비트 전체다.
inline constexpr uint8 MaterialNodeFlagMask = (1u << 4) - 1;

// 노드 안에 결과 그림을 보이는 방식이다(Docs/Design/MaterialEditor 12.5b절 MED47 — UE 노드 생성자의
// bCollapsed·bHidePreviewWindow).
enum class MaterialNodePreviewMode : uint8 {
    // 그림이 있고 새 노드는 접혀 있다.
    Collapsed,
    // 그림이 있고 새 노드부터 펼친다.
    Expanded,
    // 그림도 접는 화살표도 없다.
    Hidden
};

// 새 노드의 String·Name 속성 기본값 하나다(Docs/Design/MaterialSystem 19.13.2절). UE 생성자 기본값
// 중 C++ 초기값으로 줄 수 없는 것(String은 allocator, Name은 NamePool이 필요하다 — 예: Custom 노드
// Code "1")을 정적 data로 둔다. 노드를 새로 만드는 쪽(에디터 노드 추가)이 속성 struct 기본 생성
// 값에 이 값을 넣은 뒤 Record를 쓴다. field는 propertiesSchema의 최상위 String·Name 필드다.
struct MaterialPropertyTextDefault {
    StringView field;
    StringView text;
};

// 파라미터 노드의 값·표시 정보를 읽는다(UE UMaterialExpression::GetParameterValue — 12.8절 MS3d1).
// 읽었으면 true다. 오류: 속성 Record 오류(그래프 오류 — 부르는 쪽이 InvalidProperty로 진단한다),
// 할당 실패. out의 문자열은 reader 버퍼를 빌린다.
using MaterialParameterValueFn = Result<bool> (*)(nodegraph::NodePropertyReader& properties,
                                                  MaterialParameterMetadata& out) noexcept;

// 노드의 제목을 속성에서 만들어 out에 쓴다(빈 채로 들어온다 — UE UMaterialExpression::GetCaption).
// 이름을 비워 두면 종류의 메뉴 이름이다. 문서만으로 알 수 없는 이름(에셋 이름)은 편집기가 더한다.
// 오류: 속성 Record 오류(부르는 쪽이 메뉴 이름을 쓴다), 할당 실패.
using MaterialNodeTitleFn = Result<void> (*)(const MaterialNodeTitleQuery& query,
                                             nodegraph::GraphNodeTitle& out) noexcept;

// 속성 struct의 생성 스키마를 돌려준다(GeneratedType<T>::Schema). 속성이 없는 노드는 nullptr이다.
using MaterialPropertiesSchemaFn = const TypeSchema& (*)() noexcept;

// 새 노드의 속성을 정의가 직접 쓴다(UE 생성자가 배열에 원소를 넣는 노드 — 기본 이름의 원소 하나를
// 갖는 출력 등). textDefaults 뒤에 부르며, 여기서 쓰지 않은 필드는 struct 기본값이다. 원소의 id는
// ids에서 받는다. 메뉴 거르기의 시험 노드처럼 문서에 넣지 않는 노드에는 부르지 않는다. 오류: 쓰기,
// id, 할당 오류를 그대로 돌려준다.
using MaterialNewPropertiesFn = Result<void> (*)(nodegraph::NodePropertyWriter& writer,
                                                 nodegraph::GraphIdSource& ids,
                                                 Allocator& allocator) noexcept;

// 노드 종류 하나의 정의다.
struct MaterialNodeDefinition {
    // "Material.<이름>" 또는 플러그인 "<모듈>.<이름>"(19.5절).
    StringView type;
    // 서술 버전이다. 1보다 크면 migrate가 있어야 한다.
    uint32 schemaVersion = 1;
    MaterialPropertiesSchemaFn propertiesSchema = nullptr;
    // 의미 바이트에서 빼는 속성 필드 이름이다(파라미터 기본값 — 5.5절). 원소는 propertiesSchema의
    // 필드 이름이어야 한다(등록 검사).
    Span<const StringView> nonSemanticFields;
    // 새 노드의 String·Name 속성 기본값이다(등록 검사가 필드 이름·종류를 본다).
    Span<const MaterialPropertyTextDefault> textDefaults;
    Span<const MaterialPinDefinition> pins;
    // 선택이다(개수가 속성으로 정해지는 핀 — 임의 HLSL·함수 호출·Switch).
    nodegraph::DynamicPinsFn dynamicPins = nullptr;
    // 선택이다. 입력은 정적 입력 핀 키, 출력은 정적 출력 핀 키다.
    Span<const MaterialPassThrough> passThrough;
    nodegraph::NodeMenuInfo menu;
    nodegraph::NodeCapabilities capabilities = nodegraph::DefaultNodeCapabilities;
    nodegraph::MigrateFn migrate = nullptr;
    MaterialNodeFlags flags = MaterialNodeFlags::None;
    MaterialGraphKindMask graphKinds = AllMaterialGraphKinds;
    MaterialStageMask stages = AllMaterialStages;
    // 이 노드가 읽는 문맥 공급 기능이다(속성에 따라 줄 수 있다 — 실제 집합은 번역이 기록한다).
    MaterialContextFeatureMask features = NoMaterialContextFeatures;
    MaterialNodeStatus status = MaterialNodeStatus::Implemented;
    MaterialPrerequisite prerequisite = MaterialPrerequisite::None;
    // 속성의 에셋 참조 선언이다(19.4.3절 "참조 선언" — Build 의존 hook·쿠킹 입력 모으기).
    Span<const MaterialAssetReferenceField> assetReferences;
    // 원소마다 핀을 만드는 배열 속성의 선언이다(dynamicPins가 있는 노드만). 편집기가 원소의 id와
    // 이름을 맞출 때 쓴다.
    Span<const MaterialPinElementField> pinElements;
    // lowering 규칙 버전이다(1 이상 — 규칙이 바뀌면 올린다, 번역 너겟 키, 12.2절).
    uint32 loweringVersion = 1;
    // 파라미터 노드의 값 hook이다(파라미터 노드만 — 번역 기본값과 쿠킹 파라미터 표가 함께 쓴다).
    MaterialParameterValueFn parameterValue = nullptr;
    // 선택이다(값이나 이름을 제목에 보이는 노드). 없으면 파라미터 노드는 파라미터 이름과 메뉴
    // 이름이고 그 밖은 메뉴 이름이다. propertiesSchema가 있어야 한다(등록 검사).
    MaterialNodeTitleFn title = nullptr;
    // 노드 안 그림이다.
    MaterialNodePreviewMode preview = MaterialNodePreviewMode::Collapsed;
    // 새 노드의 속성 hook이다(선택 — 속성이 있는 노드만).
    MaterialNewPropertiesFn newProperties = nullptr;

    // 아래 설정 함수는 값을 바꾼 사본을 돌려준다(constexpr 사슬 — 정적 정의 표를 쓰기 위함).
    constexpr MaterialNodeDefinition Version(uint32 value, nodegraph::MigrateFn fn) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.schemaVersion = value;
        copy.migrate = fn;
        return copy;
    }

    constexpr MaterialNodeDefinition
    Properties(MaterialPropertiesSchemaFn value,
               Span<const StringView> nonSemantic = {}) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.propertiesSchema = value;
        copy.nonSemanticFields = nonSemantic;
        return copy;
    }

    constexpr MaterialNodeDefinition
    TextDefaults(Span<const MaterialPropertyTextDefault> value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.textDefaults = value;
        return copy;
    }

    constexpr MaterialNodeDefinition Pins(Span<const MaterialPinDefinition> value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.pins = value;
        return copy;
    }

    constexpr MaterialNodeDefinition DynamicPins(nodegraph::DynamicPinsFn value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.dynamicPins = value;
        return copy;
    }

    constexpr MaterialNodeDefinition
    PassThrough(Span<const MaterialPassThrough> value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.passThrough = value;
        return copy;
    }

    constexpr MaterialNodeDefinition Menu(StringView displayName, StringView category,
                                          StringView keywords, StringView tooltip) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.menu.displayName = displayName;
        copy.menu.category = category;
        copy.menu.keywords = keywords;
        copy.menu.tooltip = tooltip;
        return copy;
    }

    constexpr MaterialNodeDefinition
    Capabilities(nodegraph::NodeCapabilities value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.capabilities = value;
        return copy;
    }

    constexpr MaterialNodeDefinition Preview(MaterialNodePreviewMode value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.preview = value;
        return copy;
    }

    constexpr MaterialNodeDefinition Flags(MaterialNodeFlags value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.flags = value;
        return copy;
    }

    constexpr MaterialNodeDefinition GraphKinds(MaterialGraphKindMask value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.graphKinds = value;
        return copy;
    }

    constexpr MaterialNodeDefinition Stages(MaterialStageMask value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.stages = value;
        return copy;
    }

    constexpr MaterialNodeDefinition Features(MaterialContextFeatureMask value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.features = value;
        return copy;
    }

    constexpr MaterialNodeDefinition
    AssetReferences(Span<const MaterialAssetReferenceField> value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.assetReferences = value;
        return copy;
    }

    constexpr MaterialNodeDefinition
    PinElements(Span<const MaterialPinElementField> value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.pinElements = value;
        return copy;
    }

    constexpr MaterialNodeDefinition LoweringVersion(uint32 value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.loweringVersion = value;
        return copy;
    }

    constexpr MaterialNodeDefinition ParameterValue(MaterialParameterValueFn value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.parameterValue = value;
        return copy;
    }

    constexpr MaterialNodeDefinition Title(MaterialNodeTitleFn value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.title = value;
        return copy;
    }

    constexpr MaterialNodeDefinition NewProperties(MaterialNewPropertiesFn value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.newProperties = value;
        return copy;
    }

    // 상태를 PrerequisiteMissing("TODO" 상태)으로 하고 선행을 정한다(19.2절).
    constexpr MaterialNodeDefinition Missing(MaterialPrerequisite value) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.status = MaterialNodeStatus::PrerequisiteMissing;
        copy.prerequisite = value;
        return copy;
    }

    // 검사용 원시 설정이다(정의 검사 시험이 일관되지 않은 값을 만든다).
    constexpr MaterialNodeDefinition RawStatus(MaterialNodeStatus value,
                                               MaterialPrerequisite required) const noexcept {
        MaterialNodeDefinition copy = *this;
        copy.status = value;
        copy.prerequisite = required;
        return copy;
    }
};

// 종류 이름만 정한 정의다. 나머지는 설정 함수로 채운다.
//
// 사용 예:
//   constexpr MaterialNodeDefinition add =
//       MaterialNode("Material.Add").Pins(addPins).Menu("Add", "Math", "+", "Adds two values.");
constexpr MaterialNodeDefinition MaterialNode(StringView type) noexcept {
    MaterialNodeDefinition definition;
    definition.type = type;
    return definition;
}

} // namespace rocks::material
