#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewLayers.h"

#include "../../EditorAnimationLog.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/AnimationLayerChoice.h>
#include <WorldIntegration/Components/AnimationLayerPlacement.h>
#include <WorldIntegration/Components/AnimationLayerState.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::editor {

AnimationGraphPreviewLayers::AnimationGraphPreviewLayers(
    Allocator& allocator, AnimationGraphPreviewValues& values) noexcept
    : allocator_(allocator), values_(values), choices_(allocator), given_(allocator),
      held_(allocator), issues_(allocator), failed_(allocator) {
}

// --- 고르기 ---

AssetId AnimationGraphPreviewLayers::Chosen(const AnimationGraphLayerPlace& place) const noexcept {
    for (const Choice& choice : choices_) {
        if (choice.place == place) {
            return choice.graph;
        }
    }

    return {};
}

Result<void> AnimationGraphPreviewLayers::Choose(const AnimationGraphLayerPlace& place,
                                                 AssetId graph) noexcept {
    usize index = 0;
    while (index < choices_.Size() && !(choices_[index].place == place)) {
        ++index;
    }

    if (index == choices_.Size()) {
        if (graph.IsNull()) {
            return Result<void>::Success();
        }

        if (auto added = choices_.TryPushBack({.place = place}); !added) {
            return added;
        }
    }

    choices_[index].graph = graph;
    choices_[index].openError = ErrorCode::None;
    if (graph.IsNull()) {
        // 있는 것을 빼는 일은 실패하지 않는다.
        (void)choices_.TryRemoveAt(index, 1);
    }

    Unhold(place);
    for (usize issue = issues_.Size(); issue-- > 0;) {
        if (issues_[issue].what.place == place) {
            (void)issues_.TryRemoveAt(issue, 1);
        }
    }

    // 같은 것을 다시 골라도 다시 준다.
    for (Given& given : given_) {
        if (given.place == place && given.isDropped) {
            given.graph = {};
        }
    }

    failed_.Clear();
    failedMain_.Reset();
    seenPlaces_.Reset();
    ++revision_;
    ++issueRevision_;
    return Result<void>::Success();
}

void AnimationGraphPreviewLayers::OpenChosen(EditorPackageSet& packages) noexcept {
    for (Choice& choice : choices_) {
        const auto opened = packages.Open(choice.graph);
        const ErrorCode error = opened ? ErrorCode::None : opened.Error();
        if (error != choice.openError && error != ErrorCode::None) {
            Log::Warning(LogEditorAnimation,
                         "The animation graph {Asset} chosen for a preview layer could not be "
                         "opened ({Error})",
                         choice.graph, ErrorCodeName(error));
        }

        choice.openError = error;
    }
}

// --- 끼운 그래프 ---

void AnimationGraphPreviewLayers::Insert(const AnimationGraphLayerPlace& place, Name path,
                                         AssetId graph,
                                         const Optional<ContentHash>& program) noexcept {
    const bool isSame = inserted_ && inserted_->place == place && inserted_->path == path &&
                        inserted_->graph == graph;
    if (isSame) {
        // 새 판은 컴포넌트가 스스로 넣는다. 버린 것만 다음 Give가 다시 준다.
        inserted_->program = program;
        return;
    }

    ClearInserted();
    SettleIssue(place);
    inserted_ = Inserted{.place = place, .path = path, .graph = graph, .program = program};
    values_.SetReplaced(place);
}

void AnimationGraphPreviewLayers::ClearInserted() noexcept {
    if (!inserted_) {
        return;
    }

    SettleIssue(inserted_->place);
    inserted_.Reset();
    values_.SetReplaced({});
}

// --- 컴포넌트 ---

void AnimationGraphPreviewLayers::Forget() noexcept {
    given_.Clear();
    held_.Clear();
    failed_.Clear();
    failedMain_.Reset();
    seenPlaces_.Reset();
    values_.ForgetLayers();
}

