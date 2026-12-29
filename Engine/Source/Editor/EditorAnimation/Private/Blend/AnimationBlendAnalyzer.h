#pragma once

#include <AnimationTools/AnimationBlendSampleMove.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::editor {

class AnimationBlendEdits;
class AnimationBlendMeasurements;

// 이미 놓은 표본을 클립에서 잰 자리로 옮긴다(Docs/Design/AnimationBlend 10.6.2절 — UE
// BlendSpaceAnalysis). 분석하는 축만 바꾼다. 편집의 실패는 AnimationBlendEdits가 알리고, 재지 못한
// 것은 onNotice가 알린다. 소유 스레드 전용이다.
//
// 사용 예:
//   AnimationBlendAnalyzer analyzer;
//   analyzer.Start({.edits = &edits, .measurements = &measurements, .onNotice = notify});
//   if (analyzer.WouldMove(sample, {})) { (void)analyzer.MoveSample(sample, {}); }
class AnimationBlendAnalyzer final {
public:
    // 포인터는 Release까지 산다. onNotice는 없어도 된다.
    struct StartArgs {
        AnimationBlendEdits* edits = nullptr;
        AnimationBlendMeasurements* measurements = nullptr;
        Delegate<void(const Text&)> onNotice{};
    };

    void Start(StartArgs&& args) noexcept {
        args_ = Move(args);
    }

    // onNotice 안에서 불러도 된다. 그 뒤에는 분석하는 축이 없다.
    void Release() noexcept;

    bool UsesAnalysis(uint32 axis) const noexcept;
    // 분석하는 축이 하나라도 있는지다.
    bool UsesAnalysis() const noexcept;

    // 표본의 클립에서 잰 값이다. 눈금에 붙이거나 범위에 맞추기 전이다. 오류: 없는 표본
    // InvalidArgument, 클립을 여는 오류, AnimationBlendMeasurements::Measure의 오류.
    Result<float> Measure(uint32 sample, uint32 axis) const noexcept;

    // onlyAxis를 주면 그 축만, 비어 있으면 분석하는 축을 모두 옮긴다. 잰 자리가 지금 자리와
    // 다른지를 눈금에 붙인 뒤의 값으로 본다. 재지 못하거나 고칠 수 없으면 거짓이다. 다른 표본과
    // 겹쳐 옮길 수 없는 자리면 참이다. 눌렀을 때 까닭을 알린다.
    bool WouldMove(uint32 sample, const Optional<uint32>& onlyAxis) const noexcept;
    Result<void> MoveSample(uint32 sample, const Optional<uint32>& onlyAxis) noexcept;
    // 표본의 사본을 잰 자리에 놓고 그 번호를 돌려준다.
    Result<uint32> Duplicate(uint32 sample) noexcept;
    // includeInAnalyzeAll인 표본을 모두 한 번에 옮긴다. 재지 못한 표본은 그대로 두고, 몇 개인지와
    // 첫 까닭을 알린다. 겹쳐서 옮길 수 없으면 아무것도 옮기지 않는다.
    Result<void> AnalyzeSamples() noexcept;

private:
    // 표본을 잰 자리로 옮기는 값이다. 재지 못한 축이 하나라도 있으면 그 오류다.
    Result<AnimationBlendSampleMove> Plan(uint32 sample,
                                          const Optional<uint32>& onlyAxis) const noexcept;
    ErrorCode FailMeasure(ErrorCode error) noexcept;

    StartArgs args_{};
};

} // namespace rocks::editor
