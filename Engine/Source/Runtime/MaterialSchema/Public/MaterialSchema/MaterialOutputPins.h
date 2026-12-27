#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <MaterialSchema/MaterialTraitsDesc.h>

namespace rocks::nodegraph {
struct GraphDocument;
}

// 머티리얼 결과 노드(Material.Output) 핀의 공개 테이블과 판정 함수다(Docs/Design/MaterialSystem
// 5.6.1절 MS11). UE 결과 노드(UnrealEd MaterialGraph.cpp:185–218)와 같은 30핀이고, 보이는 핀·활성
// 핀·표시 이름은 UE IsVisiblePin·IsPropertyActive_Internal·GetAttributeOverrideForMaterial을 옮긴
// 것이다(숨은 변환 켬 고정). 번역기의 V5 판정과 편집기 화면이 같은 함수를 쓴다.
//
// 사용 예(편집기):
//   MaterialOutputPinState state{traits, surfaceConnected,
//                                MaterialShadingModelsForDomain(traits, graphModels)};
//   for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
//       if (!IsMaterialOutputPinVisible(info.pin, state)) continue;
//       const bool dimmed = !IsMaterialOutputPinActive(info.pin, state);
//       const MaterialOutputPinLabel label = MaterialOutputPinDisplayName(info.pin, state);
//       // label.View()·info.tooltip·info.valueEditable로 핀을 그린다.
//   }
namespace rocks::material {

// 결과 노드 핀이다. 값은 UE 결과 노드 순서다.
enum class MaterialOutputPin : uint8 {
    BaseColor = 0,
    Metallic,
    Specular,
    Roughness,
    Anisotropy,
    EmissiveColor,
    Opacity,
    OpacityMask,
    Normal,
    Tangent,
    WorldPositionOffset,
    SubsurfaceColor,
    CustomData0,
    CustomData1,
    AmbientOcclusion,
    Refraction,
    CustomizedUv0,
    CustomizedUv1,
    CustomizedUv2,
    CustomizedUv3,
    CustomizedUv4,
    CustomizedUv5,
    CustomizedUv6,
    CustomizedUv7,
    PixelDepthOffset,
    ShadingModel,
    SurfaceThickness,
    Displacement,
    Attributes,
    Surface
};

inline constexpr usize MaterialOutputPinCount = 30;

// 결과 노드 핀 하나의 고정 정보다.
struct MaterialOutputPinInfo {
    MaterialOutputPin pin;
    // 핀 키(MaterialPinDefinition::key — 저장되는 이름)다.
    StringView key;
    // 상태가 없을 때의 표시 이름이다. 화면은 MaterialOutputPinDisplayName을 쓴다.
    StringView displayName;
    // 영어 툴팁이다(UE LOCTEXT — 5.6.1절). CustomData0·1은 UE처럼 그때의 표시 이름이 툴팁이다.
    StringView tooltip;
    // 연결이 없을 때 값 상자를 두는가다(5.6.1절 "값 편집" — UE-219232 핀·Customized UV는 아니다).
    bool valueEditable;
};

// shading model 집합이다(UE FMaterialShadingModelField). 비트 번호는 ShadingModelPreset
// 값(0–11)이고 Renderer 14.2절 번호와 같다. FromMaterialExpression은 원소가 아니다.
struct MaterialShadingModelSet {
    uint16 bits = 0;

    static constexpr MaterialShadingModelSet Of(ShadingModelPreset model) noexcept {
        MaterialShadingModelSet set;
        set.Add(model);
        return set;
    }

    constexpr void Add(ShadingModelPreset model) noexcept {
        if (model != ShadingModelPreset::FromMaterialExpression) {
            bits = static_cast<uint16>(bits | (1u << static_cast<uint32>(model)));
        }
    }

    constexpr void Add(MaterialShadingModelSet other) noexcept {
        bits = static_cast<uint16>(bits | other.bits);
    }

    constexpr bool Has(ShadingModelPreset model) const noexcept {
        return model != ShadingModelPreset::FromMaterialExpression &&
               (bits & (1u << static_cast<uint32>(model))) != 0;
    }

    constexpr bool IsEmpty() const noexcept {
        return bits == 0;
    }

    // UE IsLit — Unlit이 없다(Unlit과 다른 모델이 섞이면 lit이 아니다).
    constexpr bool IsLit() const noexcept {
        return !Has(ShadingModelPreset::Unlit);
    }

