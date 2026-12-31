#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

struct ValleyDecal;

// 한 종류의 데칼을 World에 놓는다(Docs/Design/SkyCarrierGlideJourney.ko.md "데칼"). material은
// DeferredDecal 영역의 재질이고 decals의 색과 진하기를 읽는다. 작은 것은 멀어지면 옅어지며
// 사라진다. 게임 스레드 전용이다. 오류: 스폰과 설정의 오류.
//
//     (void)SpawnValleyDecals(world, puddle, kind.places.View());
rocks::Result<void> SpawnValleyDecals(rocks::World& world, rocks::AssetId material,
                                      rocks::Span<const ValleyDecal> decals) noexcept;

} // namespace sandbox
