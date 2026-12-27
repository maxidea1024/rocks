#pragma once

#include <AnimationTools/AnimationBlendDraftInput.h>
#include <AnimationTools/AnimationBlendSampleMove.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 초안이 한 축에 받는 눈금 수의 상한이다. 화면에 그릴 수 있는 선의 수이기도 하다. 격자 보간을 쓰는
// 블렌드는 AnimationBlendMaxGridDivisions를 따른다.
inline constexpr uint32 AnimationBlendDraftMaxDivisions = 1000;

// 블렌드의 축과 표본을 고치는 초안이다(Docs/Design/AnimationBlend 10.3절). 에셋에서 값을 떠 와서
// 고친다. 에셋은 건드리지 않는다. 쓰는 쪽이 결과를 한 트랜잭션으로 에셋에 쓴다.
//
// 사용 예:
//   AnimationBlendDraft draft(allocator);
//   if (auto read = draft.Read(input); !read) { return read; }
//   AnimationBlendSample sample;
//   sample.position = Vec2(300.0f, 0.0f);
//   auto added = draft.AddSample(sample, clip);
//   if (!added) { return Result<void>::Failure(added.Error()); }
//   if (auto done = draft.Finish(); !done) { return done; }
//   ... draft.Axes(), draft.Samples(), draft.Clips()를 에셋에 쓴다
//
// 표본의 번호는 지울 때만 바뀐다(뒤를 당긴다). 어느 함수든 실패하면 초안은 그대로다.
//
// 공통 오류: 없는 번호 InvalidArgument, 할당 실패. 함수의 설명에는 그 밖의 오류만 적는다.
// 스레드: 한 스레드에서만 쓴다. 어느 스레드든 된다.
class ROCKS_ANIMATIONTOOLS_API AnimationBlendDraft final {
public:
    explicit AnimationBlendDraft(Allocator& allocator) noexcept;

    // 고칠 값을 떠 온다. 앞의 내용은 버린다. 규칙을 어긴 에셋도 읽는다. 고치려고 여는 것이기
    // 때문이다. 범위 밖의 클립 번호는 모두 가장 큰 uint32로 바꾼다. 그대로 두면 나중에 더한 클립이
    // 그 번호를 받는다.
    Result<void> Read(const AnimationBlendDraftInput& input) noexcept;

    // ---- 표본(10.3.2절) ----

    // 표본을 끝에 더하고 번호를 돌려준다. value.clip은 보지 않는다. 자리를 정하는 규칙은
    // MoveSamples와 같다. 오류: 자리의 오류는 MoveSamples와 같다. 쓸 수 없는 클립, 배율, 한 장의
    // 시간 InvalidArgument, 다른 표본과 가산 종류가 다름 TypeMismatch, 표본이
    // AnimationBlendMaxSamples개 있음 CapacityExceeded.
    Result<uint32> AddSample(const AnimationBlendSample& value,
                             const AnimationBlendDraftClip& clip) noexcept;
    // 여럿을 한꺼번에 옮긴다. 자리가 범위를 넘으면 축을 눈금 한 칸씩 넓힌다. 감싸는 축이면 넓히지
    // 않고 범위 안의 같은 입력으로 바꾼다. 겹치는지는 모두 옮긴 뒤의 자리로 보므로 둘의 자리를
    // 맞바꿀 수 있다. 같은 번호가 둘이면 뒤의 것을 쓴다.
    //
    // 오류: 유한하지 않은 자리 InvalidArgument, 다른 표본과 같은 자리 AlreadyExists, 넓히면 눈금
    // 수가 상한을 넘음 CapacityExceeded, 범위를 쓸 수 없는 축이나 눈금이 0칸이라 넓힐 수 없는
    // 축이나 축의 수가 1이나 2가 아님 NotReady.
    Result<void> MoveSamples(Span<const AnimationBlendSampleMove> moves) noexcept;
    // 위치와 배율은 그대로 두고 클립만 바꾼다. 한 장의 시간이 새 클립을 넘으면 끝으로 자른다.
    // 오류: 쓸 수 없는 클립 InvalidArgument, 나머지 표본과 가산 종류가 다름 TypeMismatch.
    Result<void> ReplaceClip(uint32 sample, const AnimationBlendDraftClip& clip) noexcept;
    // 배율, 한 장, 분석에 드는지를 바꾼다. value의 clip과 position은 보지 않는다. 문제가 있는
    // 에셋을 한 칸씩 고칠 수 있게, 그대로 둔 칸은 보지 않는다. 한 장을 켤 때 남아 있던 시간이 클립
    // 밖이면 자른다. 오류: 쓸 수 없는 배율, 한 장인데 클립 밖의 시간, 유한하지 않은 시간
    // InvalidArgument.
    Result<void> SetSample(uint32 sample, const AnimationBlendSample& value) noexcept;
    // 표본을 지운다. 하나도 남지 않아도 된다.
    Result<void> RemoveSamples(Span<const uint32> samples) noexcept;

    // ---- 축(10.3.3절) ----

    // 축의 값을 모두 바꾼다. 눈금에 붙이는 축에서 min이나 max 하나만 바꾸면 눈금의 간격을 지키도록
    // 눈금 수와 바꾼 끝을 맞춘다. 표본은 옮기지 않으므로 범위 밖에 남거나 새로 겹친 것으로 세는
    // 표본이 생길 수 있다. 그대로 둔 칸은 보지 않는다. 오류: 유한하지 않거나 뒤집힌 범위, 0칸, 쓸
    // 수 없는 완화 값 InvalidArgument, 눈금 수의 상한을 넘음 CapacityExceeded.
    Result<void> SetAxis(uint32 axis, const AnimationBlendAxis& value) noexcept;

    // ---- 마무리와 결과 ----

    // 에셋에 쓸 값으로 만든다: 범위 안의 표본을 눈금에 붙이고, 쓰지 않는 클립을 빼고 번호를 맞춘다.
    // 표본의 순서는 바꾸지 않는다. 두 번 불러도 결과가 같다.
    Result<void> Finish() noexcept;

    Span<const AnimationBlendAxis> Axes() const noexcept {
        return state_.axes.View();
    }

    Span<const AnimationBlendSample> Samples() const noexcept {
        return state_.samples.View();
    }

    // Finish 전에는 쓰지 않는 클립도 들어 있다.
    Span<const AnimationBlendDraftClip> Clips() const noexcept {
        return state_.clips.View();
    }

private:
    struct State {
        explicit State(Allocator& allocator) noexcept;

        Result<void> CopyFrom(const State& other) noexcept;

        Array<AnimationBlendAxis> axes;
        Array<AnimationBlendSample> samples;
        Array<AnimationBlendDraftClip> clips;
    };

    uint32 MaxDivisions() const noexcept;
    Result<uint32> AddClip(State& state, const AnimationBlendDraftClip& clip) const noexcept;
    // except를 뺀 표본 가운데 가산 종류가 다른 것이 있는지 본다.
    bool FitsAdditiveType(const AnimationBlendDraftClip& clip, uint32 except) const noexcept;
    // 표본의 자리를 축에 맞춘다: 감싸거나, 축을 넓힌다.
    Result<void> Place(State& state, const AnimationBlendSampleMove& move) const noexcept;
    // 지금 초안에 없던 겹침이 next에 생겼는지 본다.
    bool HasNewOverlap(const State& next) const noexcept;
    Result<void> CompactClips(State& state) const noexcept;

    State state_;
    bool useGrid_ = false;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
