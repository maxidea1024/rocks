#include "PoseRetargetRead.h"
#include "RetargetNames.h"

#include <Base/TypeTraits.h>
#include <Core/Move.h>
#include <Core/Text/EditDistance.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/UniqueName.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetEdit.h>
#include <PoseRetarget/RetargetChainEdit.h>
#include <PoseRetarget/RetargetChainMap.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetOverride.generated.h>
#include <PoseRetarget/RetargetPose.generated.h>
#include <PoseRetarget/RetargetProfile.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.h>

// 리타깃 에셋을 고치는 함수다(Docs/Design/PoseRetarget 5.1절).
namespace rocks {

namespace {

// 이만큼도 비슷하지 않은 이름은 짝짓지 않는다(UE AutoMapChains).
constexpr double LeastSimilarity = 0.2;
// step의 이름과 객체의 이름이 넉넉히 들어가는 크기다.
constexpr usize EditedNameBytes = 64;

// 객체를 빌리는 까닭이다. 고치려고 빌리면 변경 표지가 오르고, 저장하느라 읽는 중이면 Busy다.
enum class BorrowFor : uint8 {
    Reading,
    Writing
};

// 에셋 하나를 고치는 동안의 상태다.
class PoseRetargetEditor {
public:
    PoseRetargetEditor(ObjectRegistry& assets, const ObjectAccessContext& access,
                       ObjectHandle handle, PoseRetarget& retarget, BorrowFor purpose) noexcept
        : assets_(assets), access_(access), allocator_(assets.ObjectAllocator()), handle_(handle),
          retarget_(retarget), purpose_(purpose) {
    }

    // retarget을 빌려 edit(편집기)를 부른다.
    template <class Edit>
    static Result<void> Open(ObjectRegistry& assets, const ObjectAccessContext& access,
                             ObjectHandle retarget, BorrowFor purpose, Edit&& edit) noexcept {
        bool isOpen = false;
        return EditObject<PoseRetarget>(
            assets, access, retarget, purpose, isOpen, [&](PoseRetarget& data) noexcept {
                PoseRetargetEditor editor(assets, access, retarget, data, purpose);
                return edit(editor);
            });
    }

    Result<void> MapChains(RetargetChainMatch match, RetargetChainMapRows rows) noexcept {
        Array<Name> sources(allocator_);
        Array<Name> targets(allocator_);
        if (auto read = ReadChains(retarget_.sourceRig.Handle(), sources); !read) {
            return read;
        }

        if (auto read = ReadChains(retarget_.targetRig.Handle(), targets); !read) {
            return read;
        }

        Array<RetargetChainMap> next(retarget_.chainMap.GetAllocator());
        for (const Name target : targets) {
            RetargetChainMap row{target, SourceOf(target)};
            if (!retarget_detail::HasName(sources.View(), row.sourceChain)) {
                row.sourceChain = Name{};
            }

            if (row.sourceChain == Name{} || rows == RetargetChainMapRows::All) {
                if (auto matched = Match(match, sources.View(), row); !matched) {
                    return matched;
                }
            }

            if (auto added = next.TryPushBack(row); !added) {
                return added;
            }
        }

        retarget_.chainMap = Move(next);
        return Result<void>::Success();
    }

    Result<void> FillStep(ObjectHandle wanted) noexcept {
        bool isFound = false;
        auto filled =
            VisitSteps([&](ObjectHandle step, ObjectHandle goalRig, auto& definition) noexcept {
                if (step != wanted || isFound) {
                    return Result<void>::Success();
                }

                isFound = true;
                return FillDefinition(goalRig, definition, true);
            });
        return filled && !isFound ? Result<void>::Failure(ErrorCode::NotFound) : Move(filled);
    }

    Result<void> FillSteps() noexcept {
        return VisitSteps([&](ObjectHandle, ObjectHandle goalRig, auto& definition) noexcept {
            return FillDefinition(goalRig, definition, false);
        });
    }

    Result<void> RenameChain(const RetargetChainEdit::Rename& rename) noexcept {
        RetargetChainEdit edit(rename);
        RemoveStaleChains(rename);
        edit.RenameRows(retarget_.chainMap, &RetargetChainMap::targetChain);
        for (RetargetChainMap& row : retarget_.chainMap) {
            edit.Chain(row.sourceChain, RetargetSide::Source);
        }

        for (RetargetProfile& profile : retarget_.profiles) {
            edit.RenameRows(profile.overrides, &RetargetOverride::chain);
        }

        return VisitSteps([&](ObjectHandle, ObjectHandle, auto& definition) noexcept {
            return definition.EditChains(edit);
        });
    }

