#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

struct ValleyLand;
struct ValleyRoads;

// 골짜기의 길을 지형 스플라인으로 놓는다(Docs/Design/SkyCarrierGlideJourney.ko.md "길"). 지형에
// spline edit layer를 만들고, 조절점과 구간을 더하고, 땅을 깎고 칠한 결과를 그 layer에 쓴다. 병합은
// 부르는 쪽이 한다(ProcessShowcaseTerrain). 스플라인은 레벨에 남아 에디터에서 고칠 수 있다.
//
// track은 길이 칠하는 층의 이름이다. 지형의 칠 층 목록에 layer info와 함께 있어야 한다. meshes는
// 길을 따라 놓을 메시다(ValleyRoadStrips.h). 놓는 것은 부르는 쪽이 한다(PlaceValleyRoadStrips).
// 울타리의 구간은 땅을 바꾸지 않는다.
//
// 사용 예:
//   if (auto made = SpawnValleyRoads(world, terrain, guid, roads, track, meshes); !made) { return
//   made; } if (auto merged = ProcessShowcaseTerrain(world, guid, packages); !merged) { return
//   merged; }
//
// 오류: 지형 편집의 오류, 할당 실패. 칠하지 못한 층이 있거나 바뀐 땅이 없으면 InvalidArgument다.
// 까닭은 Error로 남긴다. 게임 스레드 전용이다.
rocks::Result<void> SpawnValleyRoads(rocks::World& world, rocks::ObjectHandle terrain,
                                     const rocks::Guid& terrainGuid, const ValleyRoads& roads,
                                     const rocks::Name& track,
                                     rocks::Span<const rocks::AssetId> meshes) noexcept;

// 병합한 땅이 길과 맞는지 잰다: 길의 메시를 놓는 구간의 조절점마다 땅의 높이가 길의 높이와 같고
// 길의 칠이 거의 다 덮였는가다. 가장 나쁜 자리를 로그로 남긴다. 오류: 하나라도 어긋나면
// InvalidArgument.
rocks::Result<void> CheckValleyRoads(const ValleyLand& ground, const ValleyRoads& roads) noexcept;

} // namespace sandbox