Result<void> AnimationGraphPreviewLayers::Withdraw(SkeletalMeshComponent& mesh,
                                                   const Target& target) noexcept {
    Array<Given> none(allocator_);
    Result<void> sent = Send(mesh, target, {}, none);
    Forget();
    return sent;
}

const AnimationGraphPreviewLayers::Given*
AnimationGraphPreviewLayers::FindGiven(Name path) const noexcept {
    for (const Given& given : given_) {
        if (given.path == path) {
            return &given;
        }
    }

    return nullptr;
}

void AnimationGraphPreviewLayers::Look(const SkeletalMeshComponent& mesh,
                                       const Target& target) noexcept {
    for (Given& given : given_) {
        if (given.graph.IsNull()) {
            continue;
        }

        const auto full = AnimationGraphPreviewValues::NameIn(target, given.path, {}, allocator_);
        if (!full) {
            continue;
        }

        const AnimationLayerState state = mesh.DebugAnimationLayer(full.Value());
        given.isWaiting = state.placement == AnimationLayerPlacement::Pending;
        if (given.isWaiting) {
            continue;
        }

        if (!given.isInserted) {
            values_.ShowLayer(given.place, state.playing);
            if (state.playing == given.graph) {
                values_.NotePlayed(state.program, given.scope);
            }
        }

        if (state.placement == AnimationLayerPlacement::Playing) {
            given.isDropped = false;
            Unhold(given.place);
            SettleIssue(given.place);
            continue;
        }

        // 그 사이에 다른 것을 골랐으면 더 볼 것이 없다. 다음 Give가 바꾼다.
        if (!IsWanted(given)) {
            continue;
        }

        // 받지 않은 것이다. 다시 고르거나 판이 바뀔 때까지 앞의 그래프가 돈다.
        given.isDropped = !(mesh.AnimationLayer(full.Value()) == given.graph);
        if (!given.isInserted) {
            Hold(given);
        }

        if (state.placement == AnimationLayerPlacement::Rejected ||
            state.placement == AnimationLayerPlacement::LoadFailed) {
            NoteIssue(given, state, target);
        }
    }
}

bool AnimationGraphPreviewLayers::IsWaiting() const noexcept {
    for (const Given& given : given_) {
        if (given.isWaiting) {
            return true;
        }
    }

    return false;
}

Optional<ContentHash> AnimationGraphPreviewLayers::ProgramOf(const Given& given) const noexcept {
    if (!given.isInserted) {
        return values_.ProgramOf(given.scope);
    }

    return inserted_ ? inserted_->program : Optional<ContentHash>();
}

bool AnimationGraphPreviewLayers::IsWanted(const Given& given) const noexcept {
    const bool isReplaced = inserted_ && inserted_->place == given.place;
    return given.isInserted ? isReplaced && inserted_->graph == given.graph
                            : !isReplaced && Chosen(given.place) == given.graph;
}

bool AnimationGraphPreviewLayers::IsStale(const Given& given,
                                          const ContentHash& main) const noexcept {
    return given.isDropped && (!(given.main == main) || !(given.own == ProgramOf(given)));
}

