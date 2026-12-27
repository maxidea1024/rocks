#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetBinding.h>

namespace rocks {

namespace {

// rig에 적은 사슬인지다. 적었는데 풀리지 않은 사슬은 까닭을 이미 적었다.
bool IsChainListed(const RetargetRig& rig, Name name) noexcept {
    for (const IkRigChain& chain : rig.chains) {
        if (chain.name == name) {
            return true;
        }
    }

    return false;
}

bool IsRepeatedTarget(Span<const RetargetChainMap> maps, usize index) noexcept {
    for (usize before = 0; before < index; ++before) {
        if (maps[before].targetChain == maps[index].targetChain) {
            return true;
        }
    }

    return false;
}

} // namespace

RetargetBinding::RetargetBinding(SharedPtr<const RetargetTemplate> retarget,
                                 Allocator& allocator) noexcept
    : retarget_(Move(retarget)), source_(allocator), target_(allocator), pairs_(allocator),
      steps_(allocator), issues_(allocator), ikRigs_(allocator) {
}

Result<void> RetargetBinding::Build(const RetargetBindInput& input, Allocator& allocator) noexcept {
    if (auto built = source_.Build(input.source, retarget_->source, retarget_->sourceScale,
                                   RetargetSide::Source, issues_);
        !built) {
        return built;
    }

    if (auto built =
            target_.Build(input.target, retarget_->target, {}, RetargetSide::Target, issues_);
        !built) {
        return built;
    }

    if (auto paired = PairChains(); !paired) {
        return paired;
    }

    if (auto checked = CheckSharedBones(allocator); !checked) {
        return checked;
    }

    return BindSteps(input, allocator);
}

Result<void> RetargetBinding::PairChains() noexcept {
    const Span<const RetargetChainMap> maps = retarget_->chainMap.View();
    for (usize index = 0; index < maps.Size(); ++index) {
        const RetargetChainMap& map = maps[index];
        // 짝이 없는 사슬은 잘못이 아니다.
        if (map.sourceChain == Name{} || IsRepeatedTarget(maps, index)) {
            continue;
        }

        const struct {
            const RetargetRig& rig;
            Name chain;
            RetargetSide side;
        } ends[] = {
            {retarget_->source, map.sourceChain, RetargetSide::Source},
            {retarget_->target, map.targetChain, RetargetSide::Target},
        };
        for (const auto& end : ends) {
            if (IsChainListed(end.rig, end.chain)) {
                continue;
            }

            RetargetBindIssue issue;
            issue.kind = RetargetBindIssue::Kind::MissingChain;
            issue.side = end.side;
            issue.name = end.chain;
            if (auto added = issues_.TryPushBack(issue); !added) {
                return added;
            }
        }

        const int32 source = source_.FindChain(map.sourceChain);
        const int32 target = target_.FindChain(map.targetChain);
        if (source < 0 || target < 0) {
            continue;
        }

        if (auto added = pairs_.TryPushBack(
                RetargetChainPair{static_cast<uint32>(source), static_cast<uint32>(target)});
            !added) {
            return added;
        }
    }

    const Span<const RetargetChain> chains = target_.Chains();
    algo::Sort(pairs_.View(),
               [&](const RetargetChainPair& left, const RetargetChainPair& right) noexcept {
                   const Span<const uint32> first = chains[left.target].Bones();
                   const Span<const uint32> second = chains[right.target].Bones();
                   if (first[0] != second[0]) {
                       return first[0] < second[0];
                   }

                   return first.Size() != second.Size() ? first.Size() < second.Size()
                                                        : left.target < right.target;
               });
    return Result<void>::Success();
}

Result<void> RetargetBinding::CheckSharedBones(Allocator& allocator) noexcept {
    Array<bool> isUsed(allocator);
    if (auto sized = isUsed.TryResize(target_.Hierarchy().BoneCount()); !sized) {
        return sized;
    }

    for (const RetargetChainPair& pair : pairs_) {
        for (const uint32 bone : target_.Chains()[pair.target].Bones()) {
            if (isUsed[bone]) {
                RetargetBindIssue issue;
                issue.kind = RetargetBindIssue::Kind::SharedBone;
                issue.name = target_.Hierarchy().BoneName(bone);
                if (auto added = issues_.TryPushBack(issue); !added) {
                    return added;
                }
            }

            isUsed[bone] = true;
        }
    }

    return Result<void>::Success();
}

Result<void> RetargetBinding::BindSteps(const RetargetBindInput& input,
                                        Allocator& allocator) noexcept {
    Optional<uint32> placedPelvis;
    for (const RetargetTemplate::Step& listed : retarget_->steps) {
        auto cloned = listed.step->CloneUnbound(allocator);
        if (!cloned) {
            return Result<void>::Failure(cloned.Error());
        }

        ROCKS_ASSERT(cloned.Value().Get() != nullptr);
        RetargetBindContext context({source_, target_, input.target, pairs_.View(), listed.index,
                                     placedPelvis, input.siblings, listed.drivers.Get()},
                                    issues_, ikRigs_);
        auto bound = cloned.Value()->Bind(context);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        if (auto finished = context.Finish(); !finished) {
            return finished;
        }

        if (!bound.Value()) {
            context.MarkResting(0);
            continue;
        }

        if (context.PelvisScale().HasValue()) {
            pelvisScale_ = context.PelvisScale().Value();
        }

        placedPelvis = context.PlacedPelvis();

        if (auto added = steps_.TryPushBack(
                Step{listed.index, listed.lodLimit, Move(cloned.Value()), listed.drivers});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<const RetargetBinding>> BindRetarget(SharedPtr<const RetargetTemplate> retarget,
                                                      const RetargetBindInput& input,
                                                      Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const RetargetBinding>>;
    ROCKS_ASSERT(retarget.Get() != nullptr);
    auto made = SharedPtr<RetargetBinding>::TryMake(allocator, Move(retarget), allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto built = made.Value()->Build(input, allocator); !built) {
        return Made::Failure(built.Error());
    }

    return Made::Success(Move(made.Value()));
}

} // namespace rocks
