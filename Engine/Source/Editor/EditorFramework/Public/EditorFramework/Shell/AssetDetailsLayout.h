#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// Inspector가 정의한다(Inspector/InspectorLayoutBuilder.h — 배치 작성기).
class InspectorLayoutBuilder;

// 보기 하나에만 거는 Inspector 배치다(Docs/Design/RocksStrata 29장 ST6d 세부 6 ST6d4 — UE
// IDetailsView::RegisterInstancedCustomPropertyLayout). 등록부 배치(함수 포인터 — 상태 없음)와 달리
// customize가 상태(창의 고른 섹션·미리보기 LOD 등)를 잡을 수 있다. 같은 type의 등록부 배치 대신
// 쓰인다(조상 타입 배치는 그대로). 셸 세부 공장(AssetDetailsArgs::instanceLayouts)과
// InspectorViewArgs::instanceLayouts가 받는다. 보기는 배열을 빌리므로(delegate가 이동 전용이다)
// 배열과 customize가 잡은 상태는 보기를 놓을 때까지(셸 세부 내용이면 그 release까지) 살아야 한다.
//
// 사용 예(메시 편집기 창 — 창이 details_와 layouts_를 쥔다):
//   layouts_[0] = {.type = TypeIdOf<SkeletalMesh>(),
//                  .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
//                      &details_, &MeshDetailsLayout::Customize)};
//   AssetDetailsArgs args = editor.details;
//   args.instanceLayouts = Span<const InspectorInstanceLayout>(layouts_, 1);
struct InspectorInstanceLayout {
    TypeId type{};
    Delegate<Result<void>(InspectorLayoutBuilder&)> customize{};
};

} // namespace rocks::editor
