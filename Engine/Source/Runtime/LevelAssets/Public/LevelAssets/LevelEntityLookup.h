#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/EntityRef.h>

// 레벨 본문 노드를 (같은 레벨 값 entityGuid, Actor 아래 이름 경로)로 찾는다(Docs/Design/
// LevelPackage/07-ComponentData.ko.md 7.2절 — World 장부 없이 Registry만 본다). 에디터 열기(편입
// 전)·쿠킹(임시 Registry)·로드(편입 전)·Tryout 복제가 같은 함수를 쓴다. 키는 World::MakeEntityRef
// (referrerLevel = 그 Level)가 만든 값이다.
//
// 스레드: registry 소유 스레드 전용이다.
//
// 사용 예:
//   Array<LevelEntityActor> table(allocator);
//   if (auto built = BuildLevelEntityTable(registry, access, level, table); !built) { ... }
//   const ObjectHandle node = FindLevelEntityNode(registry, access, table.View(), ref);
//   if (node.IsNull()) { ... }   // 그 경로의 객체가 없다
namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// level(Registry의 Level)의 본문 Actor 하나와 그 같은 레벨 entityGuid다(BuildLevelEntityTable이
// entity 순으로 정렬한다).
struct LevelEntityActor {
    Guid entity;
    ObjectHandle actor;
};

// level의 본문 Actor(Level::Actors — null 제외) 표를 entityGuid 순으로 out에 만든다(out의 이전
// 내용은 지운다). 같은 entityGuid의 Actor가 둘이면 어느 쪽을 찾을지 정하지 않는다(저장 검증이
// 막는다). 오류: 객체 접근 오류(StaleHandle·WrongContext 등), 할당 실패.
ROCKS_LEVELASSETS_API Result<void> BuildLevelEntityTable(ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle level,
                                                         Array<LevelEntityActor>& out) noexcept;

// table에서 ref.entity의 Actor를 찾고 ref.subPath를 이름마다 FindChild로 내려간다(World::Resolve와
// 같은 경로 규칙 — 장부 없이). 없으면(Actor 없음·경로 이름 없음) null handle이다.
ROCKS_LEVELASSETS_API ObjectHandle FindLevelEntityNode(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       Span<const LevelEntityActor> table,
                                                       const EntityRef& ref) noexcept;

// FindLevelEntityNode의 반대다. node에서 Outer를 올라가 만난 Actor의 entityGuid와, 그 아래 이름
// 경로를 준다. node가 Actor면 경로가 비어 있다. World::MakeEntityRef와 같은 경로 규칙을 World 장부
// 없이 쓴다. 쿠킹이 편집 행이 없는 노드의 행 키를 만들 때 쓴다(Docs/Design/LevelPackage/
// 07-ComponentData.ko.md 7.4절). 오류: 위에 Actor가 없거나 깊이가 World::MaxEntityRefDepth를 넘음
// InvalidArgument, 객체 접근 오류, 할당 실패.
ROCKS_LEVELASSETS_API Result<EntityRef> MakeLevelEntityRef(Allocator& allocator,
                                                           ObjectRegistry& registry,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle node) noexcept;

} // namespace rocks
