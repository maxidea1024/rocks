#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphTargetFinder.h"

#include "../AnimationGraphEditorRegistration.h"
#include "../AnimationGraphWindow.h"
#include "../Preview/AnimationGraphPreview.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationPathName.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <EditorFramework/Shell/ShellTryoutSession.h>
#include <Engine/Engine.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_target_finder {

constexpr StringView ComponentSeparator = " / ";

ShellTryoutHost* TryoutOf(const AnimationGraphTargetFinder::Args& args) noexcept {
    return args.extensions != nullptr ? args.extensions->Tryout() : nullptr;
}

// "Hero_2 / Body"다.
Result<void> ReadName(World& world, ObjectHandle actor, ObjectHandle component,
                      String& out) noexcept {
    String part(out.GetAllocator());
    Result<void> named = ReadActorDisplayName(world, actor, out);
    named = named ? ComponentActions::NameOf(world, component, part) : Move(named);
    named = named ? out.TryAppend(ComponentSeparator) : Move(named);
    return named ? out.TryAppend(part.View()) : Move(named);
}

// path가 outer이거나 그 안쪽이면 참이다.
bool IsInsidePath(StringView path, StringView outer) noexcept {
    if (outer.IsEmpty() || path.ByteCount() <= outer.ByteCount()) {
        return outer.IsEmpty() || EqualsIgnoringAsciiCase(path, outer);
    }

    return EqualsIgnoringAsciiCase(path.SliceBytes(0, outer.ByteCount()), outer) &&
           path.SliceBytes(outer.ByteCount(), AnimationPathSeparator.ByteCount()) ==
               AnimationPathSeparator;
}

} // namespace animation_graph_target_finder

using namespace animation_graph_target_finder;

Result<void> AnimationGraphTargetFinder::List(Array<AnimationGraphLiveTarget>& out) noexcept {
    const usize kept = out.Size();
    Result<void> listed = ListTryout(out);
    listed = listed ? ListWindows(out) : Move(listed);
    if (!listed && out.Size() > kept) {
        // 뒤에서 빼는 일은 실패하지 않는다.
        (void)out.TryRemoveAt(kept, out.Size() - kept);
    }

    // 게임의 이름과 연결을 다음에 열 때까지 두지 않는다.
    trace_.Clear();
    graphs_.Clear();
    return listed;
}

Result<void> AnimationGraphTargetFinder::ListTryout(Array<AnimationGraphLiveTarget>& out) noexcept {
    ShellTryoutHost* const host = TryoutOf(args_);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    Result<void> listed = Result<void>::Success();
    const Result<void> ran =
        host->RunInEverySession(Delegate<void(Engine&, const ShellTryoutSession&)>::CreateLambda(
            [this, &listed, &out](Engine& engine, const ShellTryoutSession& session) noexcept {
                listed = listed ? ListEngine(engine, session, out) : Move(listed);
            }));
    if (!ran && ran.Error() != ErrorCode::NotReady) {
        return Result<void>::Failure(ran.Error());
    }

    return listed;
}

Result<void> AnimationGraphTargetFinder::ListEngine(Engine& engine,
                                                    const ShellTryoutSession& session,
                                                    Array<AnimationGraphLiveTarget>& out) noexcept {
    for (usize index = 0; index < engine.WorldCount(); ++index) {
        World* const world = engine.WorldAt(index);
        if (world == nullptr || engine.IsWorldEnding(*world)) {
            continue;
        }

        actors_.Clear();
        Result<void> listed = Result<void>::Success();
        world->ForEachActor([&](ObjectHandle actor) noexcept {
            if (listed && !world->IsPendingDestroy(actor)) {
                listed = actors_.TryPushBack(actor);
            }
        });
        for (usize actor = 0; listed && actor < actors_.Size(); ++actor) {
            listed = ListActor(*world, actors_[actor], session, out);
        }

        if (!listed) {
            return listed;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphTargetFinder::ListActor(World& world, ObjectHandle actor,
                                                   const ShellTryoutSession& session,
                                                   Array<AnimationGraphLiveTarget>& out) noexcept {
    components_.Clear();
    Result<void> copied = Result<void>::Success();
    const Result<void> read = world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            if (copied && !component.IsNull()) {
                copied = components_.TryPushBack(component);
            }
        }
    });
    if (!read || !copied) {
        return read ? Move(copied) : Result<void>::Failure(read.Error());
    }

    for (const ObjectHandle component : components_) {
        if (world.IsPendingDestroy(component)) {
            continue;
        }

        graphs_.Clear();
        Result<void> found = Result<void>::Success();
        // 스켈레탈 메시가 아니면 부르지 않는다.
        (void)world.With<SkeletalMeshComponent>(
            component, [this, &found](SkeletalMeshComponent& mesh) noexcept {
                found = FindGraphs(mesh, SkeletalMeshGraphRole::Main);
                found = found ? FindGraphs(mesh, SkeletalMeshGraphRole::PostProcess) : Move(found);
            });
        if (found && !graphs_.IsEmpty()) {
            AnimationGraphLiveTarget target(allocator_, AnimationGraphLiveTargetKind::Tryout);
            target.session = session.id;
            target.component = component;
            target.player =
                session.playerCount > 1 ? session.player : AnimationGraphLiveTarget::OnePlayer;
            found = ReadName(world, actor, component, target.name);
            found = found ? AddTargets(target, out) : Move(found);
        }

        if (!found) {
            return found;
        }
    }

    return Result<void>::Success();
}

