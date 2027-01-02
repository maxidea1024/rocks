#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <HlodBuild/HlodActorRequest.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 굽기의 결과로 편집 World에 HlodActor 하나를 만든다(Docs/Design/Hlod 3.6절). 메시마다 Component
// 하나를 root에 붙인다. Actor는 게임에서 숨긴 채 저장되고 HLOD 런타임이 보인다. 충돌, navigation,
// overlap은 모두 끈다. 같은 요청이면 이름과 차례까지 같다.
//
// 게임 스레드에서 부른다. 오류(Error 로그, 만든 Actor는 파괴를 요청한다): 살아 있는 Actor가 쓰는
// entity AlreadyExists, 설정 record가 지금 클래스의 것이 아님(엔진을 고친 뒤 옛 결과를 읽음 —
// 다시 굽는다) TypeMismatch나 Unsupported, World와 Component의 오류.
//
// 사용 예:
//   HlodActorRequest request;
//   request.entity = HlodActorEntityId(result.layer, result.sourceCell);
//   request.components = result.components.View();
//   auto actor = MakeHlodActor(allocator, world, request);
//   if (actor) { /* World::Settle 뒤 SaveLevel */ }
ROCKS_HLODBUILD_API Result<ObjectHandle> MakeHlodActor(Allocator& allocator, World& world,
                                                       const HlodActorRequest& request) noexcept;

} // namespace rocks
