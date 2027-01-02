#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <Navigation/NavSettingsFingerprint.h>

#include "LevelCookParts.h"
#include "LevelMapNavigation.h"
#include "LevelStreamingSplit.h"

namespace rocks::level_detail {

// 레벨 하나의 navigation 데이터 쿠킹이다(Docs/Design/Navigation 5.6·8.4절). 다시 짓지 않고 저장한
// tile을 옮긴다. 쿠킹 패키지를 다 쓸 때까지 산다(bulk가 byte를 빌린다).
class LevelNavigationCook {
public:
    explicit LevelNavigationCook(CookContext& context) noexcept
        : context_(context), bytes_(*context.allocator), kept_(*context.allocator) {
    }

    // 에디터 데이터를 읽어 푼다. expected(프로젝트 agent 지문)가 있으면 실행 때 버려질 데이터를
    // 알린다. 읽지 못하면 Warning을 남기고 데이터 없이 이어 간다. 오류(진단은 context): 할당 실패.
    Result<void> Read(const LevelCookBody& stored,
                      const Array<NavAgentFingerprint>* expected) noexcept;

    // 레벨보다 낡은 것으로 적힌 데이터를 알린다(LevelAsset::navigationOutdated — 15.6절). 게임의
    // navmesh가 레벨과 다르다. 지은 적이 없는 레벨도 그렇게 적힌다. 오류: 할당 실패.
    Result<void> WarnOutdated() noexcept;

    // 맵이 켠 프로젝트 agent 가운데 읽은 데이터에 없는 것을 알린다(12.8절 — 게임에서 그 agent의
    // navmesh가 없다). 데이터가 없거나 걷는 영역이 없으면 알리지 않는다. 오류: 할당 실패.
    Result<void> WarnMissing(const LevelMapNavigation& map,
                             Span<const NavAgentFingerprint> expected) noexcept;

    // 실행 중 modifier를 따르는 맵인데 데이터에 tile 표면이 없으면 알린다(14.5절 — 그 tile은 실행
    // 중 바뀌지 않는다). 맵이 쓰지 않는 agent는 보지 않는다. 오류: 할당 실패.
    Result<void> WarnSurfaceless(const LevelMapNavigation& map) noexcept;

    // 읽은 데이터다. 비면 레벨에 데이터가 없다.
    Span<const uint8> Bytes() const noexcept {
        return bytes_.View();
    }

    // 데이터를 bulk에 둔다. 셀에 나눴으면 주 데이터를 main에, 셀 몫을 cells에 적는다. 나누지
    // 않았으면 그대로 main에 적는다. state는 셀을 나눈 뒤의 것이고 cells와 셀 번호가 같다.
    //
    // 오류(진단은 context): 할당 실패, 나눈 데이터의 쓰기·압축·bulk 오류. 나누지 않은 데이터의
    // 압축·bulk 오류는 Warning이고 데이터 없이 쿠킹한다.
    Result<void> Place(const LevelStreamingSplitState& state, bool packBulk,
                       CookChainedBulkSource& bulk, LevelCookBody& main,
                       Array<StreamingCellRecord>& cells) noexcept;

private:
    Result<void> WarnUnusable(Span<const NavAgentFingerprint> expected) noexcept;
    void WarnDropped(ErrorCode error) const noexcept;
    Result<LevelCookBody> PlaceKept(Array<uint8>&& bytes, bool packBulk,
                                    CookChainedBulkSource& bulk) noexcept;
    Result<void> PlaceSplit(const LevelStreamingSplitState& state, bool packBulk,
                            CookChainedBulkSource& bulk, LevelCookBody& main,
                            Array<StreamingCellRecord>& cells) noexcept;

    CookContext& context_;
    Array<uint8> bytes_;
    // bulk가 빌린 byte다.
    Array<Array<uint8>> kept_;
};

} // namespace rocks::level_detail
