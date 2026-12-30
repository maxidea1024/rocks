#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// edit layer 조작을 메뉴 규칙으로 거부한 까닭이다(Docs/Design/Terrain 5.5절 TN2d2 세부 "거부"
// 테이블 — UE FLandscapeEditLayerCustomizationCommon·FLandscapeEditorCustomNodeBuilder_Layers의
// Can* 검사). 질의 함수(CanDeleteTerrainEditLayer 등)가 돌려주고, 조작 함수는 None이 아니면
// InvalidArgument와 Warning 하나(이유 글)로 끝낸다. UI는 이 값으로 Loc 이유 글을 고른다(TN6).
//
// 사용 예:
//   auto refusal = CanDeleteTerrainEditLayer(world, terrain, layerGuid);
//   const bool enabled = refusal && refusal.Value() == TerrainEditLayerRefusal::None;
//
// 에디터 데이터 빌드에만 있다.
enum class TerrainEditLayerRefusal : uint8 {
    // 거부하지 않는다.
    None,
    // layer 수가 상한(TerrainSettings::maxNumberOfLayers) 이상이다(Create).
    MaxLayersReached,
    // 하나만 둘 수 있는 종류의 layer가 이미 있다(Create).
    SingleLayerKindExists,
    // 남은 layer가 하나뿐이다(Delete).
    LastLayer,
    // 대상 layer가 잠겼다(Delete·Reorder·Rename·보이기·alpha·Clear, 붓 도구), Collapse All은 잠긴
    // layer가 있다.
    Locked,
    // 같은 이름(대소문자 무시)의 다른 layer가 있다(Rename).
    NameExists,
    // 그 대상 종류에 alpha가 없는 layer다(alpha).
    AlphaUnsupported,
    // layer가 하나 이하다(Collapse·Collapse All).
    NotEnoughLayers,
    // 첫 layer는 아래로 합칠 수 없다(Collapse).
    FirstLayer,
    // 합칠 layer의 종류가 아래로 합치기를 지원하지 않는다(Collapse).
    CannotCollapseTo,
    // 받는 layer의 종류가 위 layer를 받지 않는다(Collapse·Collapse All).
    CannotBeCollapsedAway,
    // 합칠(지워질) layer가 잠겼다(Collapse).
    TopLocked,
    // 받는 layer가 잠겼다(Collapse).
    BottomLocked,
    // 대상 layer가 숨겨졌다(Clear와 붓 도구 — UE CanEditLayer).
    Hidden,
    // spline layer다 — spline 도구만 쓴다(Clear와 붓 도구).
    ReservedForSplines,
    // 종류가 편집 도구를 지원하지 않는다(SupportsEditingTools 거짓 — Clear와 붓 도구).
    EditingUnsupported,
    // 칠 layer info가 없다(칠 layer 하나 Clear — UE CanEditTargetLayer).
    NoLayerInfo,
    // 합칠 layer에 스크립트 brush가 붙었다(Collapse). 숨긴 것도 센다.
    TopHasBrushes,
    // 받는 layer에 스크립트 brush가 붙었다(Collapse).
    BottomHasBrushes,
    // 스크립트 brush의 결과가 아직 없거나 낡았다(Collapse All).
    BrushesUpdating,
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
