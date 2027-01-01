#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/HlodCellSource.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssets/WorldLayerType.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/Level.h>
#include <World/Streaming/StreamingGrid.h>
#include <WorldStreamingEditor/StreamingPartition.h>

#include "LevelMapNavigation.h"
#include "LevelNavigationSplit.h"
#include "LevelVolumeSplit.h"

// 스트리밍 레벨의 임시 본문을 셀로 나눈다(Docs/Design/WorldStreaming 3장). 레벨 쿠킹과 Tryout
// 복제(4.12절)가 함께 쓰므로 편집기에서 돌린 셀이 쿠킹한 셀과 같다.
namespace rocks::level_detail {

// 나누기가 부르는 쪽에서 얻는 것이다: 층의 종류와, 진단을 둘 자리.
class LevelStreamingSplitHost {
public:
    virtual ~LevelStreamingSplitHost() = default;

    // 맵 층 에셋의 종류다. 오류면 진단도 이미 두었다.
    virtual Result<WorldLayerType> ReadLayerType(AssetId layer) noexcept = 0;
    // 나누기가 실패한 원인을 두고 error로 실패한 결과를 돌려준다. 원인 로그는 나누기가 남겼다.
    virtual Result<void> Fail(AssetDiagnosticCode code, ErrorCode error,
                              AssetId related) noexcept = 0;
    // 경고 하나를 둔다. 로그는 나누기가 남겼다. 오류: 할당 실패.
    virtual Result<void> Warn(AssetDiagnosticCode code, AssetId related) noexcept = 0;
};

// 레벨 하나를 나누는 입력과 결과다.
struct LevelStreamingSplitState {
    explicit LevelStreamingSplitState(Allocator& stateAllocator) noexcept
        : allocator(stateAllocator), descriptors(allocator), mapNavigation(allocator),
          navigation(allocator), volumes(allocator), embeddedInstances(allocator),
          partition(allocator), actorCells(allocator), placementCells(allocator),
          blockingGrids(allocator), clientOnlyGrids(allocator), layerTypes(allocator),
          baseLayers(allocator), hlodGrids(allocator), hlodSources(allocator) {
    }

    Allocator& allocator;
    // 로그에 쓰는 레벨이다.
    AssetId level;
    // 배치 원소의 인스턴스 Guid를 읽는 hook 표다.
    const AssetTypeHookTable* hooks = nullptr;
    LevelStreamingSplitHost* host = nullptr;
    // LevelAsset::streaming과 streamingDescriptors의 사본이다(부르는 쪽이 채운다).
    bool enabled = false;
    Array<StreamingActorDescriptor> descriptors;
    // 본문의 WorldSettings에서 읽은 값이다. 스트리밍을 켜지 않은 레벨도 읽는다.
    LevelMapNavigation mapNavigation;
    // 레벨의 navigation 데이터다(부르는 쪽이 SetSource로 넣는다). 나누기가 묶음을 셀에 놓는다.
    LevelNavigationSplit navigation;
    // 레벨의 구운 볼륨 라이트맵이다(부르는 쪽이 SetSource로 넣는다). 나누기가 벽돌을 셀에 놓는다.
    LevelVolumeSplit volumes;
    // 셀을 나누기 전에 레벨에 합친 레벨 인스턴스다(World::GetLevelInstanceGuid의 값, 중첩 포함).
    Array<Guid> embeddedInstances;
    // 나눈 결과다. 셀 번호는 partition.cells의 자리다.
    StreamingPartition partition;
    // 셀로 간 Actor의 entity와 셀 번호다.
    HashMap<Guid, uint32> actorCells;
    // 셀로 간 배치의 행 값(entity)과 셀 번호다. actorCells와 Guid가 겹칠 수 있어 따로 둔다.
    HashMap<Guid, uint32> placementCells;
    // 격자 번호마다의 blockOnSlowStreaming·clientOnlyVisible이다.
    Array<bool> blockingGrids;
    Array<bool> clientOnlyGrids;
    // 맵 층 번호마다의 종류다.
    Array<WorldLayerType> layerTypes;
    // 맵 층 번호마다, 그 층의 Actor가 저장한 navmesh에 드는지다.
    Array<bool> baseLayers;
    // HLOD 셀의 격자다(AppendHlodCells). 격자 번호는 설정의 격자 뒤에 이어지고, blockingGrids와
    // clientOnlyGrids에도 값이 있다.
    Array<StreamingGrid> hlodGrids;
    // HLOD 셀마다의 소스다(entity 순). HLOD 셀은 partition.cells의 뒤쪽에 이 크기만큼 있다.
    Array<Array<HlodCellSource>> hlodSources;

    // 첫 HLOD 셀의 번호다. HLOD 셀이 없으면 셀 수다.
    usize FirstHlodCell() const noexcept {
        return partition.cells.Size() - hlodSources.Size();
    }

    // 셀 cell에 든 navigation 묶음의 번호다(navigation.Regions의 번호, 오름차순). 셀 나누기의 공간
    // 자료는 navigation 묶음 뒤에 볼륨의 벽돌이 이어진 것이다.
    Span<const uint32> NavigationRegions(usize cell) const noexcept;
    // 셀 cell에 든 벽돌의 공간 자료 번호다(오름차순). FirstVolumeRegion을 빼면 volumes.Bricks의
    // 번호다.
    Span<const uint32> VolumeRegions(usize cell) const noexcept;

    uint32 FirstVolumeRegion() const noexcept {
        return static_cast<uint32>(navigation.Regions().Size());
    }
};

// LevelRecodeCells::split이다(user = LevelStreamingSplitState*). level(Strip하고 배치를 고친 임시
// Registry의 Level)을 셀로 나눠 셀마다의 새 Level을 cells에 셀 번호 순으로 더한다. 스트리밍을 켜지
// 않은 레벨은 셀이 없다.
//
// 오류(진단은 host): 스트리밍 행이 본문과 다름 CorruptData(StreamingDescriptorsStale — 레벨을 다시
// 저장해야 한다), 묶음을 격자에 놓을 수 없음 InvalidArgument(StreamingCellTooLarge), 층 종류 읽기
// 오류, 객체 접근 오류, 할당 실패.
Result<void> SplitLevelForStreaming(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle level, Array<RootRef<Level>>& cells,
                                    void* user) noexcept;

// state의 스트리밍 행을 level의 본문과 대조만 한다(3.1절 2 — 나누기가 하는 대조와 같다). state는
// mapNavigation만 바뀐다. 오류(진단은 host): 행이 본문과 다름
// CorruptData(StreamingDescriptorsStale), 객체 접근 오류, 할당 실패.
Result<void> CheckStreamingRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle level, LevelStreamingSplitState& state) noexcept;

// 나눈 셀 cell의 이름과 자리를 record에 적는다. 본문과 에셋 목록은 부르는 쪽이 채운다. 오류: 할당
// 실패.
Result<void> DescribeStreamingCell(const LevelStreamingSplitState& state, usize cell,
                                   StreamingCellRecord& record) noexcept;

} // namespace rocks::level_detail
