#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/IkRig.generated.h>
#include <IkRigTools/IkRigAutoSetup.h>
#include <IkRigTools/IkRigEdit.h>
#include <IkRigTools/RigTemplateMatch.h>

// 템플릿을 맞춘 결과를 rig에 적는 일이다(Docs/Design/IkRig 6.5절 — UE FAutoFBIKCreator).

namespace rocks {
namespace {

// UE FAutoFBIKCreator의 값이다.
constexpr int32 AutoSubIterations = 10;
constexpr int32 AutoChainDepth = 2;

IkRigChain* FindChain(IkRig& rig, Name name) noexcept {
    for (IkRigChain& chain : rig.chains) {
        if (chain.name == name) {
            return &chain;
        }
    }

    return nullptr;
}

const IkRigGoal* FindGoal(const IkRig& rig, Name name) noexcept {
    for (const IkRigGoal& goal : rig.goals) {
        if (!name.IsNone() && goal.name == name) {
            return &goal;
        }
    }

    return nullptr;
}

const IkRigGoal* FindGoalOn(const IkRig& rig, Name bone) noexcept {
    for (const IkRigGoal& goal : rig.goals) {
        if (!goal.name.IsNone() && goal.bone == bone) {
            return &goal;
        }
    }

    return nullptr;
}

// 템플릿의 사슬이 쓸 목표다. 없으면 만든다.
Result<Name> ChooseGoal(IkRig& rig, const IkRigChain& wanted, const IkRigChain* chain,
                        NamePool& names) noexcept {
    if (chain != nullptr) {
        if (const IkRigGoal* const linked = FindGoal(rig, chain->goal); linked != nullptr) {
            return Result<Name>::Success(linked->name);
        }
    }

    if (const IkRigGoal* const placed = FindGoalOn(rig, wanted.endBone); placed != nullptr) {
        return Result<Name>::Success(placed->name);
    }

    auto text = names.Acquire(wanted.goal);
    return text ? AddIkRigGoal(rig, text.Value().View(), wanted.endBone, names)
                : Result<Name>::Failure(text.Error());
}

bool Contains(const Array<Name>& names, Name name) noexcept {
    for (const Name other : names) {
        if (other == name) {
            return true;
        }
    }

    return false;
}

Result<FullBodyIkGoal*> FindOrAddGoal(FullBodyIkSettings& settings, Name goal) noexcept {
    for (FullBodyIkGoal& item : settings.goals) {
        if (item.goal == goal) {
            return Result<FullBodyIkGoal*>::Success(&item);
        }
    }

    FullBodyIkGoal added;
    added.goal = goal;
    if (auto pushed = settings.goals.TryPushBack(added); !pushed) {
        return Result<FullBodyIkGoal*>::Failure(pushed.Error());
    }

    return Result<FullBodyIkGoal*>::Success(&settings.goals[settings.goals.Size() - 1]);
}

Result<void> SetBone(FullBodyIkSettings& settings, const FullBodyIkBone& wanted) noexcept {
    for (FullBodyIkBone& item : settings.bones) {
        if (item.bone == wanted.bone) {
            item = wanted;
            return Result<void>::Success();
        }
    }

    return settings.bones.TryPushBack(wanted);
}

} // namespace

Result<void> ApplyRigTemplateChains(IkRig& rig, const RigTemplateMatch& match) noexcept {
    if (!match.IsFound()) {
        return Result<void>::Success();
    }

    Array<IkRigChain> chains(rig.chains.GetAllocator());
    for (const IkRigChain& wanted : match.chains) {
        IkRigChain made = wanted;
        made.goal = Name{};
        for (const IkRigChain& previous : rig.chains) {
            if (!previous.goal.IsNone() && previous.endBone == made.endBone) {
                made.goal = previous.goal;
                break;
            }
        }

        if (auto added = chains.TryPushBack(made); !added) {
            return added;
        }
    }

    rig.chains = Move(chains);
    rig.pelvisBone = match.pelvisBone;
    rig.rootBone = match.rootBone;
    return Result<void>::Success();
}

Result<void> AddRigTemplateGoals(IkRig& rig, const RigTemplateMatch& match, NamePool& names,
                                 Array<Name>& goals, Array<Name>& looseChains) noexcept {
    for (const IkRigChain& wanted : match.chains) {
        if (wanted.goal.IsNone()) {
            continue;
        }

        IkRigChain* const chain = FindChain(rig, wanted.name);
        auto goal = ChooseGoal(rig, wanted, chain, names);
        if (!goal) {
            return Result<void>::Failure(goal.Error());
        }

        if (chain != nullptr) {
            chain->goal = goal.Value();
        } else if (auto added = looseChains.TryPushBack(wanted.name); !added) {
            return added;
        }

        if (!Contains(goals, goal.Value())) {
            if (auto added = goals.TryPushBack(goal.Value()); !added) {
                return added;
            }
        }
    }

    if (match.pelvisBone.IsNone()) {
        return Result<void>::Success();
    }

    for (const Name bone : match.excludedBones) {
        if (auto excluded = SetIkRigBoneExcluded(rig, bone, true); !excluded) {
            return Result<void>::Failure(excluded.Error());
        }
    }

    return Result<void>::Success();
}

Result<bool> ApplyRigTemplateSolver(FullBodyIkSettings& settings, const RigTemplateMatch& match,
                                    Span<const Name> goals) noexcept {
    const bool hasPelvis = !match.pelvisBone.IsNone();
    for (const Name goal : goals) {
        auto item = FindOrAddGoal(settings, goal);
        if (!item) {
            return Result<bool>::Failure(item.Error());
        }

        if (hasPelvis) {
            item.Value()->chainDepth = AutoChainDepth;
        }
    }

    if (!hasPelvis) {
        return Result<bool>::Success(false);
    }

    for (const FullBodyIkBone& bone : match.ikBones) {
        if (auto set = SetBone(settings, bone); !set) {
            return Result<bool>::Failure(set.Error());
        }
    }

    settings.rootBone = match.pelvisBone;
    // 골반은 목표에 닿는 데 필요한 만큼만 움직인다. 끌기를 끄면 리타깃한 팔이 덜 흔들린다.
    settings.rootBehavior = FullBodyIkRootBehavior::Free;
    settings.pullChainAlpha = 0.0f;
    settings.subIterations = AutoSubIterations;
    return Result<bool>::Success(true);
}

} // namespace rocks