Result<void> AnimationGraphPreviewLayers::Plan(Span<const AnimationGraphPlayedCall> calls,
                                               const ContentHash& main,
                                               Array<Given>& out) const noexcept {
    for (const AnimationGraphPlayedCall& call : calls) {
        if (inserted_ && call.place == inserted_->place) {
            // 이름을 바꾼 앞의 판이 도는 동안에는 이 그래프의 자리가 아니다.
            if (!(call.path == inserted_->path)) {
                continue;
            }

            if (auto added = out.TryPushBack({.place = call.place,
                                              .path = call.path,
                                              .graph = inserted_->graph,
                                              .main = main,
                                              .own = inserted_->program,
                                              .isInserted = true});
                !added) {
                return added;
            }

            continue;
        }

        if (call.graph.IsNull()) {
            continue;
        }

        if (auto added = out.TryPushBack({.place = call.place,
                                          .path = call.path,
                                          .graph = call.graph,
                                          .scope = call.chosen,
                                          .main = main,
                                          .own = values_.ProgramOf(call.chosen)});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphPreviewLayers::IsFailedPlan(Span<const Given> next,
                                               const ContentHash& main) const noexcept {
    if (!failedMain_ || !(*failedMain_ == main) || failed_.Size() != next.Size()) {
        return false;
    }

    for (usize index = 0; index < next.Size(); ++index) {
        if (!(failed_[index].path == next[index].path) ||
            !(failed_[index].graph == next[index].graph)) {
            return false;
        }
    }

    return true;
}

Result<void> AnimationGraphPreviewLayers::Give(SkeletalMeshComponent& mesh, const Target& target,
                                               const ContentHash& main) noexcept {
    bool isStale = !seenPlaces_ || *seenPlaces_ != values_.PlaceRevision();
    for (const Given& given : given_) {
        isStale = isStale || IsStale(given, main);
    }

    // 주지 못한 목록도 판이 바뀌면 다시 준다.
    isStale = isStale || (failedMain_ && !(*failedMain_ == main));
    if (!isStale) {
        return Result<void>::Success();
    }

    seenPlaces_ = values_.PlaceRevision();
    const Array<AnimationGraphHeldLayer>& held = held_;
    Array<AnimationGraphPlayedCall> calls(allocator_);
    Array<Given> next(allocator_);
    Result<void> done = values_.CollectPlayed(target.from, held.View(), calls);
    const Array<AnimationGraphPlayedCall>& played = calls;
    done = done ? Plan(played.View(), main, next) : Move(done);
    const Array<Given>& planned = next;
    if (done && IsFailedPlan(planned.View(), main)) {
        return Result<void>::Success();
    }

    done = done ? Send(mesh, target, main, next) : Move(done);
    if (!done) {
        failed_ = Move(next);
        failedMain_ = main;
        return done;
    }

    failed_.Clear();
    failedMain_.Reset();
    given_ = Move(next);
    values_.ShowPlayed(played.View());
    // 방금 바꾼 것은 위에서 이미 준 것이다.
    seenPlaces_ = values_.PlaceRevision();
    return done;
}

Result<void> AnimationGraphPreviewLayers::Send(SkeletalMeshComponent& mesh, const Target& target,
                                               const ContentHash& main,
                                               Array<Given>& next) noexcept {
    // choices가 graphs를 가리키므로 graphs는 자라지 않게 미리 잡는다.
    Array<SoftObjectRef<AnimationGraph>> graphs(allocator_);
    Array<AnimationLayerChoice> choices(allocator_);
    Result<void> made = graphs.TryReserve(next.Size());
    made = made ? choices.TryReserve(next.Size() + given_.Size()) : Move(made);
    if (!made) {
        return made;
    }

    const auto add = [&](Name path, const SoftObjectRef<AnimationGraph>* graph) noexcept {
        const auto full = AnimationGraphPreviewValues::NameIn(target, path, {}, allocator_);
        if (!full) {
            return Result<void>::Failure(full.Error());
        }

        // 컴포넌트가 버린 것은 되돌릴 것이 없다. 도는 판에도 그 경로가 없으면 묶음 전체가
        // 거절된다.
        if (graph == nullptr && mesh.AnimationLayer(full.Value()).IsNull()) {
            return Result<void>::Success();
        }

        return choices.TryPushBack({.layer = full.Value(), .graph = graph});
    };

    for (const Given& old : given_) {
        bool isKept = false;
        for (const Given& item : next) {
            isKept = isKept || item.path == old.path;
        }

        if (!isKept) {
            if (auto reset = add(old.path, nullptr); !reset) {
                return reset;
            }
        }
    }

    for (Given& item : next) {
        const Given* const old = FindGiven(item.path);
        if (old != nullptr && old->graph == item.graph && !IsStale(*old, main)) {
            item.main = old->main;
            item.own = old->own;
            item.isDropped = old->isDropped;
            item.isWaiting = old->isWaiting;
            continue;
        }

        SoftObjectRef<AnimationGraph> graph(allocator_);
        Result<void> added = graph.TryAssign(item.graph, {});
        added = added ? graphs.TryPushBack(Move(graph)) : Move(added);
        added = added ? add(item.path, &graphs.Last()) : Move(added);
        if (!added) {
            return added;
        }
    }

    const Array<AnimationLayerChoice>& sent = choices;
    return choices.IsEmpty() ? Result<void>::Success() : mesh.SetAnimationLayers(sent.View());
}

void AnimationGraphPreviewLayers::Hold(const Given& given) noexcept {
    Unhold(given.place);
    // 자리가 모자라면 고른 그래프가 도는 것으로 보일 뿐이다. 다음 Look이 다시 적는다.
    (void)held_.TryPushBack({.place = given.place, .graph = given.graph});
}

void AnimationGraphPreviewLayers::Unhold(const AnimationGraphLayerPlace& place) noexcept {
    for (usize index = held_.Size(); index-- > 0;) {
        if (held_[index].place == place) {
            (void)held_.TryRemoveAt(index, 1);
        }
    }
}

// --- 받지 않은 까닭 ---

void AnimationGraphPreviewLayers::NoteIssue(const Given& given, const AnimationLayerState& state,
                                            const Target& target) noexcept {
    AnimationGraphLayerIssue what{.place = given.place,
                                  .graph = given.graph,
                                  .isLoadFailed =
                                      state.placement == AnimationLayerPlacement::LoadFailed,
                                  .status = state.status,
                                  .error = state.error};
    // 이름을 옮기지 못하면 이름 없이 남긴다.
    if (const auto name =
            AnimationGraphPreviewValues::MoveName(target.to, target.from, state.name)) {
        what.name = name.Value();
    }

    bool isKnown = false;
    for (Issue& issue : issues_) {
        if (!(issue.what.place == given.place)) {
            continue;
        }

        const bool isSame = issue.what == what;
        issueRevision_ += issue.isLive != isSame ? 1 : 0;
        issue.isLive = isSame;
        isKnown = isKnown || isSame;
    }

    if (isKnown) {
        return;
    }

    // 끼운 것의 까닭은 viewport의 안내 글이 보인다.
    if (auto added = issues_.TryPushBack({.what = what, .isNew = !given.isInserted}); !added) {
        Log::Error(LogEditorAnimation,
                   "Why the animation graph {Asset} does not play in a preview layer could not be "
                   "kept ({Error})",
                   given.graph, ErrorCodeName(added.Error()));
        return;
    }

    ++issueRevision_;
}

void AnimationGraphPreviewLayers::SettleIssue(const AnimationGraphLayerPlace& place) noexcept {
    for (Issue& issue : issues_) {
        if (issue.what.place == place && issue.isLive) {
            issue.isLive = false;
            ++issueRevision_;
        }
    }
}

const AnimationGraphLayerIssue*
AnimationGraphPreviewLayers::FindIssue(const AnimationGraphLayerPlace& place) const noexcept {
    for (const Issue& issue : issues_) {
        if (issue.what.place == place && issue.isLive) {
            return &issue.what;
        }
    }

    return nullptr;
}

bool AnimationGraphPreviewLayers::HasNews() const noexcept {
    for (const Issue& issue : issues_) {
        if (issue.isNew) {
            return true;
        }
    }

    return false;
}

void AnimationGraphPreviewLayers::VisitNews(
    const Delegate<void(const AnimationGraphLayerIssue&)>& visitor) noexcept {
    for (Issue& issue : issues_) {
        if (issue.isNew) {
            issue.isNew = false;
            visitor.Execute(issue.what);
        }
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
