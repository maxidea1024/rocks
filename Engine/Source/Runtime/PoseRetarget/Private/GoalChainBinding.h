#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetGoalBindContext.h>
#include <PoseRetarget/RetargetGoalChain.h>

namespace rocks {

// 목표를 만드는 사슬과 그 설정이다.
template <class Settings>
struct GoalChainBinding {
    const RetargetGoalChain* chain = nullptr;
    Settings settings;
};

// listed에서 chain의 설정이다. 같은 이름이 둘이면 앞의 것이고, 없으면 nullptr이다.
template <class Settings>
const Settings* FindChainSettings(const Array<Settings>& listed, Name chain) noexcept {
    for (const Settings& settings : listed) {
        if (settings.chain == chain) {
            return &settings;
        }
    }

    return nullptr;
}

// 목표를 만드는 사슬마다 설정을 붙여 out에 담는다. 적지 않은 사슬은 기본값이다. prepare(settings)는
// 값을 범위에 맞추고, 유한하지 않은 값이 있으면 거짓을 준다. changes(settings)가 거짓인 사슬은 할
// 일이 없어 넣지 않는다. 매 프레임 바뀌는 칸이 있는 줄은 넣고, 할 일이 없는 프레임은 Run이 본다.
// 오류: OutOfMemory.
template <class Settings, class Prepare, class Changes>
Result<void> BindGoalChains(RetargetGoalBindContext& context, const Array<Settings>& listed,
                            Prepare&& prepare, Changes&& changes,
                            Array<GoalChainBinding<Settings>>& out) noexcept {
    for (const Settings& settings : listed) {
        bool drivesGoal = false;
        for (const RetargetGoalChain& chain : context.Chains()) {
            drivesGoal = drivesGoal || chain.Target().ChainName() == settings.chain;
        }

        if (!drivesGoal) {
            context.Report(RetargetBindIssue::Kind::ChainWithoutGoal, settings.chain);
        }
    }

    for (const RetargetGoalChain& chain : context.Chains()) {
        GoalChainBinding<Settings> made;
        made.chain = &chain;
        const Name name = chain.Target().ChainName();
        if (const Settings* const settings = FindChainSettings(listed, name); settings != nullptr) {
            made.settings = *settings;
        }

        if (!prepare(made.settings)) {
            context.Report(RetargetBindIssue::Kind::InvalidSetting, name);
            continue;
        }

        if (!changes(made.settings) && !context.IsRowDriven(name)) {
            continue;
        }

        if (auto added = out.TryPushBack(made); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
