#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// Actor를 복제할 수 없는 까닭이다.
enum class ActorDuplicateRefusal : uint8 {
    None,
    // Actor::CanBeDuplicated가 거짓이다(World Settings, 레벨 스크립트, 지형의 region 등).
    ClassRefuses,
    // 복제할 수 없는 prefab 인스턴스의 Actor다. 레벨이 추적하지 않는 인스턴스이거나, 상태를 배치
    // 기록에 담지 못한다. 다른 Actor의 일부로 든 것도 이것이다.
    PrefabInstance,
    // 저장하지 않는 Actor다(저장하지 않는 클래스, 게임이 만든 것, 미리보기,
    // SpawnParams::transient).
    Transient
};

// actor를 복제할 수 있는지다. DuplicateActorsRecorded는 하나라도 None이 아니면 아무것도 만들지
// 않으므로, 메뉴를 켜고 끄거나 뺄 것을 고를 때 먼저 부른다. 오류: 이 World의 Actor가 아니면
// World::GetActorState의 오류, 파괴 대기면 InvalidArgument.
//
// 놓은 prefab 인스턴스의 Actor는 인스턴스 전체를 뜻하므로 그 클래스는 보지 않는다. 인스턴스의 지금
// 상태를 기록할 수 있는지도 보지 않는다. 그것까지 알려면 PlanActorDuplicate를 부른다.
//
// 사용 예:
//   auto refusal = CheckActorDuplicate(world, actor);
//   const bool enabled = refusal && refusal.Value() == ActorDuplicateRefusal::None;
ROCKS_EDITORBACKEND_API Result<ActorDuplicateRefusal>
CheckActorDuplicate(World& world, ObjectHandle actor) noexcept;

struct ActorDuplicateOptions {
    // 사본을 옮기는 양이다(World 기준, cm). 부모도 함께 복제한 Actor는 부모를 따라간다.
    Vec3d offset{};
};

// 편집 World의 Actor들을 한 번에 복제하고 생성 기록 하나로 남긴다(Docs/Design/RocksStrata/
// 59-ActorDuplicate.ko.md — UE ULevelFactory 복사·붙여넣기와 edactDuplicateSelected).
//
// 사본은 소스와 같은 Level에 들고 값, component, 부착, 폴더가 같다. 사본끼리의 참조는 사본을
// 가리키고 밖을 가리키는 참조는 그대로다. Entity Guid와 보이는 이름은 새로 짓는다. 자식 Actor는
// 저절로 더하지 않으므로 함께 복제하려면 sources에 넣는다. 부모와 자식이 함께 있으면 자식의 사본은
// 부모의 사본에 붙는다. Actor가 자기 일부라고 알린 Actor(Actor::AppendDuplicateParts — 지형의
// region)는 저절로 함께 복제한다. 등록하기 전에 사본마다 Actor::OnDuplicated와
// Component::OnDuplicated를 부른다.
//
// 놓은 prefab 인스턴스의 Actor는 인스턴스 전체를 뜻한다(Docs/Design/Prefab/41-Pf10dDuplicate.ko.md
// 16.45.20절). 사본은 같은 prefab의 새 인스턴스이고 override와 더하고 지운 객체가 같다. 같은
// 인스턴스의 Actor를 여럿 주면 사본은 하나이고 copies는 저마다의 짝을 준다. 인스턴스의 객체에는
// OnDuplicated를 부르지 않는다. 기록은 보통 Actor와 따로 한 단계다.
//
// 인자:
// - sources: 이 World의 서로 다른 Actor다.
// - copies: sources와 크기가 같다. 같은 자리에 사본의 handle을 받는다. 실패하면 모두 null이다.
//   sources에 없던 일부의 사본은 여기 없지만 기록에는 함께 든다.
//
// 선택과 뷰포트는 바꾸지 않는다. Transaction은 부르는 쪽이 연다. 열린 Transaction이 없으면 기록
// 없이 만들고 Warning을 남긴다.
//
// 사용 예:
//   TransactionScope scope(history, "Duplicate Actors");
//   Array<ObjectHandle> copies(allocator);
//   if (!copies.TryResize(selected.Size())) { ... }
//   auto made = DuplicateActorsRecorded(history, world, selected, {.offset = {100.0, 0.0, 0.0}},
//                                       copies.View());
//
// 오류(어느 것이든 만든 것을 남기지 않는다):
// - InvalidArgument: 빈 sources, 크기가 다른 copies, 같은 Actor 둘, 파괴 대기 Actor, 유한하지 않은
//   offset, 옮긴 자리를 부모 기준으로 나타낼 수 없음(부모의 크기가 0), 두 Actor가 같은 Actor를
//   일부라고 함, 한 Actor가 같은 일부를 두 번 줌, Actor가 자기의 일부임(다른 일부를 거쳐서도).
// - Unsupported: CheckActorDuplicate가 None이 아님(sources에 있는 다른 Actor의 일부면
//   ClassRefuses는 받는다), 일부가 prefab 인스턴스의 것이거나 저장하지 않는 것임, 편집 World가
//   아님, 인스턴스가 밖에 붙었거나 밖을 가리키거나 기록하지 못하는 값을 가졌거나 읽기 전용 레벨에
//   있음, Actor::RenewsDuplicateIds인 Actor와 그것을 가리키는 인스턴스를 함께 줌, 사본끼리의
//   Required 참조라 undo가 끊을 수 없음(기록할 때만).
// - Busy: Tick이나 hook 안, 다른 편집 진행 중.
// - CapacityExceeded: 레벨 하나의 한도를 넘는 객체 수나 prefab 배치 수.
// - 그 밖: AppendDuplicateParts와 OnDuplicated의 오류, 편집 데이터 hook의 오류, Actor의 등록
// 실패(World::FinishSpawning의 오류), 할당 실패.
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API Result<void>
DuplicateActorsRecorded(TransactionHistory& history, World& world, Span<const ObjectHandle> sources,
                        const ActorDuplicateOptions& options, Span<ObjectHandle> copies) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