Result<void>
AnimationGraphTargetFinder::ListWindows(Array<AnimationGraphLiveTarget>& out) noexcept {
    if (args_.windows == nullptr) {
        return Result<void>::Success();
    }

    Result<void> listed = Result<void>::Success();
    args_.windows->VisitWindows(
        Delegate<void(const SharedPtr<AnimationGraphWindow>&)>::CreateLambda(
            [this, &listed, &out](const SharedPtr<AnimationGraphWindow>& window) noexcept {
                if (!listed || window.Get() == args_.window) {
                    return;
                }

                graphs_.Clear();
                // 장면이 없는 창이면 부르지 않는다.
                (void)window->VisitPreview(
                    Visitor::CreateLambda([this, &listed](SkeletalMeshComponent& mesh,
                                                          SkeletalMeshGraphRole role) noexcept {
                        listed = FindGraphs(mesh, role);
                    }));
                if (listed && !graphs_.IsEmpty()) {
                    AnimationGraphLiveTarget target(allocator_,
                                                    AnimationGraphLiveTargetKind::Window);
                    target.window = WeakPtr<AnimationGraphWindow>(window);
                    Result<void> named = window->ReadName(target.name);
                    named = named ? window->ReadOuterName(target.outer) : Move(named);
                    // 이름을 바꾸는 동안에는 잠시 없다. 그 창만 뺀다.
                    if (named || named.Error() != ErrorCode::NotFound) {
                        listed =
                            named ? AddTargets(target, out) : Result<void>::Failure(named.Error());
                    }
                }
            }));
    return listed;
}

