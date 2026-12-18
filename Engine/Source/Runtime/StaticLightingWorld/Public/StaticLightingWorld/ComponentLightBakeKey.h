#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

class World;

// World 컴포넌트의 굽기 키다(Docs/Design/Ignis 9.6·14.6.2절). World::MakeEntityRef로 (World 안
// Entity Guid, Actor 아래 경로)를 얻어 MakeLightBakeKey(entity, path)를 부른다. 런타임 proxy 찾기와
// 굽기 추출(IG3)이 이 함수 하나를 쓴다. Level 인스턴스의 Entity Guid는 인스턴스마다 다르므로 키도
// 다르다.
//
// scratch는 경로 문자열에만 쓴다(돌아오기 전에 놓는다).
//
// 사용 예:
//   auto key = MakeLightBakeKey(world, allocator, meshComponent);
//   if (key) { auto found = registry->FindInstance(key.Value(), 0); }
//
// 오류: World::MakeEntityRef의 오류(이 World의 Actor나 그 아래 객체가 아니면 InvalidArgument,
// StaleHandle, OutOfMemory).
ROCKS_STATICLIGHTINGWORLD_API Result<LightBakeKey>
MakeLightBakeKey(World& world, Allocator& scratch, ObjectHandle component) noexcept;

} // namespace rocks
