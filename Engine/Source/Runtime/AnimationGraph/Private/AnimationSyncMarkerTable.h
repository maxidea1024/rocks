#pragma once

#include <Animation/AnimationClip.h>
#include <AnimationRuntime/SyncMarkerCoordinate.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

struct AnimationClipData;
struct AnimationSyncGroup;
struct ClipTravel;

// 동기 그룹 하나가 이번 진행에서 쓰는 마커의 시간 목록이다(Docs/Design/AnimationGraph 18.4절).
// 클립마다 공통 이름의 마커만 남긴다. 그룹마다 비우고 다시 쓴다.
//
// 사용 예:
//   table.Begin(leaderClip);
//   table.KeepCommon(followerClip);
//   if (table.HasCommon()) {
//       auto leader = table.Add(leaderClip);              // 처음 더한 것이 순서의 기준이다
//       auto follower = table.Add(followerClip);          // follower.matches면 같은 순서다
//   }
class AnimationSyncMarkerTable {
public:
    // 클립 하나의 목록이다.
    struct Track {
        uint32 first = 0;
        uint32 count = 0;
        // 첫 마커가 있는 기준 순서의 자리다. 마커 좌표에 더하면 그룹 안에서 견줄 수 있다.
        double phase = 0.0;
        double playLength = 0.0;
        // 기준과 순서가 맞는지다. 거짓이면 마커로 맞추지 못한다.
        bool matches = false;
    };

    explicit AnimationSyncMarkerTable(Allocator& allocator) noexcept
        : common_(allocator), names_(allocator), seconds_(allocator) {
    }

    // 비우고 clip의 이름을 공통 이름으로 삼는다. 오류: 할당 실패.
    Result<void> Begin(const AnimationClipData& clip) noexcept;

    // 공통 이름에서 markers에 없는 것을 뺀다. 클립의 것이거나 컴포지션의 것이다.
    void KeepCommon(Span<const ClipSyncMarker> markers) noexcept;

    bool HasCommon() const noexcept {
        return !common_.IsEmpty();
    }

    // 공통 이름의 수다.
    usize CommonCount() const noexcept {
        return common_.Size();
    }

    // clip이 travel을 지난 뒤의 지점과 지난 마커를 group에 적는다. 겹친 마커를 빼지 않은 클립의
    // 마커로 본다. 계약(ROCKS_ASSERT): clip의 길이가 0보다 크다. group.passed에 CommonCount개의
    // 자리가 있다.
    void Locate(const AnimationClipData& clip, const ClipTravel& travel, bool loop,
                AnimationSyncGroup& group) const noexcept;

    // clip의 목록을 더한다. 오류: 할당 실패. 계약(ROCKS_ASSERT): 공통 이름이 있다. 처음 더하는
    // 클립에는 공통 이름의 마커가 있다.
    Result<Track> Add(const AnimationClipData& clip) noexcept;

    // 반복하지 않는 markers에서 time초의 앞뒤를 포함하고 기준과 순서가 맞는 부분을 더한다. 그런
    // 부분이 없으면 matches가 거짓이다. 부분의 playLength는 마지막 마커의 시간이다. 오류: 할당
    // 실패. 계약(ROCKS_ASSERT): Add로 기준을 정한 뒤다.
    Result<Track> AddRun(Span<const ClipSyncMarker> markers, double time) noexcept;

    // 다음 Add나 AddRun까지 유효하다.
    SyncMarkerTimes Times(const Track& track, bool loop) const noexcept;

    // 기준 순서의 길이다.
    uint32 Period() const noexcept {
        return period_;
    }

private:
    Array<Name> common_;
    // 클립마다 이어져 있다. 두 배열의 순서가 같다.
    Array<Name> names_;
    Array<double> seconds_;
    uint32 period_ = 0;
};

} // namespace rocks
