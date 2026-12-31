#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Splines/TerrainSplineSegmentMeshes.h>
#include <Terrain/Splines/TerrainSplineShared.h>

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace sandbox {

struct ValleyRoadStrip;

// 골짜기의 길을 따라 놓는 메시다(Docs/Design/SkyCarrierGlideJourney.ko.md "길의 메시"). 바큇자국과
// 자갈이 있는 띠는 땅의 칠 위에 얹히고, 물가의 나무 울타리는 길섶에 선다. meshes는 메시의 AssetId를
// ValleyStripMesh의 차례로 ValleyStripMeshCount개 담은 것이다. 모두 게임 스레드 전용이다.

// 길의 구간이 놓을 띠의 설정이다: 배율 1로, 땅보다 조금 높게, 그림자와 충돌 없이 놓는다.
// 오류: 할당 실패.
rocks::Result<rocks::TerrainSplineShared<rocks::TerrainSplineSegmentMeshes>>
ValleyRoadMeshes(rocks::Span<const rocks::AssetId> meshes) noexcept;

// 울타리의 구간이 놓을 조각들의 설정이다: 자리마다 두 조각 가운데 하나를 고르고, 그림자가 진다.
// 오류: 할당 실패.
rocks::Result<rocks::TerrainSplineShared<rocks::TerrainSplineSegmentMeshes>>
ValleyFenceMeshes(rocks::Span<const rocks::AssetId> meshes) noexcept;

// 지형의 스플라인에 맞춰 메시를 놓고, 놓인 것을 out에 담는다. least는 메시를 놓아야 하는 구간의
// 수다. 메시의 상자는 packages에서 잰다.
//
// 오류: 호스트 프로파일을 읽지 못함, 스플라인 갱신의 오류. 읽지 못한 메시나 meshes에 없는 메시가
// 있거나 놓인 것이 least보다 적으면 InvalidArgument다. 까닭은 Error로 남긴다.
rocks::Result<void> PlaceValleyRoadStrips(rocks::World& world, const rocks::Guid& terrainGuid,
                                          rocks::EditorPackageSet& packages,
                                          rocks::Span<const rocks::AssetId> meshes,
                                          rocks::uint32 least,
                                          rocks::Array<ValleyRoadStrip>& out) noexcept;

// PlaceValleyRoadStrips가 담은 것을 스플라인 없이 다시 놓는다. 스플라인이 없는 게임 World(화면으로
// 볼 때)에서 쓴다. 오류: 스폰과 설정의 오류.
rocks::Result<void> SpawnValleyRoadStrips(rocks::World& world,
                                          rocks::Span<const rocks::AssetId> meshes,
                                          rocks::Span<const ValleyRoadStrip> strips) noexcept;

} // namespace sandbox
