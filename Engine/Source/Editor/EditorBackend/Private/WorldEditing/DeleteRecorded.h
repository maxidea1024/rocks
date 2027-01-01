#pragma once

#include "AttachRecord.h"
#include "PlacedPrefabLookup.h"
#include "SubtreeRecord.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor::detail {

// SceneComponent node의 부모를 돌려주고 자식 목록을 children에 베낀다(SceneComponent가 아니면
// TypeMismatch).
Result<ObjectHandle> ReadHierarchy(World& world, ObjectHandle node,
                                   Array<ObjectHandle>& children) noexcept;

// Component 삭제의 승격이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 c3·
// c3 리뷰 — UE USceneComponent::DestroyComponent(true)의 비루트 경로): 목록 순서대로 자신을
// 부모에서 떼고(KeepWorld), EditorOnly 아닌 첫 자식(없으면 첫 자식)을 그 부모의 자신이 있던 색인에
// 붙이고(KeepWorld, socket 없음), 나머지 자식을 승격한 자식 아래에 붙인다(KeepWorld). 부모가 없으면
// 승격하지 않고 모든 자식을 뗀다(UE ensure 실패 — ChildToPromote가 null). 뒤 Component의 자식
// 목록은 앞 처리 뒤의 것이다.
Result<void> PromoteForComponentDelete(World& world, Span<const ObjectHandle> components,
                                       AttachRecord& attachments, Allocator& allocator) noexcept;

// 기록되는 삭제의 공통 경로다(17.3절 1–5단계, 17.11절 c3 삭제 순서): 삭제 집합 → 끊기(영수증) →
// 확보 → 기록 만들기 → 기록하며 떼기·승격 → 없애기 → 기록(회수). roots는 검증을 마친 루트다.
//
// instances는 함께 지울 prefab 인스턴스다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절 —
// kind가 Actor일 때만 준다). 참조는 목록 전체를 보고 한 번 끊고, 단계는 보통 Actor와 인스턴스가
// 하나씩이다. 인스턴스가 있으면 하나라도 지우지 못했을 때 모두 되살리고 오류를 돌려준다. roots와
// instances 가운데 하나는 비지 않는다.
Result<void> DeleteRecorded(TransactionHistory& history, World& world,
                            Span<const ObjectHandle> roots, SubtreeRecord::Roots kind,
                            Span<const PlacedPrefabTarget> instances = {}) noexcept;

// 기록 밖 Actor 삭제가 바꿀 부착 이웃(지울 부분 트리 노드의 부모·자식)의 패키지를 dirty로
// 둔다(19.3절 — 보수적으로 같은 부분 트리 안 이웃도 넣는다). 할당 실패면 Warning으로 알리고 그
// 이웃을 건너뛴다.
void MarkAttachmentNeighbors(TransactionHistory& history, World& world,
                             Span<const ObjectHandle> actors) noexcept;

} // namespace rocks::editor::detail
