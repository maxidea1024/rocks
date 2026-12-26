#pragma once

#include <AnimationGraph/AnimationPlaybackRecord.h>
#include <AnimationGraph/AnimationSyncRecord.h>
#include <AnimationGraph/AnimationSyncWarning.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <AnimationRuntime/Blend/AnimationBlendPositionMove.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

struct AnimationBlendData;
struct AnimationBlendSamplePlayback;
struct AnimationClipData;
struct AnimationGraphData;

// 진행하는 재생 하나를 클립과 블렌드의 구분 없이 다룬다(Docs/Design/AnimationGraph 18.3절). Begin을
// 부르고, 이끌거나 따르거나 혼자 가는 함수 하나로 끝낸다.
//
// 블렌드는 대표 표본의 클립으로 마커를 맞추고, 재생 위치로 비율을 맞춘다. 진행하는 동안만 쓴다.
class AnimationSyncPlayer {
public:
    AnimationSyncPlayer(const AnimationPlaybackRecord& playback, double deltaSeconds) noexcept;

    void Begin() noexcept;

    bool HasEnded() const noexcept {
        return ended_;
    }

    AnimationSyncRecord& Record() const noexcept;

    // 노드의 가중 가운데 이 재생의 몫이다.
    float Share() const noexcept;
    bool IsSample() const noexcept;
    bool Loops() const noexcept;

    // 편집기가 옮긴 재생인지다.
    bool IsMoved() const noexcept;

    // 시간이 갈 수 있는지다. 길이가 0이면 아니다. Begin 뒤다. 아래도 같다.
    bool CanMove() const noexcept;

    // 마커를 대표하는 클립이다. 마커가 없으면 nullptr이다.
    const AnimationClipData* MarkerClip() const noexcept {
        const SharedPtr<const AnimationClipData>* const clip = SharedMarkerClip();
        return clip != nullptr ? clip->Get() : nullptr;
    }

    // 같은 클립을 쥐고 있는 자료의 포인터다.
    const SharedPtr<const AnimationClipData>* SharedMarkerClip() const noexcept;

    // 그 클립의 번호다. MarkerClip이 있을 때만 부른다.
    AnimationSyncClip MarkerClipIndex() const noexcept;

    // 출발할 자리다. Seconds는 대표 클립의 시간이고 MarkerClip이 있을 때만 부른다.
    double Seconds() const noexcept;
    // 클립이면 시간 ÷ 길이, 블렌드면 재생 위치다.
    double Ratio() const noexcept;
    // 비율에 놓인 대표 클립의 시간이다. 블렌드면 MarkerClip이 있을 때만 부른다.
    double SecondsAt(double ratio) const noexcept;

    // 스스로 간다. 표본은 인자와 관계없이 정해진 구간을 간다.
    void EndAlone() noexcept;
    // 대표 클립의 seconds에서 스스로 간다. MarkerClip이 있어야 한다.
    void EndFrom(double seconds) noexcept;
    // 비율에서 스스로 간다.
    void EndFromRatio(double ratio) noexcept;
    // 대표 클립이 travel을 간다. MarkerClip이 있어야 한다.
    void EndWith(const ClipTravel& travel) noexcept;
    // 비율이 move만큼 간다.
    void EndWithRatio(const AnimationBlendPositionMove& move) noexcept;

    // 끝낸 뒤의 결과다. Travel은 MarkerClip이 있을 때만 부른다.
    ClipTravel Travel() const noexcept;
    AnimationBlendPositionMove Move() const noexcept;

private:
    const AnimationBlendSamplePlayback& SamplePlayback(uint32 sample) const noexcept;
    // 블렌드의 표본이 클립 시간 seconds에 있을 때의 재생 위치다.
    double PositionOf(uint32 sample, double seconds) const noexcept;
    void EndClip(const ClipTravel& travel, bool follows) noexcept;

    AnimationClipPlayback* clip_ = nullptr;
    AnimationBlendPlayback* blend_ = nullptr;
    const AnimationGraphUnit* unit_ = nullptr;
    const AnimationGraphData* data_ = nullptr;
    // blend_가 있을 때만 있다.
    const AnimationBlendData* blendData_ = nullptr;
    // 재생하는 클립이다. clip_이 있을 때 Begin이 채운다.
    const AnimationClipData* clipData_ = nullptr;
    double deltaSeconds_ = 0.0;
    // 블렌드에서 마커를 대표하는 표본이다.
    uint32 leading_ = NoAnimationBlendSample;
    // 블렌드가 이번 진행에서 출발한 재생 위치다.
    double from_ = 0.0;
    bool ended_ = false;
};

} // namespace rocks
