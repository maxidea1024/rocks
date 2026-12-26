#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/Package.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Terrain/Layers/TerrainLayerBlendMethod.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/Layers/TerrainSplineModulationColorMask.h>
#include <Texture/Texture.h>

namespace rocks {

struct TerrainSettings;

// 칠 layer 하나의 정의 에셋이다(Docs/Design/Terrain 2.6절 — UE ULandscapeLayerInfoObject,
// L/Classes/LandscapeLayerInfoObject.h:56–263). 지형의 targetLayers가 칠 layer 이름 → 이 에셋으로
// 잇고, 편집 원천·병합은 이 에셋의 id로 칠 layer를 가리킨다. 구멍 layer는 엔진 콘텐츠
// `/Engine/Terrain/HoleLayer`(EngineTerrainHoleLayerId)다.
//
// 필드 배치는 UE와 같다: 이름·물리 재질·단단함·사용 표시 색·섞기 방식·섞기 묶음은 모든 빌드,
// 충돌 우세 최소 weight와 spline 감쇠 변조는 에디터 데이터 빌드(ROCKS_WITH_EDITOR_DATA)만이다.
// 범위는 편집기가 자르지 않고 Validate가 거부한다(PhysicalMaterial과 같은 규칙).
//
// 새 layer info를 만드는 곳(Create Layer Info·새 지형 만들기)은 기본 원본이 없으면
// ApplyNewLayerInfoDefaults로 사용 표시 색과 섞기 방식 기본을, settings.defaultLayerInfoObject의
// 사본이면 ApplyCopiedLayerInfoDefaults로 사용 표시 색만 채운다(UE CreateTargetLayerInfo —
// LandscapeUtils.cpp:313–326). 일반 에셋 만들기(asset-new·에디터 새 에셋)는 이 기본을 채우지 않는다
// (2.6절 TN2a 세부 — 구멍 layer가 그 값이다).
//
// 사용 예(병합 입력 값 만들기):
//   TerrainPaintLayerBlend blend;
//   if (auto made = grass.MakePaintLayerBlend(blend); !made) { /* 대표 에셋이 아니거나 범위 밖 */ }
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_TERRAIN_API TerrainLayerInfo final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainLayerInfo(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 칠 layer 이름이다(UE LayerName — 만드는 곳이 정하고 Inspector는 보이기만 한다).
    ROCKS_PROPERTY(DisplayOnly, Category = "Terrain Layer Info",
                   Help = "Name of the paint layer this asset defines.")
    Name layerName;

    // 이 layer가 우세한 곳의 물리 재질이다(UE PhysMaterial — 비면 지형의 기본 물리 재질).
    ROCKS_PROPERTY(Edit, Category = "Terrain Layer Info", DisplayName = "Physical Material",
                   Help = "Physical material to use when this layer is the predominant one at a "
                          "given location.")
    ObjectRef<PhysicalMaterial> physicalMaterial;

    // Erosion 도구에 대한 저항이다(UE Hardness — 0은 완전히 깎이고 1은 깎이지 않는다, [0, 1]).
    ROCKS_PROPERTY(Edit, Category = "Terrain Layer Info", Min = 0, Max = 1,
                   Help = "Defines how much 'resistance' areas painted with this layer will offer "
                          "to the Erosion tool. 0 is fully affected, 1 is fully unaffected.")
    float hardness = 0.0f;

#if ROCKS_WITH_EDITOR_DATA
    // 충돌 우세 layer로 뽑히려면 칠해야 하는 최소 weight다(UE MinimumCollisionRelevanceWeight,
    // [0, 1]).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Terrain Layer Info", Min = 0, Max = 1,
                   Help = "The minimum weight that needs to be painted for that layer to be "
                          "picked up as the dominant physical layer.")
    float minimumCollisionRelevanceWeight = 0.0f;

    // spline 감쇠 alpha를 변조하는 텍스처다(UE SplineFalloffModulationTexture — 6.4절).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Spline Falloff Modulation",
                   DisplayName = "Texture",
                   Help = "Texture to modulate the Splines Falloff Layer Alpha.")
    ObjectRef<Texture2D> splineFalloffModulationTexture;

    // 변조 텍스처에서 읽는 채널이다(UE SplineFalloffModulationColorMask).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Spline Falloff Modulation",
                   DisplayName = "Color Mask",
                   Help = "Defines which channel of the Spline Falloff Modulation Texture to use.")
    TerrainSplineModulationColorMask splineFalloffModulationColorMask =
        TerrainSplineModulationColorMask::Red;

    // 변조 텍스처의 반복 배율이다(UE SplineFalloffModulationTiling — 0.01 이상).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Spline Falloff Modulation", DisplayName = "Tiling",
                   Min = 0.01,
                   Help = "Defines the tiling to use when sampling the Spline Falloff Modulation "
                          "Texture.")
    float splineFalloffModulationTiling = 1.0f;

    // 변조 텍스처 표본의 더하는 값이다(UE SplineFalloffModulationBias — 0 이상).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Spline Falloff Modulation", DisplayName = "Bias",
                   Min = 0,
                   Help = "Defines the offset to use when sampling the Spline Falloff Modulation "
                          "Texture.")
    float splineFalloffModulationBias = 0.5f;

    // 변조 텍스처 표본에 곱하는 값이다(UE SplineFalloffModulationScale — 0 이상).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Spline Falloff Modulation", DisplayName = "Scale",
                   Min = 0,
                   Help = "Allows to scale the value sampled from the Spline Falloff Modulation "
                          "Texture.")
    float splineFalloffModulationScale = 1.0f;
