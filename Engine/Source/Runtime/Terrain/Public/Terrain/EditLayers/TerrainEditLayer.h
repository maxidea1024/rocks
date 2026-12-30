#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Math/Interval.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/EditLayers/TerrainHeightBlendMode.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/Layers/TerrainLayerInfo.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditChange.h>
#endif

namespace rocks {

// 지형 edit layer 하나다(Docs/Design/Terrain 5.2절 — UE ULandscapeEditLayerBase,
// L/Classes/LandscapeEditLayer.h:42–380). 지형(Terrain::editLayers, TN2b — 에디터 데이터 빌드만)의
// 하위 객체이고 아래가 0번이다. 필드는 UE처럼 모두 에디터 데이터 빌드(ROCKS_WITH_EDITOR_DATA)에만
// 있다(UE WITH_EDITORONLY_DATA — 게임은 병합·쿠킹 결과만 읽는다, TND2). 클래스와 능력 질의는 모든
// 빌드에 있다. 높이·weight 데이터는 component 편집 소스에 guid로 붙는다(TerrainEditLayerData).
// 종류는 하위 클래스가 정한다: TerrainStandardLayer(도구로 고침), TerrainSplineLayer(spline
// 래스터), TerrainProceduralLayer(내용을 계산하는 layer — TerrainPatchLayer).
//
// 능력 질의 일곱은 UE와 같은 이름·뜻이다(BP brush는 Rocks 스크립트 brush). 값을 바꾸는 조작(만들기·
// 지우기·합치기·순서)은 TerrainTools TerrainEditLayerOps(TN2d)가 EditObjects로 한다 — 이 클래스는
// 데이터와 질의만 갖는다. guid는 만드는 조작이 새로 넣는다(기본 0 — 로드 객체도 같은 생성자를
// 거치므로 생성자에서 만들지 않는다).
//
// 사용 예(높이 섞기 입력):
//   if (layer.visible && layer.AlphaForTargetType(TerrainToolTargetType::Heightmap) != 0.0f) {
//       const TerrainHeightBlendMode mode = layer.HeightBlendMode();
//   }
//
// 스레드: 지형 World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_TERRAIN_API TerrainEditLayer : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainEditLayer(Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : subtractiveLayers(allocator)
#endif
    {
        (void)allocator;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 소스 데이터와 잇는 식별자다(UE Guid).
    ROCKS_PROPERTY(EditorOnly)
    Guid guid;

    // layer 이름이다(UE LayerName — 지형 안에서 유일, 조작이 정한다).
    ROCKS_PROPERTY(EditorOnly)
    Name name;

    // 병합에 드는지다(UE bVisible).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Edit Layer",
                   Help = "Whether this edit layer is merged.")
    bool visible = true;

    // 도구·조작으로 고치지 못하게 잠갔는지다(UE bLocked).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Edit Layer",
                   Help = "Locked edit layers cannot be modified by tools or operations.")
    bool locked = false;

    // 높이 섞기 세기다(UE HeightmapAlpha, [−1, 1]).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Edit Layer", Min = -1, Max = 1,
                   Help = "Strength of this edit layer's height contribution.")
    float heightAlpha = 1.0f;

    // weight 섞기 세기다(UE WeightmapAlpha, [0, 1]).
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Edit Layer", Min = 0, Max = 1,
                   Help = "Strength of this edit layer's paint layer contribution.")
    float weightAlpha = 1.0f;

    // 이 edit layer에서 빼기(Subtractive)로 섞는 칠 layer다(UE WeightmapLayerAllocationBlend의 참
    // 항목 — 대표 에셋 참조, asset id 오름차순, 중복 없음).
    ROCKS_PROPERTY(EditorOnly)
    Array<SoftObjectRef<TerrainLayerInfo>> subtractiveLayers;
#endif

    // 대상 종류를 다루는지다(UE SupportsTargetType).
    virtual bool SupportsTargetType(TerrainToolTargetType type) const noexcept = 0;

    // 높이·weight 데이터를 지형에 저장하는지다(UE NeedsPersistentTextures — 순수 절차 layer는
    // 거짓).
    virtual bool NeedsPersistentTextures() const noexcept = 0;

    // 편집 도구로 고칠 수 있는지다(UE SupportsEditingTools).
    virtual bool SupportsEditingTools() const noexcept = 0;

    // 같은 종류를 둘 이상 둘 수 있는지다(UE SupportsMultiple).
    virtual bool SupportsMultiple() const noexcept = 0;

    // 위 layer를 이 layer로 합칠 수 있는지다(UE SupportsBeingCollapsedAway).
    virtual bool SupportsBeingCollapsedAway() const noexcept = 0;

    // 이 layer를 아래 layer로 합칠 수 있는지다(UE SupportsCollapsingTo).
    virtual bool SupportsCollapsingTo() const noexcept = 0;

    // 스크립트 brush를 둘 수 있는지다(UE SupportsBlueprintBrushes — TN15).
    virtual bool SupportsScriptBrushes() const noexcept = 0;

    // 새 layer의 기본 이름이다(UE GetDefaultName — 정적 문자열).
    virtual StringView DefaultName() const noexcept = 0;

    // 대상 종류에 alpha가 있는지다(UE SupportsAlphaForTargetType — 기본은 Heightmap·Weightmap).
    virtual bool SupportsAlphaForTargetType(TerrainToolTargetType type) const noexcept;

    // 높이 섞기 방식이다(UE GetBlendMode — 기본 Additive).
    virtual TerrainHeightBlendMode HeightBlendMode() const noexcept;

    // 대상 종류의 alpha 범위다(UE GetAlphaRangeForTargetType — Heightmap [−1, 1], 그 밖 [0, 1]).
    static Interval<float> AlphaRange(TerrainToolTargetType type) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 대상 종류의 alpha다(Heightmap = heightAlpha, Weightmap = weightAlpha, Visibility와 alpha를
    // 지원하지 않는 layer는 1 — UE GetAlphaForTargetType과 spline 재정의).
    float AlphaForTargetType(TerrainToolTargetType type) const noexcept;

    // 값이 범위 안인지다(heightAlpha·weightAlpha가 AlphaRange 안의 유한 값, subtractiveLayers는
    // null이 아닌 대표 에셋 참조이고 asset id 오름차순·중복 없음). guid는 보지 않는다(만드는 조작
    // 전의 layer도 값 검사를 받는다). 객체를 바꾸지 않는다. 오류: 어기면 InvalidArgument.
    // 예: if (auto valid = layer.Validate(); !valid) { /* Inspector에 범위 밖 표시 */ }
    Result<void> Validate() const noexcept;

    // 편집 가능 판정 hook이다(Docs/Design/Terrain 5.5절 TN2d2 — UE
    // ULandscapeEditLayerBase::CanEditChange, LandscapeEditLayer.cpp:295).
    // 출처가 User인 편집(Inspector)만 본다(UE CanEditChange는 속성 편집기만 부른다 — 도구·조작
    // 함수(Tool)·복사·undo는 참이고, 조작 함수 TerrainEditLayerOps는 메뉴 거부 규칙을 스스로
    // 본다): locked는 늘 참, 잠긴 layer의 다른 필드는 거짓, heightAlpha·weightAlpha는 그 대상
    // 종류의 alpha를 지원할 때만 참이다. 편집 진입점(EditObjects·EditField·InteractiveEdit)과
    // CanEditTargets가 부른다. 예:
    //   bool editable = layer.CanEdit(EditQuery{visibleField, path, EditOrigin::User});
    bool CanEdit(const EditQuery& query) const noexcept;
#endif
};

} // namespace rocks
