#pragma once

#include "ReservedRecord.h"
#include "SubtreeRecord.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor::detail {

// 구조 진입 공통 검사다. 기록할지(열린 Transaction 있음)를 돌려준다.
Result<bool> EnterStructural(TransactionHistory& history, World& world) noexcept;

// objects에 놓은 prefab 인스턴스의 객체가 있으면 Warning을 남기고 Unsupported다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.16절). 구조 기록은 인스턴스의 장부를 되살리지 못하므로 아무것도 바꾸기
// 전에 부른다. action은 로그에 넣을 영어 동사구다(예: "deleted").
Result<void> RefusePlacedPrefab(World& world, Span<const ObjectHandle> objects,
                                StringView action) noexcept;

// 기록하지 않을 만든 Actor를 파괴 요청한다(World::DestroyActor — Component와 Actor 아래 일반 하위
// 객체가 함께 끝난다, 이미 요청됐으면 성공). 지우기 전에 패키지를 찾고(hook·prepare가 바꿨을 수
// 있다 — dirty로 둔다), 지우기가 실패했거나 hook·prepare가 World를 바꿨을 수 있으므로 기록 없이
// 바뀐 것으로 알린다(18.7절). 레벨 스크립트는 Level에서 비운다.
void DeleteUnrecordedActor(TransactionHistory& history, World& world, ObjectHandle actor) noexcept;

// 만든(FinishSpawning까지 끝난) Actor들의 생성을 기록 하나로 남긴다(SpawnActorRecorded 두
// 오버로드와 SpawnActorsRecorded — 17.11절, 40.15절 2 — 와 SetLevelScriptRecorded, 복제). roots는
// Actor나 LevelScript다. record가 거짓이면(열린 Transaction 없음) 기록 없이 알린다. 기록하지 못하면
// Actor를 모두 파괴 요청하고 그 오류다. attached는 다른 루트의 것이나 바깥에 붙은
// SceneComponent다(Docs/Design/RocksStrata/ 59-ActorDuplicate.ko.md STD428 — redo가 모두 되살린 뒤
// 다시 붙인다).
Result<void> RecordSpawnedActors(TransactionHistory& history, World& world,
                                 ReservedRecord& reservation, bool record,
                                 Span<const ObjectHandle> actors, SubtreeRecord::Roots roots,
                                 Span<const ObjectHandle> attached = {}) noexcept;

// RecordSpawnedActors가 넣을 단계를 만들고, undo가 끊지 못할 참조가 없는지 본다. 기록부에 넣지
// 않는다. 오류: 할당 실패, 되돌릴 수 없는 참조 Unsupported.
Result<UniquePtr<SubtreeRecord>> MakeSpawnRecord(TransactionHistory& history, World& world,
                                                 Span<const ObjectHandle> actors,
                                                 SubtreeRecord::Roots roots,
                                                 Span<const ObjectHandle> attached) noexcept;

// children(만든 SceneComponent) 가운데 지금 붙어 있는 것을 생성 기록에 넣을
// 차례(AttachRecord::AddCurrent)로 out에 더한다. 되살리기는 뒤에서부터 붙이므로 한 부모 안에서는
// 색인이 큰 것이 먼저다. 없어진 것은 건너뛴다. 오류: 할당 실패.
Result<void> AppendAttached(World& world, Span<const ObjectHandle> children,
                            Array<ObjectHandle>& out) noexcept;

// 기록하지 않을 더한 Component를 파괴 요청한다(이미 요청됐으면 성공). 패키지와 알림은
// DeleteUnrecordedActor와 같다.
void DeleteUnrecordedComponent(TransactionHistory& history, World& world,
                               ObjectHandle component) noexcept;

// 더한(FinishAddingComponent까지 끝난) Component들의 추가를 기록 하나로
// 남긴다(AddComponentsRecorded와 DuplicateComponentsRecorded). 부모 Actor는 모두 루트가 있거나
// 루트가 될 것이 없다. record가 거짓이면 기록 없이 알린다. 기록하지 못하면 Component를 모두 파괴
// 요청하고 그 오류다. attached는 RecordSpawnedActors와 같다.
Result<void> RecordAddedComponents(TransactionHistory& history, World& world,
                                   ReservedRecord& reservation, bool record,
                                   Span<const ObjectHandle> components,
                                   Span<const ObjectHandle> attached = {}) noexcept;

} // namespace rocks::editor::detail
