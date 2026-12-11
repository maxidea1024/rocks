#pragma once

#include <Inspector/InspectorClassLayout.h>

namespace rocks::editor {

// Inspector 모듈의 기본 배치 등록 주인 이름이다(값 칸 기본 공장과 같은 주인).
inline constexpr StringView InspectorDefaultLayoutsOwner = "Inspector";

// Actor 기본 배치를 등록한다(Docs/Design/RocksStrata 29장 ST6d 세부 3 — UE FActorDetails의
// TransformCommon 범주와 FComponentTransformDetails): 모든 대상에 루트 구성 요소가 있으면
// "Transform" 범주(Transform 우선순위) 맨 위에 루트 구성 요소들의 relativeTransform 멤버를
// Location·Rotation·Scale 행으로 넣는다. 오류는 등록 오류다(Register).
Result<void> RegisterDefaultClassLayouts(InspectorClassLayouts& layouts) noexcept;

} // namespace rocks::editor
