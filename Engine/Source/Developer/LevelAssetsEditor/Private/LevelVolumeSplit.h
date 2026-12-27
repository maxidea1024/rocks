#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <StaticLighting/Volume/VolumeLightmapBricks.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>
#include <WorldStreamingEditor/StreamingRegion.h>

namespace rocks::level_detail {

// 셀에 놓는 고운 벽돌 하나다.
struct LevelVolumeBrick {
    // 바탕 색인의 칸이다.
    IntVec3 cell;
    // 벽돌을 가진 볼륨 항목(LevelVolumeSplit::Entries의 번호)과, 그 항목의 atlas 안 번호다.
    uint32 entry = 0;
    uint32 number = 0;
};

// 스트리밍 레벨의 볼륨 라이트맵을 셀에 나눈다(Docs/Design/Ignis 14.17.7절). 가장 고운 벽돌 하나가
// 공간 자료 하나이고, 거친 벽돌과 색인은 주 몫에 남는다. 레벨에 굽는 레벨 인스턴스의 벽돌도 셀에
// 놓는다. 쿠킹한 게임에는 그 Level이 없어 주 몫에 두면 아무도 읽지 않는다.
//
// 벽돌의 자리만 정한다. byte는 LevelVolumeCook이 옮긴다.
//
// 순서: SetSource → BuildRegions(셀 나누기가 부른다) → 셀을 정한 뒤 나머지.
class LevelVolumeSplit {
public:
    explicit LevelVolumeSplit(Allocator& allocator) noexcept
        : coarse_(allocator), states_(allocator), bricks_(allocator), regions_(allocator) {
    }

    // 조명 자료의 볼륨 항목(levelInstance 순)과, 첫 항목의 색인 byte다. 모두 빌린 것이고 이 객체를
    // 다 쓸 때까지 산다. lighting은 손상을 알릴 때 가리킬 자료다. 부르지 않으면 나눌 것이 없다.
    void SetSource(AssetId lighting, Span<const VolumeLightmapEntry> entries,
                   Span<const uint8> baseIndirection) noexcept;

    // 바탕의 고운 벽돌과, embedded(레벨에 구운 레벨 인스턴스 — 순서는 상관없다)의 벽돌로 공간
    // 자료를 만든다. 바탕(빈 levelInstance의 항목)이 없거나 색인이나 벽돌이 없으면 나누지 않는다.
    // 격자가 바탕과 다른 인스턴스의 항목은 Warning을 남기고 버린다.
    //
    // 오류: 색인이 벽돌의 순서와 어긋남 CorruptData(Error 로그), 할당 실패.
    Result<void> BuildRegions(AssetId level, Span<const Guid> embedded) noexcept;

    AssetId Lighting() const noexcept {
        return lighting_;
    }

    // 셀에 나눴는지다. 거짓이면 Entries를 그대로 싣는다.
    bool IsSplit() const noexcept {
        return isSplit_;
    }

    Span<const VolumeLightmapEntry> Entries() const noexcept {
        return entries_;
    }

    // 나눈 바탕의 항목 번호다. levelInstance가 비어 늘 처음이다.
    static constexpr uint32 BaseEntry = 0;

    // 나눈 뒤 항목 entry가 주 몫에 그대로 남는지다. 바탕과 레벨에 구운 인스턴스의 것은 거짓이다.
    bool IsKept(usize entry) const noexcept {
        return !isSplit_ || states_[entry] == EntryState::Kept;
    }

    // 바탕의 거친 벽돌과 그 색인이다. fine은 비어 있다(Bricks로 옮겼다).
    const VolumeLightmapBricks& Coarse() const noexcept {
        return coarse_;
    }

    // 셀에 놓을 벽돌이다. 칸(z, y, x) 순이고 칸은 겹치지 않는다. 번호가 Regions의 번호다.
    Span<const LevelVolumeBrick> Bricks() const noexcept {
        return bricks_.View();
    }

    Span<const StreamingRegion> Regions() const noexcept {
        return regions_.View();
    }

private:
    enum class EntryState : uint8 {
        // 주 몫에 남는다.
        Kept,
        // 벽돌이 셀에 간다.
        Placed,
        // 바탕과 합칠 수 없어 버린다.
        Dropped,
    };

    void Clear() noexcept;
    Result<void> TakeEntries(AssetId level, Span<const Guid> embedded) noexcept;
    Result<void> AddBricks() noexcept;
    Result<void> MakeRegions() noexcept;

    AssetId lighting_;
    Span<const VolumeLightmapEntry> entries_;
    Span<const uint8> baseIndirection_;
    bool isSplit_ = false;
    VolumeLightmapBricks coarse_;
    // 항목마다의 처리다.
    Array<EntryState> states_;
    Array<LevelVolumeBrick> bricks_;
    Array<StreamingRegion> regions_;
};

} // namespace rocks::level_detail
