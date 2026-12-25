#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <Core/Assert.h>

namespace rocks {

Result<void> AnimationBlendPlayback::Create(const AnimationGraphBinding& binding,
                                            uint32 blend) noexcept {
    ROCKS_ASSERT(blend < binding.Data().blends.Size());
    const AnimationBlendData& data = *binding.Data().blends[blend];
    if (auto ready = player_.Initialize(data); !ready) {
        return ready;
    }

    blend_ = blend;
    started_ = false;
    return scratch_.Prepare(data, binding.Bones());
}

void AnimationBlendPlayback::Reset() noexcept {
    player_.Reset();
    started_ = false;
    sync_ = AnimationSyncRecord();
}

void AnimationBlendPlayback::Request(const AnimationBlendPlayStep& step) noexcept {
    input_ = step.input;
    position_ = step.start;
    rate_ = step.rate;
    loop_ = step.loop;
    sample_ = false;
    sync_.settings = step.sync;
}

void AnimationBlendPlayback::Request(const AnimationBlendSampleStep& step,
                                     bool restarted) noexcept {
    input_ = step.input;
    position_ = step.position;
    loop_ = step.loop;
    passes_ = step.advance && !restarted;
    sample_ = true;
    sync_.settings = step.sync;
}

void AnimationBlendPlayback::BeginAdvance(const AnimationBlendData& data,
                                          double deltaSeconds) noexcept {
    AnimationBlendStep step;
    step.input = Vec2d(input_.x, input_.y);
    step.deltaSeconds = deltaSeconds;
    step.loop = loop_;
    const bool starts = !started_;
    started_ = true;
    if (starts) {
        sync_.Leave();
    }

    if (sample_) {
        player_.AdvanceTo(data, step, position_, passes_ && !starts);
        return;
    }

    step.playRate = rate_;
    if (starts) {
        const bool fromEnd = position_ == 0.0f && rate_ < 0.0f;
        player_.SetPosition(data, fromEnd ? 1.0 : position_);
    }

    player_.BeginAdvance(data, step);
    ownSpeed_ = player_.OwnPositionSpeed(data);
}

AnimationRemainingTime AnimationBlendPlayback::RemainingTime() const noexcept {
    // 표본의 위치는 게임이 정하므로 끝이 없다.
    if (sample_) {
        return AnimationRemainingTime();
    }

    // 길이가 0이면 이미 끝에 있다.
    if (!player_.HasMovingSample()) {
        return AnimationRemainingTime{0.0, 0.0f, false};
    }

    // AnimationClipPlayback::RemainingTime과 같다.
    const double position = player_.Position();
    const bool isDone =
        !loop_ && player_.PositionSpeed() == 0.0 && (position <= 0.0 || position >= 1.0);
    return AnimationRemainingTime::At(position, isDone ? ownSpeed_ : player_.PositionSpeed(),
                                      player_.PositionLoops());
}

} // namespace rocks
