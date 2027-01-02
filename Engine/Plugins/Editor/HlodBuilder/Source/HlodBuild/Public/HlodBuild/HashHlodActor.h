#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class HlodAssetHashes;
class World;

// 대신의 내용 해시다(Docs/Design/Hlod 3.5절 "content"). Component마다 모든 값과, 그것이 쓰는 에셋의
// 내용 해시로 만든다. 위 단계의 key가 쓴다. 새로 구운 것과 앞 HLOD 레벨에서 읽은 것의 값이 같도록
// 늘 World에 있는 Actor에서 구한다. Actor의 이름과 entity는 들지 않는다.
//
// 쓰는 에셋은 저장돼 있어야 한다. 게임 스레드에서 부른다. 오류: actor가 이 World의 것이 아님,
// Component가 이 Actor 밖의 객체를 가리킴 InvalidArgument, HlodAssetHashes의 오류(에셋이 없으면
// NotFound), 할당 실패.
//
// 사용 예:
//   auto actor = MakeHlodActor(allocator, world, request);
//   auto content = actor ? HashHlodActor(allocator, world, actor.Value(), hashes)
//                        : Result<ContentHash>::Failure(actor.Error());
ROCKS_HLODBUILD_API Result<ContentHash> HashHlodActor(Allocator& allocator, World& world,
                                                      ObjectHandle actor,
                                                      HlodAssetHashes& hashes) noexcept;

} // namespace rocks
