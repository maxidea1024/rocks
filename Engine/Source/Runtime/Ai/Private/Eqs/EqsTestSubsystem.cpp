#include "../AiLog.h"
#include "EqsTestRun.h"

#include <Ai/Eqs/EqsTestSubsystem.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::EqsTestSubsystem)

namespace rocks {

EqsTestSubsystem::EqsTestSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), runs_(allocator) {
}

EqsTestSubsystem::~EqsTestSubsystem() noexcept = default;

WorldSubsystemType EqsTestSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<EqsTestSubsystem>();
    type.name = "EqsTest";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<EqsTestSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WorldSubsystemWithPreview;
    return type;
}

Result<void> EqsTestSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void EqsTestSubsystem::PreDeinitialize(World& world) noexcept {
    world_ = nullptr;
    for (const UniquePtr<detail::EqsTestRun>& run : runs_) {
        run->Stop(world);
    }

    runs_.Clear();
}

bool EqsTestSubsystem::WantsEditorFrame() const noexcept {
    for (const UniquePtr<detail::EqsTestRun>& run : runs_) {
        if (!run->IsClosed() && run->NeedsFrame()) {
            return true;
        }
    }

    return false;
}

void EqsTestSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    (void)context;
    ticking_ = true;
    // 도는 동안 들어온 Pawn은 다음 Tick부터다.
    const usize count = runs_.Size();
    for (usize index = 0; index < count; ++index) {
        detail::EqsTestRun& run = *runs_[index];
        if (!run.IsClosed()) {
            run.Update(world, &EqsTestSubsystem::OnQueryReady);
        }
    }

    ticking_ = false;
    RemoveClosedRuns();
}

void EqsTestSubsystem::Register(ObjectHandle pawn) noexcept {
    if (world_ == nullptr || FindRun(pawn) != nullptr) {
        return;
    }

    auto made = UniquePtr<detail::EqsTestRun>::TryMake(allocator_, allocator_, pawn);
    auto pushed =
        made ? runs_.TryPushBack(Move(made.Value())) : Result<void>::Failure(made.Error());
    if (!pushed) {
        Log::Error(LogEqs, "EQS test pawn {Actor} can't run its query: {Error}",
                   world_->GetEntityId(pawn), ErrorCodeName(pushed.Error()));
    }
}

void EqsTestSubsystem::Unregister(ObjectHandle pawn) noexcept {
    detail::EqsTestRun* const run = FindRun(pawn);
    if (world_ == nullptr || run == nullptr) {
        return;
    }

    run->Close();
    if (!ticking_) {
        RemoveClosedRuns();
    }
}

void EqsTestSubsystem::OnQueryReady(const ComponentAssetReady& ready) noexcept {
    const auto* tests = ready.world->GetSubsystem<EqsTestSubsystem>();
    detail::EqsTestRun* const run = tests != nullptr ? tests->FindRun(ready.component) : nullptr;
    if (run != nullptr) {
        run->OnQueryReady(ready);
    }
}

detail::EqsTestRun* EqsTestSubsystem::FindRun(ObjectHandle pawn) const noexcept {
    for (const UniquePtr<detail::EqsTestRun>& run : runs_) {
        if (run->Pawn() == pawn && !run->IsClosed()) {
            return run.Get();
        }
    }

    return nullptr;
}

void EqsTestSubsystem::RemoveClosedRuns() noexcept {
    for (usize index = runs_.Size(); index-- > 0;) {
        if (runs_[index]->IsClosed()) {
            runs_[index]->Stop(*world_);
            (void)runs_.TryRemoveAt(index);
        }
    }
}

} // namespace rocks
