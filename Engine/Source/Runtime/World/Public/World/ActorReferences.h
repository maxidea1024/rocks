#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// actor와 그 아래 객체(Component 등)가 강한·weak 참조로 가리키는 actor 밖 객체를 out 끝에
// 더한다(처음 본 순서·중복 없음 — 앞서 out에 있던 것과도 겹치지 않는다). 쿠킹에 남는 것만 본다:
// EditorOnly 필드와 EditorOnly 클래스 객체(그 아래 포함)를 통한 참조는 빼고, 게임 실행 중 만든
// 객체와 저장하지 않는 클래스도 뺀다. 대상은 거르지 않는다 — 다른 Actor의 Component, 자기 Level,
// 에셋일 수 있으므로 호출자가 가른다. SoftEntityId·Soft 참조는 객체 참조가 아니라 넣지 않는다.
//
// 월드 스트리밍 Actor 기술자가 함께 있어야 하는 Actor를 찾는 데 쓴다(Docs/Design/WorldStreaming
// 2.5절). 소유 스레드에서 부르고 Registry를 바꾸지 않는다.
//
// 사용 예:
//   Array<ObjectHandle> targets(allocator);
//   if (auto collected = CollectActorReferences(world.Objects(), world.Access(), actor, targets);
//       !collected) {
//       return collected;
//   }
//
// 오류: actor가 Actor가 아니면 TypeMismatch, 객체 접근 오류(StaleHandle·Destroyed·WrongThread)는
// 그 오류, 인코더 한도 CapacityExceeded, 할당 실패. 실패하면 out의 더한 부분은 정해지지 않는다.
ROCKS_WORLD_API Result<void> CollectActorReferences(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle actor,
                                                    Array<ObjectHandle>& out) noexcept;

} // namespace rocks
