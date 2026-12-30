#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialSurfaceEnums.h>

#include "SurfaceSlab.h"

// 표면 노드 하나의 기록이다(Docs/Design/MaterialSystem 6.11절 MS2d1·MS2d2). 표면 핀 값(IR
// SurfaceRef)이 가리키고, 출력 노드가 기록 트리를 closure 하나로 접어 SurfaceAttributes 칸으로
// 내보낸다. 칸 값은 IR 값 번호이고 NoIrValue면 그 칸의 기본값이다.
namespace rocks::material::detail {

// 표면 종류다(UE Substrate BSDF·연산·영역 표면·고전 preset).
enum class SurfaceKind : uint8 {
    // SurfaceFromShadingModel(UE SubstrateShadingModels) — 고전 칸이 그대로 지나간다.
    Classic = 0,
    // Unlit BSDF와 영역 표면(LightFunction·PostProcess·UserInterface — UE Unlit BSDF 하위 쓰임).
    Unlit = 1,
    // VolumetricFogCloud(Volume 영역 출력).
    VolumetricFogCloud = 2,
    // ToDecal(자식 표면 + coverage).
    Decal = 3,
    // Slab·SimpleClearCoat BSDF(slab 입력 — 접을 때 SurfaceSlab이 된다).
    Slab = 4,
    // 전용 BSDF(고전 칸으로 바로 낸다).
    Hair = 5,
    Eye = 6,
    SingleLayerWater = 7,
    // 표면 연산(SurfaceOperator).
    Operator = 8,
    // Toon BSDF(고전 칸 + 패턴 UV·toon profile — ToonShading 4.2절).
    Toon = 9
};

// 표면 연산이다(UE Substrate operator).
enum class SurfaceOperator : uint8 {
    HorizontalMix = 0,
    VerticalLayer = 1,
    Add = 2,
    Weight = 3,
    Select = 4
};

// 표면을 쓰는 영역 쓰임이다(UE Substrate SubUsage — 영역 검사 V6).
enum class SurfaceUsage : uint8 {
    Surface = 0,
    LightFunction = 1,
    PostProcess = 2,
    UserInterface = 3,
    Decal = 4,
    Volume = 5
};

// 하위 트리에 흐르는 BSDF 종류 비트다(UE MTV_* — 허용 표 검사, 6.11절 MS2d2).
enum class SurfaceFlow : uint16 {
    Unlit = 1u << 0,
    Slab = 1u << 1,
    Hair = 1u << 2,
    Eye = 1u << 3,
    SingleLayerWater = 1u << 4,
    Toon = 1u << 5,
    VolumetricFogCloud = 1u << 6,
    UserInterface = 1u << 7,
    Decal = 1u << 8,
    PostProcess = 1u << 9,
    LightFunction = 1u << 10
};

inline constexpr uint16 SurfaceFlowBit(SurfaceFlow flow) noexcept {
    return static_cast<uint16>(flow);
}

// 내보내는 칸이다(SurfaceAttributes — UE 고전 픽셀 속성, 6.11절).
enum class SurfaceField : uint8 {
    BaseColor = 0,
    Metallic = 1,
    Specular = 2,
    Roughness = 3,
    Anisotropy = 4,
    Emissive = 5,
    Normal = 6,
    Tangent = 7,
    SubsurfaceColor = 8,
    CustomData0 = 9,
    CustomData1 = 10,
    Opacity = 11,
    ShadingModel = 12,
    AmbientOcclusion = 13,
    // subsurface profile 값(행 / 255 — SubsurfaceProfile·Eye 모델이 읽는다, Renderer 32.6.5절).
    // 고전·Eye 기록에서 NoIrValue는 머티리얼 기본 profile이다(TranslateSurface가 필요할 때 채운다).
    // Toon 기록은 늘 toon profile 값(IR ToonProfile)을 둔다(ToonShading 4.2절).
    SubsurfaceProfile = 14
};

inline constexpr usize SurfaceFieldCount = 15;

// 표면 노드의 연결된 핀 속성이다(UE FSubstrateMaterialInfo::AddPropertyConnected의 MP_* 가운데
// decal desc가 읽는 것 — Renderer 30.5절 개정 133). DiffuseAlbedo는 UE MP_DiffuseColor, F0는
// MP_SpecularColor다.
enum class SurfaceProperty : uint8 {
    BaseColor = 0,
    Metallic = 1,
    Specular = 2,
    Roughness = 3,
    Emissive = 4,
    Normal = 5,
    DiffuseAlbedo = 6,
    F0 = 7
};

inline constexpr uint16 SurfacePropertyBit(SurfaceProperty property) noexcept {
    return static_cast<uint16>(1u << static_cast<uint32>(property));
}

// UE Substrate 한도다(6.11절 LS1a): 연산 수 SUBSTRATE_MAX_OPERATOR_COUNT
// (Shaders/Shared/SubstrateDefinitions.h:22), 겹친 연산 깊이 SUBSTRATE_TREE_MAX_DEPTH
// (EngineTypes.h:840).
inline constexpr uint32 SurfaceMaxOperatorCount = 15;
inline constexpr uint32 SurfaceTreeMaxDepth = 48;

// 한도 셈의 포화 덧셈이다(경로가 많은 트리에서 넘치지 않게).
inline constexpr uint32 SaturatingSurfaceTally(uint32 left, uint32 right) noexcept {
    return left > NumericLimits<uint32>::Max() - right ? NumericLimits<uint32>::Max()
                                                       : left + right;
}

struct SurfaceRecord {
    SurfaceKind kind = SurfaceKind::Classic;
    SurfaceUsage usage = SurfaceUsage::Surface;
    SurfaceOperator op = SurfaceOperator::HorizontalMix;
    // 하위 트리에 흐르는 종류(SurfaceFlow 비트)다.
    uint16 flow = 0;
    // 원인 노드다(진단 위치).
    Guid node;
    IrValueId fields[SurfaceFieldCount] = {NoIrValue, NoIrValue, NoIrValue, NoIrValue, NoIrValue,
                                           NoIrValue, NoIrValue, NoIrValue, NoIrValue, NoIrValue,
                                           NoIrValue, NoIrValue, NoIrValue, NoIrValue, NoIrValue};
    // Decal·연산의 자식 표면 값(SurfaceRef)이다. Decal·Weight는 [0]만 쓴다. HorizontalMix는
    // (Background, Foreground), VerticalLayer는 (Top, Base), Add·Select는 (A, B)다.
    IrValueId children[2] = {NoIrValue, NoIrValue};
    // 연산 매개변수다: Decal Coverage, HorizontalMix Mix, VerticalLayer Thickness, Weight Weight,
    // Select SelectValue.
    IrValueId operand = NoIrValue;
    // Select의 Threshold 속성이다.
    float threshold = 0.0f;
    // 내보낸 표면의 coverage다(반투명 Opacity 진입점 — 6.11절 MS2d2, 없으면 opacity 칸).
    IrValueId coverage = NoIrValue;
    // 덮인 부분이 뒤의 빛을 통과시키는 비율(색)이다(반투명 합성 — LayeredSurface 10.3절, Unlit
    // 노드의 TransmittanceColor). NoIrValue면 통과시키지 않는다.
    IrValueId transmittance = NoIrValue;
    // Slab 기록의 입력이다(UE 단순화 적용 — MeanFreePath는 입력 MFP, RadiusScale 자리는 MFP
    // Scale, Coverage·두께·표지는 접을 때 정한다). SimpleClearCoat 표지만 기록 때 정한다.
    SurfaceSlab slab;
    // Slab의 subSurfaceType 속성(SlabSubsurface 번호, MFP가 연결된 때만 — 아니면 None)이다.
    uint32 subsurfaceType = 0;
    // 두 번째 노멀(SimpleClearCoat BottomNormal·Eye IrisNormal·고전 ClearCoatNormal — MS2d3
    // ClearCoatBottomNormal 출력, 연결된 때만, 입력 원값)이다.
    IrValueId secondNormal = NoIrValue;
    // 고전 preset의 CustomTangent(MS2d3 TangentOutput 출력, 연결된 때만, 입력 원값)다.
    IrValueId customTangent = NoIrValue;
    // 물 계수(Scattering·Absorption·PhaseG·ColorScaleBehindWater — MS2d3
    // SingleLayerWaterMaterialOutput 출력)다.
    IrValueId water[4] = {NoIrValue, NoIrValue, NoIrValue, NoIrValue};
    // SingleLayerWater BSDF의 WaterAlbedo다(노드 미리보기 색 — MaterialEditor 12.5b절).
    IrValueId waterAlbedo = NoIrValue;
    // VolumetricFogCloud의 AO 핀이 연결되었는가(UE bBSDFWritesAmbientOcclusion — MS2d3
    // MATERIAL_VOLUMETRIC_ADVANCED_OVERRIDE_AMBIENT_OCCLUSION).
    bool writesOcclusion = false;
    // 고전 preset의 얇은 투과 입력(TransmittanceColor·ThinTranslucentSurfaceCoverage — slab 변환과
    // MS2d3 ThinTranslucentMaterialOutput 출력)이다.
    IrValueId thinTransmittance = NoIrValue;
    IrValueId thinCoverage = NoIrValue;
    // 연산이 parameter blending으로 아래 트리를 BSDF 하나로 접는가(UE bUseParameterBlending —
    // Add·HorizontalMix·VerticalLayer는 속성, Select·Decal은 늘 참). 한도 셈에만 쓴다(6.11절 LS1a —
    // 접기는 늘 전부 섞는다).
    bool parameterBlending = false;
    // UE 한도 셈이다(6.11절 LS1a — Translator::AddSurface가 자식 기록에서 채운다): 버리지 않는 연산
    // 수(BSDF 포함, UE STC:1146–1155)와 겹친 연산 깊이(BSDF 잎 0 — UE
    // SubstrateNodeIdentifierStack).
    uint32 operatorCount = 0;
    uint32 operatorDepth = 0;
    // UE BSDF 기능 비트다(SurfaceFeature — 6.11절 LS-G3). 잎은 lowering이 연결로 정하고 연산은
    // 자식 합이다(Translator::AddSurface — UE CombineFlagForParameterBlending).
    uint16 features = 0;
    // 연결된 핀 속성(SurfacePropertyBit)이다. 잎은 lowering이 연결로 정하고 연산·decal 변환은 자식
    // 합이다(Translator::AddSurface — UE IsPropertyConnected의 트리 순회).
    uint16 connected = 0;
    // 예산 루프의 BSDF 종류 비트다(SurfaceFlow 비트 — UE 검증 MaterialType MTV_*, 6.11절 LS-G3).
    // flow와 다른 곳: 입력으로 정하는 고전 preset은 Slab 하나(Unlit 하나에만 닿으면 Unlit — UE
    // MES:632–662)이고 연산 차단용 후보 비트를 담지 않는다. 0이면 AddSurface가 flow로 채운다.
    uint16 budgetFlow = 0;
    // 아래 트리에 Weight 연산이 있는가다(parameter blending으로 버려지면 coverage < 1 — UE
    // bMayHaveCoverageLessThan1, Translator::AddSurface가 채운다).
    bool weightBelow = false;

    IrValueId& Field(SurfaceField field) noexcept {
        return fields[static_cast<usize>(field)];
    }

    IrValueId Field(SurfaceField field) const noexcept {
        return fields[static_cast<usize>(field)];
    }
};

} // namespace rocks::material::detail
