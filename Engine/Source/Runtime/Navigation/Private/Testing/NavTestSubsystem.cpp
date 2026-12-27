#include "../NavigationLog.h"
#include "NavTestRun.h"

#include <Core/Move.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Navigation/Testing/NavTestSubsystem.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::NavTestSubsystem)

namespace rocks {

NavTestSubsystem::NavTestSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), runs_(allocator) {
}

NavTestSubsystem::~NavTestSubsystem() noexcept = default;

WorldSubsystemType NavTestSubsystem::Type() noexcept {
    // 같은 프레임에 붙은 tile을 보도록 내비게이션 뒤에 Tick한다.
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<NavigationWorldSubsystem>()};
    static const SubsystemKey debugDisplays[] = {SubsystemKeyOf<LineBatchSubsystem>(),
                                                 SubsystemKeyOf<DebugTextSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<NavTestSubsystem>();
    type.name = "NavTest";
    type.dependencies = Span<const SubsystemKey>(dependencies);
    type.optionalDependencies = Span<const SubsystemKey>(debugDisplays);
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<NavTestSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> NavTestSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void NavTestSubsystem::PostInitialize(World& world) noexcept {
    Result<void> added = Result<void>::Success();
    if (auto* lines = world.GetSubsystem<LineBatchSubsystem>()) {
        added = lines->AddSource(*this);
    }

    if (auto* texts = world.GetSubsystem<DebugTextSubsystem>(); texts != nullptr && added) {
        added = texts->AddSource(*this);
    }

    if (!added) {
        Log::Warning(navigation::LogNavigation, "Navigation tests will not be drawn: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

void NavTestSubsystem::PreDeinitialize(World& world) noexcept {
    if (auto* texts = world.GetSubsystem<DebugTextSubsystem>()) {
        (void)texts->RemoveSource(*this);
    }

    if (auto* lines = world.GetSubsystem<LineBatchSubsystem>()) {
        (void)lines->RemoveSource(*this);
    }

    if (auto* navigation = world.GetSubsystem<NavigationWorldSubsystem>()) {
        for (const UniquePtr<navigation::NavTestRun>& run : runs_) {
            run->Stop(*navigation);
        }
    }

    runs_.Clear();
    world_ = nullptr;
}

void NavTestSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    (void)context;
    auto* const navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    if (navigation == nullptr) {
        return;
    }

    // 짝의 자리를 견주므로 모두 읽은 뒤에 찾는다.
    for (usize index = runs_.Size(); index-- > 0;) {
        if (!runs_[index]->Read(world)) {
            runs_[index]->Stop(*navigation);
            (void)runs_.TryRemoveAt(index);
        }
    }

    const bool editing = world.Kind() == WorldKind::Editor;
    for (usize index = 0; index < runs_.Size(); ++index) {
        navigation::NavTestRun& run = *runs_[index];
        if (!editing && !run.runInGame) {
            run.Stop(*navigation);
        } else if (run.readable) {
            run.Update(world, *navigation, PartnerOf(index));
        }
    }
}

void NavTestSubsystem::Register(ObjectHandle actor) noexcept {
    if (world_ == nullptr || IndexOf(actor) < runs_.Size()) {
        return;
    }

    auto made = UniquePtr<navigation::NavTestRun>::TryMake(allocator_, allocator_, actor);
    auto pushed =
        made ? runs_.TryPushBack(Move(made.Value())) : Result<void>::Failure(made.Error());
    if (!pushed) {
        Log::Error(navigation::LogNavigation,
                   "Navigation test actor {Actor} can't run its queries: {Error}",
                   world_->GetEntityId(actor), ErrorCodeName(pushed.Error()));
    }
}

void NavTestSubsystem::Unregister(ObjectHandle actor) noexcept {
    const usize index = IndexOf(actor);
    if (world_ == nullptr || index >= runs_.Size()) {
        return;
    }

    if (auto* navigation = world_->GetSubsystem<NavigationWorldSubsystem>()) {
        runs_[index]->Stop(*navigation);
    }

    (void)runs_.TryRemoveAt(index);
}

void NavTestSubsystem::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    (void)view;
    for (const UniquePtr<navigation::NavTestRun>& run : runs_) {
        if (IsShown(*run)) {
            run->Draw(out);
        }
    }
}

void NavTestSubsystem::DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept {
    (void)view;
    auto* const navigation =
        world_ != nullptr ? world_->GetSubsystem<NavigationWorldSubsystem>() : nullptr;
    if (navigation == nullptr) {
        return;
    }

    for (const UniquePtr<navigation::NavTestRun>& run : runs_) {
        if (IsShown(*run)) {
            run->DrawText(*world_, *navigation, out);
        }
    }
}

usize NavTestSubsystem::IndexOf(ObjectHandle actor) const noexcept {
    usize index = 0;
    while (index < runs_.Size() && runs_[index]->actor != actor) {
        ++index;
    }

    return index;
}

const navigation::NavTestRun* NavTestSubsystem::PartnerOf(usize index) const noexcept {
    const navigation::NavTestRun& run = *runs_[index];
    if (!run.read.searchStart) {
        return nullptr;
    }

    if (!run.other.IsNull() && run.other != run.actor) {
        if (const usize named = IndexOf(run.other); named < runs_.Size()) {
            return runs_[named].Get();
        }
    }

    const navigation::NavTestRun* unclaimed = nullptr;
    for (const UniquePtr<navigation::NavTestRun>& candidate : runs_) {
        if (candidate.Get() == &run) {
            continue;
        }

        if (candidate->other == run.actor) {
            return candidate.Get();
        }

        if (unclaimed == nullptr && candidate->other.IsNull() && !candidate->read.searchStart) {
            unclaimed = candidate.Get();
        }
    }

    return unclaimed;
}

bool NavTestSubsystem::IsShown(const navigation::NavTestRun& run) const noexcept {
    return run.solved && !(world_->Kind() == WorldKind::Editor && run.hiddenInEditor);
}

} // namespace rocks
