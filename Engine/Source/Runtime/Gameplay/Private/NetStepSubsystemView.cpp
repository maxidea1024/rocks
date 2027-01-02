#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/NetStepSubsystem.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

// NetStepSubsystem의 화면 자리다(Docs/Design/GameNetworking 9.24절). 계산은 NetStepView가 한다.
namespace rocks {
namespace {

bool IsSameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

// root 아래에서 쉬는 자리가 base인 것이, root를 drawn에 그린 것처럼 보이는 상대 변환이다.
Transform RelativeFor(const Transform& base, const NetViewPlace& root, const Vec3d& scale,
                      const NetViewPlace& drawn) noexcept {
    if (drawn == root) {
        return base;
    }

    const Quatd back = root.rotation.Conjugate();
    const Vec3d offset =
        drawn.location - root.location + drawn.rotation.RotateVector(scale * base.translation);
    Transform relative = base;
    relative.translation = back.RotateVector(offset) / scale;
    // 크기가 먼저 곱해지므로, 뒤집힌 축이 있으면 루트 아래에서 본 회전의 방향도 뒤집힌다. 축마다
    // 크기가 다르면 회전은 어림이다.
    Quatd turn = back * drawn.rotation;
    const Vec3d signs(scale.x < 0.0 ? -1.0 : 1.0, scale.y < 0.0 ? -1.0 : 1.0,
                      scale.z < 0.0 ? -1.0 : 1.0);
    const double mirror = signs.x * signs.y * signs.z;
    turn = Quatd(turn.x * signs.x * mirror, turn.y * signs.y * mirror, turn.z * signs.z * mirror,
                 turn.w);
    const auto rotation = (turn * base.rotation).TryNormalize();
    relative.rotation = rotation ? rotation.Value() : base.rotation;
    return relative;
}

} // namespace

Optional<NetStepSubsystem::RootState>
NetStepSubsystem::ReadRoot(ObjectHandle actor) const noexcept {
    const auto root = world_->With<Actor>(
        actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    const auto state = world_->With<SceneComponent>(
        root ? root.Value() : ObjectHandle{}, [](const SceneComponent& value) noexcept {
            const Transform world = value.WorldTransformOrComponents();
            return RootState{.place = {.location = world.translation, .rotation = world.rotation},
                             .scale = world.scale,
                             .speed = value.ComponentVelocity().Length(),
                             .teleports = value.TeleportCount(),
                             .isAttached = !value.Parent().IsNull()};
        });
    return state ? Optional<RootState>(state.Value()) : Optional<RootState>{};
}

ObjectHandle NetStepSubsystem::AskViewRoot(const Entry& entry) noexcept {
    ObjectHandle component;
    (void)Call(
        entry,
        [](NetSteppable& steppable, void* found) noexcept {
            *static_cast<ObjectHandle*>(found) = steppable.ViewRoot();
        },
        &component);
    return component;
}

void NetStepSubsystem::NoteTeleports() noexcept {
    for (Entry& entry : entries_) {
        const Optional<RootState> root =
            entry.shown ? ReadRoot(entry.actor) : Optional<RootState>{};
        if (root) {
            entry.shown->hasTeleported =
                entry.shown->hasTeleported || root->teleports != entry.shown->teleports;
            entry.shown->teleports = root->teleports;
        }
    }
}

void NetStepSubsystem::NoteStepBegin() noexcept {
    const bool isRepairing = events_.IsRepairing();
    for (Entry& entry : entries_) {
        // 바로잡는 동안에는 바로잡는 객체만 다시 돈다. 다른 것의 앞 자리는 그대로 맞다.
        if (!entry.shown || (isRepairing && !entry.shown->isRepaired)) {
            continue;
        }

        if (const Optional<RootState> root = ReadRoot(entry.actor)) {
            Shown& shown = *entry.shown;
            shown.view.BeginStep(root->place);
            // 다시 도는 순간이동은 이미 그린 것이다.
            shown.hasTeleported =
                shown.hasTeleported || (!isRepairing && root->teleports != shown.teleports);
            shown.teleports = root->teleports;
            shown.hasRerun = true;
        }
    }
}

void NetStepSubsystem::NoteStepEnd() noexcept {
    for (Entry& entry : entries_) {
        if (!entry.shown) {
            continue;
        }

        if (const Optional<RootState> root = ReadRoot(entry.actor)) {
            Shown& shown = *entry.shown;
            const bool hasTeleported = root->teleports != shown.teleports;
            shown.view.EndStep(root->place, !hasTeleported);
            shown.hasTeleported = shown.hasTeleported || hasTeleported;
            shown.teleports = root->teleports;
        }
    }
}

void NetStepSubsystem::CorrectViews() noexcept {
    for (Entry& entry : entries_) {
        if (!entry.shown || !entry.shown->isRepaired) {
            continue;
        }

        Shown& shown = *entry.shown;
        shown.isRepaired = false;
        if (const Optional<RootState> root = ReadRoot(entry.actor)) {
            shown.view.Correct(root->place, shown.hasRerun,
                               shown.hasRerun && root->teleports != shown.teleports, root->speed,
                               viewSettings_);
            shown.teleports = root->teleports;
        }
    }
}

Optional<Transform> NetStepSubsystem::ReadView(ObjectHandle component,
                                               ObjectHandle root) const noexcept {
    const auto relative = world_->With<SceneComponent>(
        component, [&](const SceneComponent& value) noexcept -> Optional<Transform> {
            const bool isUsable = value.Parent() == root && !value.IsAbsoluteLocation() &&
                                  !value.IsAbsoluteRotation() && !value.IsAbsoluteScale() &&
                                  value.AttachSocketName().IsEmpty() && !value.HasAnchor() &&
                                  !value.IsMovedByServer() &&
                                  value.Mobility() == ComponentMobility::Movable;
            return isUsable ? Optional<Transform>(value.RelativeTransform())
                            : Optional<Transform>{};
        });
    return relative ? relative.Value() : Optional<Transform>{};
}

void NetStepSubsystem::WriteView(ObjectHandle component, ObjectHandle root,
                                 const Transform& relative) noexcept {
    (void)world_->With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
        // 다른 것에 옮겨 붙인 것은 게임이 정한 자리에 둔다.
        if (value.Parent() == root && !IsSameTransform(value.RelativeTransform(), relative)) {
            (void)value.SetRelativeTransform(relative);
        }
    });
}

