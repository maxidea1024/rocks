#pragma once

#include <Inspector/InspectorClassLayout.h>

namespace rocks::editor {

// Inspector 모듈의 기본 배치 등록 주인 이름이다(값 칸 기본 공장과 같은 주인).
inline constexpr StringView InspectorDefaultLayoutsOwner = "Inspector";

// Actor 기본 배치를 등록한다(Docs/Design/RocksStrata 29장 ST6d 세부 3 — UE FActorDetails의
// TransformCommon 범주와 FComponentTransformDetails): 모든 대상에 루트 구성 요소가 있으면
// "Transform" 범주(Transform 우선순위) 맨 위에 루트 구성 요소들의 relativeTransform 멤버를
// Location·Rotation·Scale 행으로 넣고, 선언 컴포넌트의 필드를 각자의 범주에 넣는다(47.5절 CT2).
// SceneComponent 배치는 직접 골랐을 때 같은 Transform 행을 보이고 Actor 속성 안에서는 Transform
// 필드를 숨긴다. WorldSettings 배치는 Actor hidden 필드를 숨긴다(41.3절 1 —
// UE FWorldSettingsDetails). 오류는 등록 오류다(Register — 앞 등록이 실패하면 뒤는 하지 않는다,
// 호출자가 주인으로 지운다).
Result<void> RegisterDefaultClassLayouts(InspectorClassLayouts& layouts) noexcept;

} // namespace rocks::editor
