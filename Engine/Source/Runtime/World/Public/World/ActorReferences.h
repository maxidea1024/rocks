#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <World/LevelExpandedReference.h>

namespace rocks {

// CollectActorReferences가 느슨한 참조(FieldFlags::LooseReference — Sparks `T?`·`Array<T>` 객체
// 필드)를 어떻게 다루는지다.
enum class LooseReferences : uint8 {
    // 다른 참조와 같이 더한다.
    Include,
    // 셀 사이 참조 행으로 담을 수 있는 것은 뺀다. 담을 수 없는 자리(Map·Set 항목)는 더한다.
    Skip
};

// 느슨한 참조 하나다(CollectLooseReferences).
struct LooseActorReference {
    explicit LooseActorReference(Allocator& allocator) noexcept : path(allocator) {
    }

    // 참조 주체(Actor나 그 아래 객체)와 그 안 자리의 경로다.
    ObjectHandle referrer;
    Array<PathStep> path;
    ObjectHandle target;
};

// actor와 그 아래 객체(Component 등)가 강한·weak 참조로 가리키는 actor 밖 객체를 out 끝에
// 더한다(처음 본 순서·중복 없음 — 앞서 out에 있던 것과도 겹치지 않는다). 쿠킹에 남는 것만 본다:
// EditorOnly 필드와 EditorOnly 클래스 객체(그 아래 포함)를 통한 참조는 빼고, 게임 실행 중 만든
// 객체와 저장하지 않는 클래스도 뺀다. 대상은 거르지 않는다 — 다른 Actor의 Component, 자기 Level,
// 에셋일 수 있으므로 호출자가 가른다. SoftEntityId·Soft 참조는 객체 참조가 아니라 넣지 않는다.
// 느슨한 참조는 loose를 따른다.
//
// 월드 스트리밍 Actor 기술자가 함께 있어야 하는 Actor를 찾는 데 쓴다(Docs/Design/WorldStreaming
// 2.5절). 소유 스레드에서 부르고 Registry를 바꾸지 않는다.
//
// 사용 예:
//   Array<ObjectHandle> targets(allocator);
//   if (auto collected = CollectActorReferences(world.Objects(), world.Access(), actor, targets,
//                                              LooseReferences::Skip);
//       !collected) {
//       return collected;
//   }
//
// 오류: actor가 Actor가 아니면 TypeMismatch, 객체 접근 오류(StaleHandle·Destroyed·WrongThread)는
// 그 오류, 인코더 한도 CapacityExceeded, 할당 실패. 실패하면 out의 더한 부분은 정해지지 않는다.
ROCKS_WORLD_API Result<void> CollectActorReferences(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle actor, Array<ObjectHandle>& out,
                                                    LooseReferences loose) noexcept;

// actor와 그 아래 객체의 느슨한 참조 가운데 셀 사이 참조 행으로 담을 수 있는 것을 out 끝에
// 더한다(CollectActorReferences가 Skip으로 빼는 것과 정확히 같은 집합 — 자리마다 하나). 스트리밍
// 셀을 나눌 때 다른 본문을 가리키는 것을 행으로 만드는 데 쓴다. 오류는 CollectActorReferences와
// 같다.
ROCKS_WORLD_API Result<void> CollectLooseReferences(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle actor,
                                                    Array<LooseActorReference>& out) noexcept;

// row의 자리가 느슨한 참조인지다(참조 주체나 경로를 풀지 못하면 거짓). 셀을 나눌 때 셀 사이 참조
// 행으로 바뀌므로 배치와 한 셀일 필요가 없다.
ROCKS_WORLD_API bool IsLooseReferenceRow(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const LevelExpandedReference& row) noexcept;

} // namespace rocks