    constexpr bool operator==(const MaterialShadingModelSet& other) const noexcept {
        return bits == other.bits;
    }
};

// 판정 함수의 입력이다.
struct MaterialOutputPinState {
    // 덮어쓰기를 적용한 traits다(인스턴스는 부모 traits + 인스턴스 덮어쓰기 — 번역과 같다).
    const MaterialTraitsDesc& traits;
    // 결과 노드 Surface 핀이 연결됐는가다(UE FrontMaterial 연결 = bShowAsSubstrate).
    bool surfaceConnected;
    // MaterialShadingModelsForDomain의 결과다.
    MaterialShadingModelSet shadingModels;
};

// 표시 이름 결과다(여러 shading model 이름을 " or "로 이어 붙이므로 고정 버퍼에 담는다).
struct MaterialOutputPinLabel {
    static constexpr usize Capacity = 128;

    char text[Capacity] = {};
    usize size = 0;

    StringView View() const noexcept {
        return StringView(text, size);
    }
};

// 결과 노드 핀 30개다(MaterialOutputPin 순서 — 핀 정의 순서와 같다).
ROCKS_MATERIALSCHEMA_API Span<const MaterialOutputPinInfo> MaterialOutputPins() noexcept;

// 핀 정보다. 열거 밖 값이면 BaseColor 정보다(부르는 코드의 잘못).
ROCKS_MATERIALSCHEMA_API const MaterialOutputPinInfo&
MaterialOutputPinInfoOf(MaterialOutputPin pin) noexcept;

// 키로 핀을 찾는다. 결과 노드 핀이 아니면 없음이다.
ROCKS_MATERIALSCHEMA_API Optional<MaterialOutputPin> FindMaterialOutputPin(StringView key) noexcept;

// 영역이 정하는 shading model 집합이다(UE UMaterial::GetShadingModels — Material.cpp:7468–7489).
// PostProcess·LightFunction·UserInterface는 Unlit, DeferredDecal은 DefaultLit이다. Surface·Volume은
// traits.shadingModel이 preset이면 그 하나, FromMaterialExpression이면 graphModels(비면 DefaultLit
// — UE RebuildShadingModelField)다. graphModels는 번역 결과의 집합(MaterialTranslation) 또는 첫
// 번역 전이면 MaterialGraphShadingModels다.
ROCKS_MATERIALSCHEMA_API MaterialShadingModelSet MaterialShadingModelsForDomain(
    const MaterialTraitsDesc& traits, MaterialShadingModelSet graphModels) noexcept;

// 그래프 문서 안 ShadingModel 노드(Material.ShadingModel)의 shading model을 모은다(UE
// RebuildShadingModelField의 식 수집). shadingModelType은 그 노드 종류 이름이다. 함수 호출이 부르는
// 함수 그래프는 다른 에셋이라 부르는 쪽이 함수마다 불러 합친다. 속성 바이트가 깨졌으면
// CorruptData, 할당 실패면 OutOfMemory다.
ROCKS_MATERIALSCHEMA_API Result<MaterialShadingModelSet>
MaterialGraphShadingModels(const nodegraph::GraphDocument& document, Name shadingModelType,
                           Allocator& scratch) noexcept;

// 핀이 결과 노드에 보이는가다(UE FMaterialInputInfo::IsVisiblePin — UnrealEd
// MaterialGraph.h:50–125).
ROCKS_MATERIALSCHEMA_API bool
IsMaterialOutputPinVisible(MaterialOutputPin pin, const MaterialOutputPinState& state) noexcept;

// 핀이 활성인가다(UE IsPropertyActive_Internal — Material.cpp:7774–8080). 비활성 핀은 화면에서
// 흐리게 그리고, 번역은 연결을 V5 경고로 남기고 버린다.
ROCKS_MATERIALSCHEMA_API bool
IsMaterialOutputPinActive(MaterialOutputPin pin, const MaterialOutputPinState& state) noexcept;

// 상태에 따른 표시 이름이다(UE GetAttributeOverrideForMaterial — MaterialAttributeDefinitionMap.cpp
// 500–640, Refraction은 굴절 방식 꼬리 — MaterialGraphNode_Root.cpp:235–258).
ROCKS_MATERIALSCHEMA_API MaterialOutputPinLabel
MaterialOutputPinDisplayName(MaterialOutputPin pin, const MaterialOutputPinState& state) noexcept;

} // namespace rocks::material
