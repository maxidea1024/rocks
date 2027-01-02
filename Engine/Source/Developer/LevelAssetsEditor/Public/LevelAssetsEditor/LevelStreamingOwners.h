#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/WorldLayerType.h>
#include <LevelAssetsEditor/LevelStreamingCell.h>
#include <LevelAssetsEditor/LevelStreamingRowSource.h>
#include <World/World.h>

namespace rocks {

class EditorPackageSet;

// 스트리밍 셀에 드는 Actor와 배치의 셀 번호다. 셀 번호는 LevelAsset::streamingCells의 자리와 같다.
// 셀에 들지 않는 것(주 본문에 남는 것)은 표에 없다. Actor와 배치의 Guid는 겹칠 수 있어 표가 따로다.
struct LevelStreamingOwners {
    explicit LevelStreamingOwners(Allocator& allocator) noexcept
        : actors(allocator), placements(allocator), cells(allocator), layerTypes(allocator) {
    }

    // World 안 Entity Guid다(World::GetEntityId).
    HashMap<Guid, uint32> actors;
    // 배치의 인스턴스 Guid다. 레벨 인스턴스로 편입한 Level의 배치는 그 레벨 인스턴스 Guid로 감싼
    // 값이다(DeriveGuid(World::LevelInstanceEntityDomain, levelInstanceGuid, instance)).
    HashMap<Guid, uint32> placements;
    // 셀 번호 순의 셀이다. 구운 볼륨 라이트맵만 든 셀은 여기에 없어서 번호가 쿠킹과 어긋날 수 있다.
    // 쿠킹한 셀과 견줄 때는 id를 쓴다.
    Array<LevelStreamingCell> cells;
    // 맵 층(WorldStreamingSettings::layers) 번호마다의 종류다.
    Array<WorldLayerType> layerTypes;
};

// level(편집 World의 주 Level)을 지금 상태로 쿠킹하면 나올 셀을 out에 담는다. 라이트맵 굽기가
// 셀마다 atlas를 나눌 때(Docs/Design/Ignis 14.17.3절)와 HLOD 굽기가 셀마다 소스를 모을 때
// (Docs/Design/Hlod 3.2절) 쓴다. 스트리밍을 켜지 않았거나 저장한 적이
// 없는 레벨이면 비우고 성공한다. 이때는 본문을 뜨지 않아 거의 공짜다. 켠 레벨은 Tryout처럼 본문을
// 한 번 뜬다. 안쪽 레벨(Embedded 레벨 인스턴스)은 마지막으로 저장한 상태를 쓴다. source는 Actor의
// bounds가 든 스트리밍 행을 어디서 얻는지다. 쿠킹과 같은 셀이 필요하면 SavedLevel을 준다.
//
// 편집 World의 소유 스레드에서, 안전 지점에 부른다. 미룬 일을 먼저 정리한다(SyncLevelsForTryout).
//
// 오류: 편집 World가 아니거나 level이 주 Level이 아님 InvalidArgument, packages에 hook 표가 없음
// NotReady, SavedLevel인데 저장한 뒤 Actor나 배치를 더하거나 지움 CorruptData, 나머지는
// SyncLevelsForTryout·EncodeLevelForTryout·EncodeLevelStreamingForTryout과 같고, 쿠킹이 나누지 못할
// 레벨이면 쿠킹과 같은 오류다. 원인은 Error 로그로 남는다. 실패하면 out은 빈다.
//
// 예:
//   LevelStreamingOwners owners(allocator);
//   if (ListLevelStreamingOwners(allocator, world, world.MainLevel(), packages,
//                                LevelStreamingRowSource::World, owners)) {
//       const uint32* cell = owners.actors.Find(world.GetEntityId(actor));   // null이면 주 본문
//   }
ROCKS_LEVELASSETSEDITOR_API Result<void>
ListLevelStreamingOwners(Allocator& allocator, World& edit, ObjectHandle level,
                         EditorPackageSet& packages, LevelStreamingRowSource source,
                         LevelStreamingOwners& out) noexcept;

} // namespace rocks
