#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

// 레벨 인스턴스의 안쪽 레벨을 바깥 레벨에 굽는 두 단계다(Docs/Design/WorldStreaming 3.8절). 레벨
// 쿠커가 임시 Registry에 읽은, 편입하지 않은 Level에서만 부른다.
//
// 사용 예(쿠커 — 바깥 레벨 outer에 안쪽 레벨 inner를 굽는다):
//   const EmbeddedLevelActor placed[] = {{instanceActor, instanceTransform}};
//   if (auto removed = RemoveEmbeddedLevelActors(scratch, access, outer, placed); !removed) {
//       return removed;
//   }
//   // RemapEntities(EntityRemapCallbacks::embed)로 inner의 Entity ID와 배치를 바깥 값으로 바꾼다
//   if (auto merged = MergeEmbeddedLevel(scratch, access, outer, inner, instanceTransform, left);
//       !merged) {
//       return merged;
//   }
namespace rocks {

// 굽는 레벨 인스턴스 Actor 하나다.
struct EmbeddedLevelActor {
    ObjectHandle actor;
    // root의 Transform이다(그 Actor가 든 레벨의 좌표 — 레벨 저장이 적은 값,
    // LevelAsset::embeddedLevels). root가 없으면 항등이다.
    Transform transform;
};

// level의 Actor 목록에서 actors를 뺀다(남은 순서는 그대로다). 뺀 Actor의 root에 붙어 있던 다른
// Actor의 Component는 레벨 좌표의 자리를 지키며 부모 없는 Component가 된다. 뺀 Actor 아래 객체가
// 참조하는 펼친 노드 참조 행도 뺀다. 뺀 Actor를 가리키는 참조는 건드리지 않는다: weak는 본문에서
// null이 되고, 강한 참조가 있으면 본문이 그 Actor를 담으므로 호출자가 막아야 한다.
//
// 오류(아무것도 바꾸지 않는다): 편입한 Level·level의 Actor가 아니거나 두 번 든 actor·레벨
// 스크립트·받을 수 없는 Transform(IsAcceptableLevelTransform) InvalidArgument, 남는 Component가 뺄
// Actor의 root 아닌 Component나 socket에 붙어 있음 Unsupported(Error 로그), 부모 없는 root의 자리가
// transform과 다름 CorruptData(transform이 낡았다 — 붙은 root는 등록 전이라 대조하지 못한다),
// Level이 아니면 TypeMismatch, 객체 접근 오류, 할당 실패. 바꾸는 중의 실패는 섞인 상태를
// 남긴다(임시 Registry를 버린다).
ROCKS_WORLD_API Result<void>
RemoveEmbeddedLevelActors(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle level, Span<const EmbeddedLevelActor> actors) noexcept;

// source의 Actor·배치 기록·펼친 노드 참조 행을 순서대로 target 끝으로 옮긴다. Actor의 Scene
// Component는 편입과 같은 성분 규칙(LevelTransformPartsFor)으로 levelTransform만큼 옮긴다. 배치
// 기록의 Transform과 Entity ID는 RemapEntities의 embed가 이미 바꾼 값이다. source의 WorldSettings와
// 레벨 스크립트는 옮기지 않고 left 끝에 더한다(바깥 레벨의 것만 쓴다). source는 버릴 Level이 된다.
//
// 오류(아무것도 바꾸지 않는다): 편입한 Level·같은 Level·받을 수 없는 Transform InvalidArgument,
// 옮기는 Component가 옮기지 않는 Actor의 Component에 붙어 있음 Unsupported(Error 로그), Level이
// 아니면 TypeMismatch, 객체 접근 오류, 할당 실패. 바꾸는 중의 실패는 섞인 상태를 남긴다.
ROCKS_WORLD_API Result<void> MergeEmbeddedLevel(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                ObjectHandle target, ObjectHandle source,
                                                const Transform& levelTransform,
                                                Array<ObjectHandle>& left) noexcept;

} // namespace rocks