    Result<void> RenameStep(ObjectHandle wanted, Name to) noexcept {
        StepNames names;
        auto read = ReadStepNames(wanted, to, names);
        if (!read) {
            return read;
        }

        if (!names.isFound || names.isTaken) {
            return Result<void>::Failure(names.isFound ? ErrorCode::AlreadyExists
                                                       : ErrorCode::NotFound);
        }

        // step을 고치지 못하면 프로필도 그대로 둔다. 프로필을 고치는 것은 실패하지 않는다.
        const auto rename = [&](auto& definition) noexcept {
            definition.name = to;
            return Result<void>::Success();
        };
        bool isOpen = false;
        auto renamed = names.isGoalStep
                           ? EditObject<RetargetGoalStepDefinition>(assets_, access_, wanted,
                                                                    purpose_, isOpen, rename)
                           : EditObject<RetargetStepDefinition>(assets_, access_, wanted, purpose_,
                                                                isOpen, rename);
        if (!renamed) {
            return renamed;
        }

        // 대소문자만 바꾸는 것이 아니면, 새 이름의 값은 전에 지운 step이 남긴 것이다.
        if (names.name != to) {
            RemoveOverrides(&RetargetOverride::step, to);
        }

        // 이름이 없던 step을 부르는 프로필은 없다. 같은 이름의 step이 남으면 프로필은 그 step의
        // 것이다.
        for (RetargetProfile& profile : retarget_.profiles) {
            for (RetargetOverride& change : profile.overrides) {
                const bool isRenamed =
                    change.step == names.name && names.name != Name{} && !names.isShared;
                change.step = isRenamed ? to : change.step;
            }
        }

        return Result<void>::Success();
    }