#endif

    // layer 사용 표시 보기의 색이다(UE LayerUsageDebugColor — 기본 (0, 0, 0, 0), 새 layer info는
    // ApplyNewLayerInfoDefaults·ApplyCopiedLayerInfoDefaults가 경로에서 만든 색을 넣는다).
    ROCKS_PROPERTY(Edit, Category = "Terrain Layer Info",
                   Help = "The color to use for layer usage debug.")
    LinearColor layerUsageDebugColor = LinearColor(0.0f, 0.0f, 0.0f, 0.0f);

    // 다른 칠 layer와의 섞기 방식이다(UE BlendMethod).
    ROCKS_PROPERTY(Edit, Category = "Terrain Layer Info",
                   Help = "Allows this layer's final weight to be adjusted against others.")
    TerrainLayerBlendMethod blendMethod = TerrainLayerBlendMethod::None;

    // PremultipliedAlphaBlending의 묶음 이름이다(UE BlendGroup — 다른 방식이면 쓰지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Terrain Layer Info",
                   Help = "Only used by Premultiplied Alpha Blending. Target layers of the same "
                          "group are adjusted against one another.")
    Name blendGroup;

    // 값이 범위 안인지다(hardness·minimumCollisionRelevanceWeight는 유한한 [0, 1], spline 감쇠
    // 변조 tiling ≥ 0.01·bias ≥ 0·scale ≥ 0(유한), blendMethod·colorMask는 알려진 값). 객체를
    // 바꾸지 않고, 결과는 지금 값에만 맞다(값을 고치면 다시 부른다). 오류: 범위 밖이면
    // InvalidArgument(어긴 칸마다 같다).
    // 예: if (auto valid = info.Validate(); !valid) { /* Inspector에 범위 밖 표시 */ }
    Result<void> Validate() const noexcept;

    // 병합 입력 값으로 바꾼다(layerInfo = 이 에셋 id, layerName은 그대로, blendGroup은
    // PremultipliedAlphaBlending일 때만 — UE GetBlendGroup, hole = 구멍 layer 엔진 에셋인지). 오류:
    // Validate의 오류, 대표 에셋이 아님(id null — InvalidArgument). 실패하면 out을 바꾸지 않는다.
    Result<void> MakePaintLayerBlend(TerrainPaintLayerBlend& out) const noexcept;

    // 패키지 경로에서 사용 표시 색을 만든다(UTF-8 경로의 엔진 콘텐츠 해시(BLAKE3 ContentHasher)
    // 앞 세 byte / 255, alpha 1 — UE GenerateLayerUsageDebugColor의 규칙). 같은 경로는 늘 같은
    // 색이다.
    // 예: MakeUsageDebugColor("/Game/Terrain/Grass_LayerInfo").
    static LinearColor MakeUsageDebugColor(StringView packagePath) noexcept;

    // 기본 원본 없이 만든 새 layer info의 기본을 채운다: 사용 표시 색 =
    // MakeUsageDebugColor(packagePath), 섞기 방식 = settings.targetLayerDefaultBlendMethod(UE
    // 생성자와 CreateTargetLayerInfo). 만든 직후, 저장 전에 한 번 부른다(settings·packagePath는
    // 호출 동안만 읽는다). 실패하지 않는다.
    // 예: info.ApplyNewLayerInfoDefaults(settings, "/Game/Terrain/Grass_LayerInfo");
    void ApplyNewLayerInfoDefaults(const TerrainSettings& settings,
                                   StringView packagePath) noexcept;

    // settings.defaultLayerInfoObject의 사본으로 만든 새 layer info의 기본을 채운다: 사용 표시 색만
    // MakeUsageDebugColor(packagePath)로 다시 만들고 섞기 방식 등 나머지는 사본 값 그대로 둔다(UE
    // CreateTargetLayerInfo — 사본에도 SetLayerUsageDebugColor). 사본을 만든 직후, 저장 전에 한 번
    // 부른다. 실패하지 않는다.
    // 예: copy.ApplyCopiedLayerInfoDefaults("/Game/Terrain/Rock_LayerInfo");
    void ApplyCopiedLayerInfoDefaults(StringView packagePath) noexcept;
};

} // namespace rocks
