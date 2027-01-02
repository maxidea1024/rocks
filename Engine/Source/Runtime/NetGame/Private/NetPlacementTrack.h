#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <NetBase/NetTick.h>
#include <NetGame/NetTransform.h>
#include <NetPrediction/NetViewClock.h>

namespace rocks::net {

// 받은 배치가 무엇에 어떻게 붙었는지다. 다르면 두 자리를 이을 수 없다.
struct NetPlaceLink {
    NetPlacementMode mode = NetPlacementMode::None;
    NetPlacementTarget target = NetPlacementTarget::Root;
    uint16 declared = 0;
    bool welded = false;
    uint8 absolute = 0;
    ObjectHandle parent{};
    ObjectHandle part{};
    Name socket{};

    static NetPlaceLink Of(const NetPlacement& placement) noexcept;
    friend bool operator==(const NetPlaceLink&, const NetPlaceLink&) noexcept = default;
};

// 받은 자리 하나다.
struct NetPlaceSample {
    NetTick tick;
    Transform transform;
    Vec3d velocity{}; // 월드의 속도다(cm/s)
    NetPlaceLink link;
    uint8 teleports = 0;
    // 앞 표본에서 이 tick까지 잇는 길이다. 그보다 앞에서는 앞 표본에 머문다.
    double span = 0.0;
    // 앞 표본과 잇지 않고 tick에서 바로 놓는다.
    bool jumps = false;
    // 앞 표본에서 어림한 빠르기다(cm/s). 속도를 보내지 않고 옮기는 것에 쓴다.
    double speed = 0.0;

    // 받은 내용이 같은지다. tick과 어림한 것은 보지 않는다.
    bool HasSameContent(const NetPlaceSample& other) const noexcept;
};

// 지금 그릴 자리다.
struct NetShownPlace {
    Transform transform;
    Vec3d velocity{};
    // 앞의 것에서 이어지지 않는다. 물리 body가 사이를 쓸고 가지 않게 한다.
    bool jumps = false;
};

struct NetTrackSettings {
    double stepSeconds = 1.0 / 60.0;
    double sendTicks = 1.0;
    double extrapolateSeconds = 0.1;
    // 남은 차이가 이만큼마다 반으로 준다. 0이면 바로 놓는다.
    uint32 halfLifeMs = 50;
};

// 이쪽이 조종하지 않는 객체 하나의 받은 자리들과, 보는 시각에 그릴 자리다(Docs/Design/
// GameNetworking 9.25절). World를 모른다.
//
// 사용 예:
//   NetPlacementTrack track(allocator, here, view);   // 지금 놓인 자리에서 시작한다
//   track.Add(sample, settings);                      // 받을 때마다
//   track.Advance(view, settings);                    // frame마다. 보는 시각이 지난 표본으로
//   넘어간다 if (track.Base().link == ...) { ... track.Show(elapsed, settings) ... }
class NetPlacementTrack {
public:
    static constexpr usize MaxSamples = 32;
    static_assert(MaxSamples > NetViewClock::MaxDelaySends);

    // 이 거리(cm)와, 지금의 속도로 이 시간(s) 동안 가는 거리를 더한 것보다 멀면 이어진 이동으로
    // 보지 않는다(6.32절).
    static constexpr double JumpDistance = 200.0;
    static constexpr double JumpSeconds = 0.25;
    // 멈췄다가 다시 움직인 것을 느린 이동으로 어림하지 않게 한다.
    static constexpr double MaxSampleSeconds = 0.1;

    NetPlacementTrack(Allocator& allocator, const NetPlaceSample& here,
                      const NetViewTime& now) noexcept;

    // 가장 새 표본보다 낡지 않은 것을 넣는다. tick이 같으면 그것을 바꾼다. 꽉 찼으면 가장 낡은
    // 것에서 바로 넘어간다. 오류: OutOfMemory(바뀌지 않는다).
    Result<void> Add(const NetPlaceSample& sample, const NetTrackSettings& settings) noexcept;
    void Advance(const NetViewTime& now, const NetTrackSettings& settings) noexcept;

    // 지금 지나고 있는 표본이다. 그릴 자리는 여기에서 다음 것으로 간다.
    const NetPlaceSample& Base() const noexcept {
        return base_;
    }

    const NetPlaceSample& Newest() const noexcept {
        return next_.IsEmpty() ? base_ : next_.Last();
    }

    // 받은 자리로 새로 놓았다. 남은 차이를 버린다.
    void Restart() noexcept;
    // 지금 이 자리에 있다. 여기에서 이어 간다. 만든 바로 뒤에 부른다.
    void ResumeFrom(const Transform& here, const NetTrackSettings& settings) noexcept;

    // 마지막 Advance의 시각에 그릴 자리다. elapsedSeconds는 앞의 Show부터 지난 실제 시간이다.
    NetShownPlace Show(double elapsedSeconds, const NetTrackSettings& settings) noexcept;

    // 가장 새 표본에 닿았고 더 바뀔 것이 없다. Show 뒤에 본다.
    bool IsSettled() const noexcept;

private:
    // 표본만으로 정한 자리다.
    Transform PlaceAt(const NetViewTime& at, const NetTrackSettings& settings) const noexcept;
    // 지금부터 다음 표본까지 이어도 되는지다.
    bool CanBlend() const noexcept;
    double BlendAt(const NetViewTime& at) const noexcept;
    // last에서 to까지 이어진 이동으로 볼 수 있는지다.
    static bool IsContinuous(const NetPlaceSample& last, const NetPlaceSample& to) noexcept;
    void PopFront() noexcept;
    void PassUntil(const NetViewTime& now) noexcept;
    // 그리던 자리가 before였는데 이제 after다. 그 차이를 남긴다.
    void KeepDifference(const Transform& before, const Transform& after,
                        const NetTrackSettings& settings) noexcept;

    NetPlaceSample base_;
    Array<NetPlaceSample> next_; // 오래된 것부터다
    NetViewTime now_;
    Vec3d offset_{};
    Quatd turn_ = Quatd::Identity();
    // 속도가 있어도 Base의 자리에 있다. 이어 갔지만 새것이 오지 않았거나, 줄이 없던 동안이다.
    bool isStuck_ = false;
    bool jumps_ = false; // 다음에 그리는 것은 앞의 것과 이어지지 않는다
};

} // namespace rocks::net
