#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavTileChunk.h>
#include <Object/AssetId.h>
#include <WorldStreamingEditor/StreamingRegion.h>

namespace rocks::level_detail {

// 스트리밍 레벨의 navigation 데이터를 셀에 나눈다(Docs/Design/Navigation 8.4절). 레벨 쿠킹과
// Tryout이 함께 쓰므로 Tryout 셀의 tile이 쿠킹한 셀과 같다.
//
// 순서: SetSource → BuildRegions(셀 나누기가 부른다) → 셀을 정한 뒤 MainData·CellData.
class LevelNavigationSplit {
public:
    explicit LevelNavigationSplit(Allocator& allocator) noexcept : regions_(allocator) {
    }

    // 레벨이 저장한 navigation 데이터(푼 byte)다. 빌린 것이고 이 객체를 다 쓸 때까지 산다. 비면
    // 나눌 것이 없다.
    void SetSource(Span<const uint8> bytes) noexcept;

    // 데이터를 chunkSize(cm) 칸으로 묶어 공간 자료를 만든다. 데이터를 열거나 묶지 못하면 Warning을
    // 남기고 데이터를 버린다(navmesh 때문에 레벨을 막지 않는다). 오류: 할당 실패.
    Result<void> BuildRegions(AssetId level, double chunkSize) noexcept;

    // 묶음마다의 자리다. 셀 나누기의 입력에서 다른 공간 자료보다 앞에 온다.
    Span<const StreamingRegion> Regions() const noexcept {
        return regions_.View();
    }

    // 원본 데이터다. 버렸으면 비어 있다.
    Span<const uint8> Source() const noexcept {
        return source_;
    }

    // 셀에 나눴는지다. 거짓이면 Source를 그대로 싣는다(tile이 하나도 없는 데이터 포함).
    bool IsSplit() const noexcept {
        return !chunks_.IsEmpty();
    }

    // 주 Level의 데이터다. 오류: 나누지 않음 InvalidArgument, WriteNavMainData의 오류.
    Result<Array<uint8>> MainData() const noexcept;

    // 셀 하나의 데이터다. regions는 그 셀에 든 Regions의 번호다(다른 기능의 공간 자료는 없다 —
    // LevelStreamingSplitState::NavigationRegions). 비면 빈 byte다. 오류: WriteNavCellData의 오류.
    Result<Array<uint8>> CellData(Span<const uint32> regions) const noexcept;

private:
    Span<const uint8> source_;
    // source_를 가리킨다.
    NavLevelData data_;
    Array<NavTileChunk> chunks_{NavigationAllocator()};
    Array<StreamingRegion> regions_;
};

} // namespace rocks::level_detail