void NetStepSubsystem::ReleaseView(Entry& entry) noexcept {
    const UniquePtr<Shown> shown = Move(entry.shown);
    if (shown && world_ != nullptr) {
        WriteView(shown->component, shown->root, shown->base);
    }
}

void NetStepSubsystem::UpdateView(uint32 at, double alpha, double elapsedSeconds) noexcept {
    const ObjectHandle component = AskViewRoot(entries_[at]);
    Entry& entry = entries_[at];
    if (entry.removed || component.IsNull()) {
        ReleaseView(entry);
        return;
    }

    if (entry.shown && entry.shown->component != component) {
        ReleaseView(entry);
        return; // 다음 frame에 새것을 쓴다
    }

    const auto rootHandle = world_->With<Actor>(
        entry.actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    const Optional<RootState> root = ReadRoot(entry.actor);
    const Optional<Transform> relative =
        root ? ReadView(component, rootHandle.Value()) : Optional<Transform>{};
    if (!relative) {
        const bool isNew = entry.refusedView != component;
        entry.refusedView = component;
        if (isNew) {
            Log::Warning(LogGameplay,
                         "The ViewRoot of object #{Slot} is not smoothed. It must be a movable "
                         "component attached right below the root, without a socket, an anchor, "
                         "absolute flags or a replicated transform",
                         entry.object.slot);
        }

        ReleaseView(entry);
        return;
    }

    if (root->scale.x == 0.0 || root->scale.y == 0.0 || root->scale.z == 0.0) {
        return; // 보이지 않는다. 크기가 돌아오면 잇는다
    }

    if (!entry.shown) {
        auto made = UniquePtr<Shown>::TryMake(entries_.GetAllocator());
        if (!made) {
            return; // 다음 frame에 다시 한다
        }

        entry.shown = Move(made.Value());
        entry.shown->component = component;
        entry.shown->root = rootHandle.Value();
        entry.shown->base = *relative;
        entry.shown->teleports = root->teleports;
    }

    Shown& shown = *entry.shown;
    NetViewPlace drawn = root->place;
    if (root->isAttached) {
        shown.view.Place(root->place);
    } else {
        drawn = shown.view.Show(root->place, alpha, elapsedSeconds,
                                shown.hasTeleported || root->teleports != shown.teleports,
                                viewSettings_);
    }

    shown.hasTeleported = false;
    shown.teleports = root->teleports;
    WriteView(component, rootHandle.Value(),
              RelativeFor(shown.base, root->place, root->scale, drawn));
}

Result<void> NetStepSubsystem::RunView(World& world, const TickContext& context,
                                       void* user) noexcept {
    auto& self = *static_cast<NetStepSubsystem*>(user);
    if (world.IsDedicatedServer()) {
        return Result<void>::Success();
    }

    const double alpha = world.LastStep().interpolationAlpha;
    const auto count = static_cast<uint32>(self.entries_.Size());
    for (uint32 at = 0; at < count; ++at) {
        if (self.entries_[at].movesRoot && !self.entries_[at].removed) {
            self.UpdateView(at, alpha, context.unscaledDeltaSeconds);
        }
    }

    return Result<void>::Success();
}

Result<void> NetStepSubsystem::SetViewBase(ObjectHandle object, const Transform& base) noexcept {
    if (!base.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Entry* entry = Find(object);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->shown) {
        entry->shown->base = base;
        return Result<void>::Success();
    }

    // 아직 그린 적이 없으면 처음의 상대 변환이 곧 쉬는 자리다.
    const auto moved =
        world_->With<SceneComponent>(AskViewRoot(*entry), [&](SceneComponent& value) noexcept {
            return static_cast<bool>(value.SetRelativeTransform(base));
        });
    return moved && moved.Value() ? Result<void>::Success()
                                  : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