Result<void> AnimationGraphTargetFinder::FindGraphs(const SkeletalMeshComponent& mesh,
                                                    SkeletalMeshGraphRole role) noexcept {
    if (auto collected = mesh.CollectAnimationTrace(role, trace_); !collected) {
        return collected.Error() == ErrorCode::NotReady ? Result<void>::Success() : Move(collected);
    }

    const AnimationGraphTracedPlace place = args_.window->TracedPlace();
    for (const AnimationTracedGraph& traced : trace_.graphs) {
        if (!IsAnimationGraphOf(place, traced.binding->Data().asset)) {
            continue;
        }

        Graph graph{.role = role, .path = String(allocator_)};
        if (!traced.path.IsNone()) {
            const auto text = traced.binding->Data().program->Names().Acquire(traced.path);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            if (auto copied = graph.path.TryAssign(text.Value().View()); !copied) {
                return copied;
            }
        }

        if (auto added = graphs_.TryPushBack(Move(graph)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphTargetFinder::AddTargets(const AnimationGraphLiveTarget& from,
                                                    Array<AnimationGraphLiveTarget>& out) noexcept {
    for (Graph& graph : graphs_) {
        auto target = from.Clone();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        target.Value().role = graph.role;
        target.Value().path = Move(graph.path);
        if (const SharedPtr<AnimationGraphWindow> window = from.window.Lock()) {
            const StringView outer = window->TracedPlace().path;
            target.Value().isInside = IsInsidePath(target.Value().path.View(), outer);
            target.Value().outerBytes =
                target.Value().isInside ? static_cast<uint32>(outer.ByteCount()) : 0;
        }

        if (auto added = out.TryPushBack(Move(target.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

AnimationGraphTargetFinder::Reach
AnimationGraphTargetFinder::Visit(const AnimationGraphLiveTarget& target,
                                  const Visitor& visitor) const noexcept {
    if (target.kind == AnimationGraphLiveTargetKind::Window) {
        const SharedPtr<AnimationGraphWindow> window = target.window.Lock();
        // 미리 보기의 역할은 메시를 바꾸면 달라진다. 고른 자리는 그대로다. 바깥 그래프는 늘 주
        // 그래프다.
        const bool usesOuter = window && !window->TracedPlace().isOutermost;
        const SkeletalMeshGraphRole role =
            target.isInside && usesOuter ? SkeletalMeshGraphRole::Main : target.role;
        const bool isReached =
            window &&
            window->VisitPreview(Visitor::CreateLambda(
                [&visitor, role](SkeletalMeshComponent& mesh, SkeletalMeshGraphRole) noexcept {
                    visitor.Execute(mesh, role);
                }));
        return isReached ? Reach::Reached : Reach::Gone;
    }

    ShellTryoutHost* const host = TryoutOf(args_);
    if (host == nullptr) {
        return Reach::Gone;
    }

    bool isReached = false;
    const Result<void> ran =
        host->RunInEverySession(Delegate<void(Engine&, const ShellTryoutSession&)>::CreateLambda(
            [&visitor, &target, &isReached](Engine& engine,
                                            const ShellTryoutSession& session) noexcept {
                for (usize index = 0;
                     session.id == target.session && !isReached && index < engine.WorldCount();
                     ++index) {
                    World* const world = engine.WorldAt(index);
                    if (world == nullptr || engine.IsWorldEnding(*world) ||
                        world->IsPendingDestroy(target.component)) {
                        continue;
                    }

                    isReached = world
                                    ->With<SkeletalMeshComponent>(
                                        target.component,
                                        [&visitor, &target](SkeletalMeshComponent& mesh) noexcept {
                                            visitor.Execute(mesh, target.role);
                                        })
                                    .IsOk();
                }
            }));
    if (isReached) {
        return Reach::Reached;
    }

    // 앞의 게임을 볼 수 없으면 뒤의 게임에는 묻지 못했다.
    return !ran && ran.Error() != ErrorCode::NotReady ? Reach::Busy : Reach::Gone;
}

Optional<bool>
AnimationGraphTargetFinder::IsPaused(const AnimationGraphLiveTarget& target) const noexcept {
    if (target.kind != AnimationGraphLiveTargetKind::Tryout) {
        return Optional<bool>(false);
    }

    ShellTryoutHost* const host = TryoutOf(args_);
    Optional<bool> isPaused;
    if (host != nullptr) {
        // 닿지 못하면 비어 있다.
        (void)host->RunInEverySession(
            Delegate<void(Engine&, const ShellTryoutSession&)>::CreateLambda(
                [&isPaused, &target](Engine&, const ShellTryoutSession& session) noexcept {
                    if (session.id == target.session) {
                        isPaused = session.isPaused;
                    }
                }));
    }

    return isPaused;
}

void AnimationGraphTargetFinder::KeepPlaying(
    const AnimationGraphLiveTarget& target) const noexcept {
    const SharedPtr<AnimationGraphWindow> window = target.window.Lock();
    if (window && !window->IsReleased() && window->Preview()) {
        window->Preview()->KeepPlaying();
    }
}

void AnimationGraphTargetFinder::RequestRedraw(
    const AnimationGraphLiveTarget& target) const noexcept {
    const SharedPtr<AnimationGraphWindow> window = target.window.Lock();
    if (window && !window->IsReleased() && window->Preview()) {
        window->Preview()->RequestRedraw();
    }
}

uint32 AnimationGraphTargetFinder::LastSession() const noexcept {
    ShellTryoutHost* const host = TryoutOf(args_);
    if (host == nullptr) {
        return 0;
    }

    uint32 last = 0;
    const Result<void> ran =
        host->RunInEverySession(Delegate<void(Engine&, const ShellTryoutSession&)>::CreateLambda(
            [&last](Engine&, const ShellTryoutSession& session) noexcept {
                last = session.id > last ? session.id : last;
            }));
    return ran ? last : 0;
}

AnimationGraphTracedPlace
AnimationGraphTargetFinder::PlaceOf(const AnimationGraphLiveTarget& target) noexcept {
    AnimationGraphTracedPlace place = OwnPlace();
    place.isOutermost = false;
    place.path = target.path.View();
    const SharedPtr<AnimationGraphWindow> window = target.window.Lock();
    if (!window || !target.isInside) {
        return place;
    }

    // 그 창이 바깥 그래프를 바꿨을 수 있다.
    const StringView outer = window->TracedPlace().path;
    const StringView inner = target.InnerPath();
    Result<void> written = place_.TryAssign(outer);
    if (written && !outer.IsEmpty() && !inner.IsEmpty()) {
        written = place_.TryAppend(AnimationPathSeparator);
    }

    written = written ? place_.TryAppend(inner) : Move(written);
    // 할당에 실패하면 고른 때의 경로로 찾는다.
    place.path = written ? place_.View() : place.path;
    return place;
}

AnimationGraphTracedPlace AnimationGraphTargetFinder::OwnPlace() const noexcept {
    return args_.window->TracedPlace();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