    Result<void> RenamePose(RetargetSide side, Name from, Name to) noexcept {
        Array<RetargetPose>& poses =
            side == RetargetSide::Source ? retarget_.sourcePoses : retarget_.targetPoses;
        RetargetPose* renamed = nullptr;
        for (RetargetPose& pose : poses) {
            // 이름이 겹치면 모든 곳이 앞의 것을 쓴다.
            if (renamed == nullptr && pose.name == from) {
                renamed = &pose;
            } else if (pose.name == to) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        if (renamed == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (side == RetargetSide::Target) {
            if (auto changed = RenamePoseInSteps(from, to); !changed) {
                return changed;
            }
        }

        renamed->name = to;
        const auto rename = [&](Name& used) noexcept { used = used == from ? to : used; };
        rename(side == RetargetSide::Source ? retarget_.sourcePose : retarget_.targetPose);
        for (RetargetProfile& profile : retarget_.profiles) {
            rename(side == RetargetSide::Source ? profile.sourcePose : profile.targetPose);
        }

        return Result<void>::Success();
    }

    Result<void> FindPoseUsers(RetargetSide side, Name pose, RetargetPoseUsers& out) noexcept {
        const bool isTarget = side == RetargetSide::Target;
        out.isSelected = (isTarget ? retarget_.targetPose : retarget_.sourcePose) == pose;
        Array<PoseStep> steps(allocator_);
        if (isTarget) {
            if (auto read = ReadPoseSteps(steps); !read) {
                return read;
            }
        }

        for (const PoseStep& step : steps) {
            if (step.pose == pose) {
                if (auto added = out.steps.TryPushBack(step.name); !added) {
                    return added;
                }
            }
        }

        for (const RetargetProfile& profile : retarget_.profiles) {
            bool isUsed = isTarget ? profile.changesTargetPose && profile.targetPose == pose
                                   : profile.changesSourcePose && profile.sourcePose == pose;
            for (const RetargetOverride& change : profile.overrides) {
                isUsed = isUsed || NamesPose(change, steps.View(), pose);
            }

            if (isUsed) {
                if (auto added = out.profiles.TryPushBack(profile.name); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> RemoveStepOverrides(ObjectHandle wanted) noexcept {
        Array<Name> removed(allocator_);
        Array<Name> kept(allocator_);
        bool isFound = false;
        bool isInside = false;
        auto read = VisitSteps(
            [&](ObjectHandle step, ObjectHandle, auto& definition) noexcept {
                using Definition = RemoveCvRefT<decltype(definition)>;
                // step 바로 뒤에 그 목표 step이 온다.
                if constexpr (IsSameV<Definition, RetargetStepDefinition>) {
                    isInside = step == wanted;
                }

                const bool isRemoved = isInside || step == wanted;
                isFound = isFound || isRemoved;
                return (isRemoved ? removed : kept).TryPushBack(definition.name);
            },
            BorrowFor::Reading);
        if (!read || !isFound) {
            return read ? Result<void>::Failure(ErrorCode::NotFound) : Move(read);
        }

        for (const Name name : removed) {
            if (name != Name{} && !retarget_detail::HasName(kept.View(), name)) {
                RemoveOverrides(&RetargetOverride::step, name);
            }
        }

        return Result<void>::Success();
    }

    // ignored의 이름은 세지 않는다.
    Result<Name> UniqueStepName(StringView base, ObjectHandle ignored) noexcept {
        NamePool* const pool = assets_.Names();
        if (pool == nullptr) {
            return Result<Name>::Failure(ErrorCode::NotReady);
        }

        Array<Name> used(allocator_);
        auto read = VisitSteps([&](ObjectHandle step, ObjectHandle, auto& definition) noexcept {
            return step == ignored ? Result<void>::Success() : used.TryPushBack(definition.name);
        });
        if (!read) {
            return Result<Name>::Failure(read.Error());
        }

        return ChooseUniqueName(base, *pool, allocator_, [&](Name name) noexcept {
            return retarget_detail::HasName(used.View(), name);
        });
    }

    // T를 만들어 step 목록 끝에 넣고 채운다.
    template <class T>
    Result<void> AddStep(StringView name, StringView objectName) noexcept {
        auto stepName = UniqueStepName(name, {});
        if (!stepName) {
            return Result<void>::Failure(stepName.Error());
        }

        auto made = MakeObject<T>(objectName);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const ObjectHandle step = made.Value().Handle();
        bool isOpen = false;
        auto added =
            EditObject<T>(assets_, access_, step, purpose_, isOpen, [&](T& definition) noexcept {
                definition.name = stepName.Value();
                return Result<void>::Success();
            });
        if (added) {
            added = assets_.AddReference(access_, handle_, retarget_.steps, step);
        }

        if (!added) {
            // 에셋이 하위 객체를 붙잡으므로 루트를 놓는 것만으로는 사라지지 않는다.
            (void)assets_.Discard(access_, step);
            return added;
        }

        return FillStep(step);
    }

private:
    // handle의 T를 빌려 edit(값)을 부른다. isOpen은 빌렸는지다. 거짓이면 edit을 부르지 않았다.
    template <class T, class Edit>
    static Result<void> EditObject(ObjectRegistry& assets, const ObjectAccessContext& access,
                                   ObjectHandle handle, BorrowFor purpose, bool& isOpen,
                                   Edit&& edit) noexcept {
        isOpen = false;
        auto borrowed = purpose == BorrowFor::Writing ? assets.ResolveForWrite<T>(access, handle)
                                                      : assets.Resolve<T>(access, handle);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        isOpen = true;
        return edit(*data.Value());
    }

    // step 하나의 이름과, 다른 step의 이름과 견준 것이다.
    struct StepNames {
        Name name;
        bool isFound = false;
        bool isGoalStep = false;
        // 다른 step이 새 이름을 쓴다.
        bool isTaken = false;
        // 다른 step이 이 step의 지금 이름을 쓴다.
        bool isShared = false;
    };

    Result<void> ReadStepNames(ObjectHandle wanted, Name to, StepNames& out) noexcept {
        auto found = VisitSteps(
            [&](ObjectHandle step, ObjectHandle, auto& definition) noexcept {
                using Definition = RemoveCvRefT<decltype(definition)>;
                if (step == wanted) {
                    out.name = definition.name;
                    out.isFound = true;
                    out.isGoalStep = IsSameV<Definition, RetargetGoalStepDefinition>;
                }

                return Result<void>::Success();
            },
            BorrowFor::Reading);
        if (!found) {
            return found;
        }

        return VisitSteps(
            [&](ObjectHandle step, ObjectHandle, auto& definition) noexcept {
                if (step != wanted) {
                    out.isTaken = out.isTaken || definition.name == to;
                    out.isShared = out.isShared || definition.name == out.name;
                }

                return Result<void>::Success();
            },
            BorrowFor::Reading);
    }

    // 대상의 리타깃 pose를 이름으로 적는 step이다.
    struct PoseStep {
        ObjectHandle step;
        Name name;
        StringView field;
        Name pose;
    };

    Result<void> ReadPoseSteps(Array<PoseStep>& out) noexcept {
        return VisitSteps(
            [&](ObjectHandle step, ObjectHandle, auto& definition) noexcept {
                if constexpr (IsSameV<RemoveCvRefT<decltype(definition)>, RetargetStepDefinition>) {
                    const RetargetPoseField field = definition.TargetPoseField();
                    if (field.name != nullptr) {
                        return out.TryPushBack({step, definition.name, field.field, *field.name});
                    }
                }

                return Result<void>::Success();
            },
            BorrowFor::Reading);
    }

    // change가 steps 가운데 하나의 pose 칸에 pose의 이름을 적는지다.
    bool NamesPose(const RetargetOverride& change, Span<const PoseStep> steps,
                   Name pose) const noexcept {
        const NamePool* const pool = assets_.Names();
        if (pool == nullptr || change.chain != Name{} || change.step == Name{}) {
            return false;
        }

        for (const PoseStep& step : steps) {
            if (step.name == change.step && step.field == change.field.View()) {
                auto value = pool->TryFind(change.value.View());
                return value && value.Value() == pose;
            }
        }

        return false;
    }

    // step의 칸과, 그 칸을 바꾸는 프로필의 값이다.
    Result<void> RenamePoseInSteps(Name from, Name to) noexcept {
        Array<PoseStep> steps(allocator_);
        if (auto read = ReadPoseSteps(steps); !read) {
            return read;
        }

        NamePool* const pool = assets_.Names();
        if (pool == nullptr) {
            return steps.IsEmpty() ? Result<void>::Success()
                                   : Result<void>::Failure(ErrorCode::NotReady);
        }

        auto text = pool->Acquire(to);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        for (const PoseStep& step : steps) {
            if (step.pose != from) {
                continue;
            }

            bool isOpen = false;
            auto changed = EditObject<RetargetStepDefinition>(
                assets_, access_, step.step, purpose_, isOpen,
                [&](RetargetStepDefinition& definition) noexcept {
                    *definition.TargetPoseField().name = to;
                    return Result<void>::Success();
                });
            if (!changed) {
                return changed;
            }
        }

        for (RetargetProfile& profile : retarget_.profiles) {
            for (RetargetOverride& change : profile.overrides) {
                if (!NamesPose(change, steps.View(), from)) {
                    continue;
                }

                if (auto written = change.value.TryAssign(text.Value().View()); !written) {
                    return written;
                }
            }
        }

        return Result<void>::Success();
    }

    // 프로필에서 key가 name인 값을 모두 지운다.
    void RemoveOverrides(Name RetargetOverride::* key, Name name) noexcept {
        for (RetargetProfile& profile : retarget_.profiles) {
            for (usize index = profile.overrides.Size(); index-- > 0;) {
                if (profile.overrides[index].*key == name) {
                    (void)profile.overrides.TryRemoveAt(index);
                }
            }
        }
    }

    // 이름을 바꾸는 대상 사슬이 이 에셋의 것이면, 새 이름을 적은 프로필의 값은 전에 지운 사슬이
    // 남긴 것이다. 옛 이름의 값이 없는 프로필에서도 지운다. 두면 이름을 바꾼 사슬에 듣는다.
    void RemoveStaleChains(const RetargetChainEdit::Rename& rename) noexcept {
        bool isUsed = false;
        for (const RetargetChainMap& row : retarget_.chainMap) {
            isUsed = isUsed || row.targetChain == rename.from;
        }

        for (const RetargetProfile& profile : retarget_.profiles) {
            for (const RetargetOverride& change : profile.overrides) {
                isUsed = isUsed || change.chain == rename.from;
            }
        }

        if (isUsed && rename.side == RetargetSide::Target && rename.from != rename.to) {
            RemoveOverrides(&RetargetOverride::chain, rename.to);
        }
    }

    // 이어 갈 수 없는 실패인지다. 저장하느라 읽는 중인 step을 건너뛰면 반만 고친 에셋이 성공으로
    // 끝난다.
    static bool IsEditFailure(const Result<void>& edited, bool isOpen) noexcept {
        return retarget_detail::IsReadFailure(edited, isOpen) ||
               (!edited && edited.Error() == ErrorCode::Busy);
    }

    template <class Visit>
    Result<void> VisitSteps(Visit&& visit) noexcept {
        return VisitSteps(visit, purpose_);
    }

    // step과 목표 step마다 visit(handle, 목표를 읽을 rig, 정의)를 부른다. step 바로 뒤에 그 목표
    // step이 온다. 읽지 못하는 것은 건너뛴다. purpose가 Reading이면 visit은 고치지 않는다.
    template <class Visit>
    Result<void> VisitSteps(Visit&& visit, BorrowFor purpose) noexcept {
        for (usize index = 0; index < retarget_.steps.Size(); ++index) {
            const ObjectHandle step = retarget_.steps.View()[index];
            bool isOpen = false;
            auto visited = EditObject<RetargetStepDefinition>(
                assets_, access_, step, purpose, isOpen,
                [&](RetargetStepDefinition& definition) noexcept {
                    const ObjectHandle goalRig = definition.GoalRig();
                    if (auto edited = visit(step, goalRig, definition); !edited) {
                        return edited;
                    }

                    return VisitGoalSteps(definition, goalRig, visit, purpose);
                });
            if (IsEditFailure(visited, isOpen)) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    template <class Visit>
    Result<void> VisitGoalSteps(const RetargetStepDefinition& step, ObjectHandle goalRig,
                                Visit&& visit, BorrowFor purpose) noexcept {
        for (usize index = 0; index < step.GoalSteps().Size(); ++index) {
            const ObjectHandle goalStep = step.GoalSteps()[index];
            bool isOpen = false;
            auto visited = EditObject<RetargetGoalStepDefinition>(
                assets_, access_, goalStep, purpose, isOpen,
                [&](RetargetGoalStepDefinition& definition) noexcept {
                    return visit(goalStep, goalRig, definition);
                });
            if (IsEditFailure(visited, isOpen)) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    template <class Definition>
    Result<void> FillDefinition(ObjectHandle goalRig, Definition& definition,
                                bool isNewStep) noexcept {
        // 원본 rig를 읽지 못하면 적힌 짝을 그대로 믿는다.
        Array<Name> sources(allocator_);
        bool hasSources = false;
        auto readSources = ReadRig(retarget_.sourceRig.Handle(), [&](const IkRig& rig) noexcept {
            hasSources = true;
            for (const IkRigChain& chain : rig.chains) {
                if (auto added = AddName(sources, chain.name); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
        if (!readSources) {
            return readSources;
        }

        Array<Name> goals(allocator_);
        Array<Name> all(allocator_);
        Array<Name> withGoal(allocator_);
        Array<Name> mapped(allocator_);
        const ObjectHandle targetRig = retarget_.targetRig.Handle();
        auto readGoals =
            ReadRig(goalRig.IsNull() ? targetRig : goalRig, [&](const IkRig& rig) noexcept {
                for (const IkRigGoal& goal : rig.goals) {
                    if (auto added = AddName(goals, goal.name); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        if (!readGoals) {
            return readGoals;
        }

        auto readChains = ReadRig(targetRig, [&](const IkRig& rig) noexcept {
            for (const IkRigChain& chain : rig.chains) {
                if (auto added = AddName(all, chain.name); !added) {
                    return added;
                }

                if (!retarget_detail::HasName(goals.View(), chain.goal)) {
                    continue;
                }

                if (auto added = AddName(withGoal, chain.name); !added) {
                    return added;
                }

                const Name source = SourceOf(chain.name);
                if (source == Name{} ||
                    (hasSources && !retarget_detail::HasName(sources.View(), source))) {
                    continue;
                }

                if (auto added = AddName(mapped, chain.name); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
        if (!readChains) {
            return readChains;
        }

        RetargetChainEdit edit(RetargetChainEdit::Fill{all.View(), withGoal.View(), mapped.View(),
                                                       assets_.Names(), isNewStep});
        return definition.EditChains(edit);
    }

    // rig를 빌려 read(rig)를 부른다. 비었거나 읽지 못하면 부르지 않고 성공한다.
    template <class Read>
    Result<void> ReadRig(ObjectHandle rig, Read&& read) noexcept {
        if (rig.IsNull()) {
            return Result<void>::Success();
        }

        bool isRead = false;
        auto done = retarget_detail::ReadRetargetObject<IkRig>(assets_, access_, rig, isRead, read);
        return retarget_detail::IsReadFailure(done, isRead) ? Move(done) : Result<void>::Success();
    }

    // rig의 사슬 이름이다. 빈 이름과 겹친 이름은 넣지 않는다. 읽지 못하면 오류다.
    Result<void> ReadChains(ObjectHandle rig, Array<Name>& out) noexcept {
        if (rig.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        bool isRead = false;
        return retarget_detail::ReadRetargetObject<IkRig>(
            assets_, access_, rig, isRead, [&](const IkRig& data) noexcept {
                for (const IkRigChain& chain : data.chains) {
                    if (auto added = AddName(out, chain.name); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
    }

    static Result<void> AddName(Array<Name>& names, Name name) noexcept {
        return name.IsNone() || retarget_detail::HasName(names.View(), name)
                   ? Result<void>::Success()
                   : names.TryPushBack(name);
    }

    // 지금 적힌 짝이다. 줄이 둘이면 앞의 것이고 없으면 빈 이름이다.
    Name SourceOf(Name target) const noexcept {
        for (const RetargetChainMap& row : retarget_.chainMap) {
            if (row.targetChain == target) {
                return row.sourceChain;
            }
        }

        return {};
    }

    Result<void> Match(RetargetChainMatch match, Span<const Name> sources,
                       RetargetChainMap& row) noexcept {
        switch (match) {
        case RetargetChainMatch::SameName:
            // 대소문자가 다를 수 있으므로 원본 rig에 적힌 이름을 쓴다.
            row.sourceChain = Name{};
            for (const Name source : sources) {
                if (source == row.targetChain) {
                    row.sourceChain = source;
                    break;
                }
            }

            break;
        case RetargetChainMatch::SimilarName:
            return MatchSimilar(sources, row);
        case RetargetChainMatch::None:
            row.sourceChain = Name{};
            break;
        }

        return Result<void>::Success();
    }

    Result<void> MatchSimilar(Span<const Name> sources, RetargetChainMap& row) noexcept {
        NamePool* const pool = assets_.Names();
        if (pool == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto target = pool->Acquire(row.targetChain);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        double best = LeastSimilarity;
        for (const Name source : sources) {
            auto text = pool->Acquire(source);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            const StringView left = target.Value().View();
            const StringView right = text.Value().View();
            auto distance = LevenshteinDistance(left, right, EditDistanceCase::AsciiInsensitive);
            if (!distance) {
                return Result<void>::Failure(distance.Error());
            }

            // 빈 이름은 앞에서 뺐으므로 0으로 나누지 않는다.
            const double length = static_cast<double>(left.ByteCount() + right.ByteCount());
            const double similarity = 1.0 - static_cast<double>(distance.Value()) / length;
            if (similarity > best) {
                best = similarity;
                row.sourceChain = source;
            }
        }

        return Result<void>::Success();
    }

    // 에셋 안에 T를 만든다. 이름이 이미 있으면 번호를 센다.
    template <class T>
    Result<RootRef<T>> MakeObject(StringView name) noexcept {
        auto made = assets_.NewObject<T>(access_, GeneratedType<T>::Id(), handle_, name);
        for (uint32 number = 1; !made && made.Error() == ErrorCode::AlreadyExists; ++number) {
            StringBuilder<EditedNameBytes> text(allocator_);
            if (auto written = text.TryAppendFormat("{}_{}", name, number); !written) {
                return Result<RootRef<T>>::Failure(written.Error());
            }

            made = assets_.NewObject<T>(access_, GeneratedType<T>::Id(), handle_, text.View());
        }

        return made;
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    ObjectHandle handle_;
    PoseRetarget& retarget_;
    BorrowFor purpose_;
};

} // namespace

Result<void> MapRetargetChains(ObjectRegistry& assets, const ObjectAccessContext& access,
                               ObjectHandle retarget, RetargetChainMatch match,
                               RetargetChainMapRows rows) noexcept {
    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing,
        [&](PoseRetargetEditor& editor) noexcept { return editor.MapChains(match, rows); });
}

Result<void> FillRetargetStep(ObjectRegistry& assets, const ObjectAccessContext& access,
                              ObjectHandle retarget, ObjectHandle step) noexcept {
    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing,
        [&](PoseRetargetEditor& editor) noexcept { return editor.FillStep(step); });
}

Result<void> FillRetargetSteps(ObjectRegistry& assets, const ObjectAccessContext& access,
                               ObjectHandle retarget) noexcept {
    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing,
        [](PoseRetargetEditor& editor) noexcept { return editor.FillSteps(); });
}

Result<void> RenameRetargetChain(ObjectRegistry& assets, const ObjectAccessContext& access,
                                 ObjectHandle retarget, RetargetSide side, Name from,
                                 Name to) noexcept {
    if (from.IsNone() || to.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing,
        [&](PoseRetargetEditor& editor) noexcept { return editor.RenameChain({side, from, to}); });
}

Result<void> RenameRetargetStep(ObjectRegistry& assets, const ObjectAccessContext& access,
                                ObjectHandle retarget, ObjectHandle step, Name to) noexcept {
    if (to.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing,
        [&](PoseRetargetEditor& editor) noexcept { return editor.RenameStep(step, to); });
}

Result<void> RemoveRetargetStepOverrides(ObjectRegistry& assets, const ObjectAccessContext& access,
                                         ObjectHandle retarget, ObjectHandle step) noexcept {
    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing,
        [&](PoseRetargetEditor& editor) noexcept { return editor.RemoveStepOverrides(step); });
}

Result<void> RenameRetargetPose(ObjectRegistry& assets, const ObjectAccessContext& access,
                                ObjectHandle retarget, RetargetSide side, Name from,
                                Name to) noexcept {
    if (from.IsNone() || to.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing,
        [&](PoseRetargetEditor& editor) noexcept { return editor.RenamePose(side, from, to); });
}

Result<RetargetPoseUsers> FindRetargetPoseUsers(ObjectRegistry& assets,
                                                const ObjectAccessContext& access,
                                                ObjectHandle retarget, RetargetSide side,
                                                Name pose) noexcept {
    RetargetPoseUsers users(assets.ObjectAllocator());
    if (pose.IsNone()) {
        return Result<RetargetPoseUsers>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = PoseRetargetEditor::Open(assets, access, retarget, BorrowFor::Reading,
                                          [&](PoseRetargetEditor& editor) noexcept {
                                              return editor.FindPoseUsers(side, pose, users);
                                          });
    return found ? Result<RetargetPoseUsers>::Success(Move(users))
                 : Result<RetargetPoseUsers>::Failure(found.Error());
}

Result<Name> UniqueRetargetStepName(ObjectRegistry& assets, const ObjectAccessContext& access,
                                    ObjectHandle retarget, StringView base,
                                    ObjectHandle ignoredStep) noexcept {
    Name name;
    auto found = PoseRetargetEditor::Open(assets, access, retarget, BorrowFor::Reading,
                                          [&](PoseRetargetEditor& editor) noexcept {
                                              auto made = editor.UniqueStepName(base, ignoredStep);
                                              if (!made) {
                                                  return Result<void>::Failure(made.Error());
                                              }

                                              name = made.Value();
                                              return Result<void>::Success();
                                          });
    return found ? Result<Name>::Success(name) : Result<Name>::Failure(found.Error());
}

Result<void> AddDefaultRetargetSteps(ObjectRegistry& assets, const ObjectAccessContext& access,
                                     ObjectHandle retarget) noexcept {
    return PoseRetargetEditor::Open(
        assets, access, retarget, BorrowFor::Writing, [](PoseRetargetEditor& editor) noexcept {
            if (auto added = editor.AddStep<PelvisRetargetStepDefinition>("Pelvis", "PelvisStep");
                !added) {
                return added;
            }

            if (auto added = editor.AddStep<ChainRetargetStepDefinition>("Chains", "ChainStep");
                !added) {
                return added;
            }

            if (auto added = editor.AddStep<IkRetargetStepDefinition>("IK", "IkStep"); !added) {
                return added;
            }

            return editor.AddStep<RootMotionStepDefinition>("Root Motion", "RootMotionStep");
        });
}

} // namespace rocks
