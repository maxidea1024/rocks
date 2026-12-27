#pragma once

#include <Base/Types.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetChain.h>

namespace rocks {

// 사슬의 본을 옮기는 step이 다루는 사슬과 그 설정이다.
template <class Settings>
struct StepChainBinding {
    const RetargetChain* target = nullptr;
    // 짝지은 원본 사슬이다. 없으면 nullptr이다.
    const RetargetChain* source = nullptr;
    Settings settings;
};

// 켜진 사슬마다 설정을 붙여 out에 담는다. 부모 쪽의 사슬이 앞이다. 같은 사슬을 두 번 적으면 앞의
// 것을 쓴다. prepare(settings)는 값을 범위에 맞추고, 유한하지 않은 값이 있으면 거짓을 준다.
// needsSource(settings)가 참인데 짝지은 원본 사슬이 없거나, 본이 하나인 사슬은 알리고 뺀다. 매
// 프레임 바뀌는 칸이 있는 줄은 꺼져 있어도 넣고, 꺼진 프레임은 Run이 본다. 오류: OutOfMemory.
template <class Settings, class Prepare, class NeedsSource>
Result<void> BindStepChains(RetargetBindContext& context, const Array<Settings>& listed,
                            Prepare&& prepare, NeedsSource&& needsSource,
                            Array<StepChainBinding<Settings>>& out) noexcept {
    using Issue = RetargetBindIssue::Kind;
    for (usize index = 0; index < listed.Size(); ++index) {
        StepChainBinding<Settings> made;
        made.settings = listed[index];
        const Name name = made.settings.chain;
        bool isRepeated = false;
        for (usize before = 0; before < index; ++before) {
            isRepeated = isRepeated || listed[before].chain == name;
        }

        if (isRepeated || (!made.settings.isEnabled && !context.IsRowDriven(name))) {
            continue;
        }

        if (!prepare(made.settings)) {
            context.Report(Issue::InvalidSetting, name);
            continue;
        }

        const int32 chain = context.Target().FindChain(name);
        for (const RetargetChainPair& pair : context.ChainPairs()) {
            if (static_cast<int32>(pair.target) == chain) {
                made.source = &context.Source().Chains()[pair.source];
            }
        }

        if (chain < 0 || (made.source == nullptr && needsSource(made.settings))) {
            context.Report(Issue::UnmappedChain, name);
            continue;
        }

        made.target = &context.Target().Chains()[static_cast<usize>(chain)];
        if (made.target->Bones().Size() < 2) {
            context.Report(Issue::ChainTooShort, name);
            continue;
        }

        if (auto added = out.TryPushBack(made); !added) {
            return added;
        }
    }

    algo::Sort(out.View(), [](const StepChainBinding<Settings>& left,
                              const StepChainBinding<Settings>& right) noexcept {
        const uint32 first = left.target->Bones()[0];
        const uint32 second = right.target->Bones()[0];
        return first != second ? first < second : left.target < right.target;
    });
    return Result<void>::Success();
}

// 가장 긴 사슬의 본의 수다.
template <class Settings>
usize LongestStepChain(const Array<StepChainBinding<Settings>>& chains) noexcept {
    usize count = 0;
    for (const StepChainBinding<Settings>& entry : chains) {
        count = math::Max(count, entry.target->Bones().Size());
    }

    return count;
}

// 이번 pose가 계산하는 본의 수다. LOD는 끝 쪽부터 뺀다.
inline usize EvaluatedLinks(const IkPose& pose, Span<const uint32> bones) noexcept {
    usize count = 0;
    while (count < bones.Size() && pose.IsEvaluated(bones[count])) {
        ++count;
    }

    return count;
}

} // namespace rocks
