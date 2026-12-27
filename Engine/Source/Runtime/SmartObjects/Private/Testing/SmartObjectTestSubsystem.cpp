#include "../SmartObjectDrawSource.h"
#include "../SmartObjectsLog.h"
#include "SmartObjectTestRun.h"

#include <Core/Move.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjects/Testing/SmartObjectTestSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::SmartObjectTestSubsystem)

namespace rocks {

SmartObjectTestSubsystem::SmartObjectTestSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), runs_(allocator) {
}

SmartObjectTestSubsystem::~SmartObjectTestSubsystem() noexcept = default;

WorldSubsystemType SmartObjectTestSubsystem::Type() noexcept {
    // 이동을 먼저 반영하도록 SmartObjectSubsystem 뒤에 Tick한다.
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<SmartObjectSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<SmartObjectTestSubsystem>();
    type.name = "SmartObjectTest";
    type.dependencies = Span<const SubsystemKey>(dependencies);
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<SmartObjectTestSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> SmartObjectTestSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void SmartObjectTestSubsystem::PostInitialize(World& world) noexcept {
    auto attached = detail::SmartObjectDrawSource::Attach(
        world, {}, &SmartObjectTestSubsystem::Draw, allocator_);
    if (!attached) {
        Log::Warning(LogSmartObjects, "Smart object tests will not be drawn: {Error}",
                     ErrorCodeName(attached.Error()));
        return;
    }

    drawSource_ = Move(attached.Value());
}

void SmartObjectTestSubsystem::PreDeinitialize(World&) noexcept {
    drawSource_.Reset();
    runs_.Clear();
    world_ = nullptr;
}

void SmartObjectTestSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    (void)context;
    auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
    if (objects == nullptr) {
        return;
    }

    ticking_ = true;
    // 도는 동안 들어온 Actor는 다음 Tick부터다.
    const usize count = runs_.Size();
    bool wanted = false;
    for (usize index = 0; index < count; ++index) {
        detail::SmartObjectTestRun& run = *runs_[index];
        run.closed = run.closed || !run.Read(world);
        wanted = wanted || (!run.closed && run.runsObjects);
    }

    const bool editing = world.Kind() == WorldKind::Editor;
    if (editing) {
        DriveEditor(*objects, wanted);
    }

    for (usize index = 0; index < count; ++index) {
        detail::SmartObjectTestRun& run = *runs_[index];
        if (run.closed || !run.readable) {
            continue;
        }

        if (objects->IsRunning() && (editing || run.runInGame)) {
            run.Update(world, *objects);
        } else {
            run.Reset(world);
        }
    }

    ticking_ = false;
    RemoveClosedRuns();
}

void SmartObjectTestSubsystem::DriveEditor(SmartObjectSubsystem& objects, bool wanted) noexcept {
    if (!wanted) {
        if (startedObjects_) {
            startedObjects_ = false;
            (void)objects.StopInEditor();
        }

        return;
    }

    // CVar로 껐으면 NotReady다. 켜면 다음 frame에 시작한다.
    if (!objects.IsRunning() && objects.StartInEditor()) {
        startedObjects_ = true;
    }
}

void SmartObjectTestSubsystem::Register(ObjectHandle actor) noexcept {
    if (world_ == nullptr || FindRun(actor) != nullptr) {
        return;
    }

    auto made = UniquePtr<detail::SmartObjectTestRun>::TryMake(allocator_, allocator_, actor);
    auto pushed =
        made ? runs_.TryPushBack(Move(made.Value())) : Result<void>::Failure(made.Error());
    if (!pushed) {
        Log::Error(LogSmartObjects, "Smart object test actor {Actor} can't run its tests: {Error}",
                   world_->GetEntityId(actor), ErrorCodeName(pushed.Error()));
    }
}

void SmartObjectTestSubsystem::Unregister(ObjectHandle actor) noexcept {
    detail::SmartObjectTestRun* const run = FindRun(actor);
    if (world_ == nullptr || run == nullptr) {
        return;
    }

    run->closed = true;
    if (!ticking_) {
        RemoveClosedRuns();
    }
}

void SmartObjectTestSubsystem::Draw(World& world, ObjectHandle, LineBatcher& out) noexcept {
    const auto* const driver = world.GetSubsystem<SmartObjectTestSubsystem>();
    auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
    if (driver == nullptr || objects == nullptr) {
        return;
    }

    for (const UniquePtr<detail::SmartObjectTestRun>& run : driver->runs_) {
        run->Draw(world, *objects, out);
    }
}

detail::SmartObjectTestRun* SmartObjectTestSubsystem::FindRun(ObjectHandle actor) const noexcept {
    for (const UniquePtr<detail::SmartObjectTestRun>& run : runs_) {
        if (run->actor == actor && !run->closed) {
            return run.Get();
        }
    }

    return nullptr;
}

void SmartObjectTestSubsystem::RemoveClosedRuns() noexcept {
    for (usize index = runs_.Size(); index-- > 0;) {
        if (runs_[index]->closed) {
            (void)runs_.TryRemoveAt(index);
        }
    }
}

} // namespace rocks
