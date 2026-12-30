#include <GameplayDebugger/GameplayDebuggerSubsystem.h>

#include "GameplayDebuggerCore.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/TickScheduler.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameplayDebuggerSubsystem)

namespace rocks {

namespace {

bool GameplayDebuggerShouldCreate(const void* owner) noexcept {
#if ROCKS_DEBUG_DRAWING
    return WorldSubsystemGameOnly(owner);
#else
    static_cast<void>(owner);
    return false;
#endif
}

} // namespace

GameplayDebuggerSubsystem::GameplayDebuggerSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

GameplayDebuggerSubsystem::~GameplayDebuggerSubsystem() noexcept = default;

WorldSubsystemType GameplayDebuggerSubsystem::Type() noexcept {
    // 그리기 공급자를 더하므로 두 Subsystem보다 늦게 만들고 먼저 지운다.
    static const SubsystemKey drawing[] = {SubsystemKeyOf<DebugTextSubsystem>(),
                                           SubsystemKeyOf<LineBatchSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<GameplayDebuggerSubsystem>();
    type.name = "GameplayDebugger";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<GameplayDebuggerSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.optionalDependencies = drawing;
    type.shouldCreate = &GameplayDebuggerShouldCreate;
    return type;
}

Result<void> GameplayDebuggerSubsystem::Initialize(World& world) noexcept {
    auto made = UniquePtr<detail::GameplayDebuggerCore>::TryMake(allocator_, allocator_, world);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto added = made.Value()->AddSources(); !added) {
        return added;
    }

    core_ = Move(made.Value());
    return Result<void>::Success();
}

void GameplayDebuggerSubsystem::Deinitialize(World&) noexcept {
    if (core_) {
        core_->Disconnect();
        core_->RemoveSources();
        core_.Reset();
    }
}

void GameplayDebuggerSubsystem::OnTick(World&, const TickContext& context) noexcept {
    core_->OnTick(context.unscaledDeltaSeconds);
}

Result<void> GameplayDebuggerSubsystem::Connect(GameInstance& game,
                                                const GameplayDebuggerCatalog& catalog) noexcept {
    return core_ ? core_->Connect(game, catalog) : Result<void>::Failure(ErrorCode::NotReady);
}

void GameplayDebuggerSubsystem::Disconnect() noexcept {
    if (core_) {
        core_->Disconnect();
    }
}

Result<void> GameplayDebuggerSubsystem::SetActive(uint32 player, bool isActive) noexcept {
    return core_ ? core_->SetActive(player, isActive) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> GameplayDebuggerSubsystem::SetTarget(uint32 player, ObjectHandle actor) noexcept {
    return core_ ? core_->SetTarget(player, actor) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<ObjectHandle> GameplayDebuggerSubsystem::SelectViewedPawn(uint32 player) noexcept {
    return core_ ? core_->SelectViewedPawn(player)
                 : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
}

Result<ObjectHandle> GameplayDebuggerSubsystem::SelectOwnPawn(uint32 player) noexcept {
    return core_ ? core_->SelectOwnPawn(player)
                 : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
}

Result<void> GameplayDebuggerSubsystem::SetCategoryEnabled(uint32 player, StringView category,
                                                           bool isEnabled) noexcept {
    return core_ ? core_->SetCategoryEnabled(player, category, isEnabled)
                 : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void>
GameplayDebuggerSubsystem::Categories(uint32 player,
                                      Array<GameplayDebuggerCategoryState>& out) noexcept {
    return core_ ? core_->Categories(player, out) : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> GameplayDebuggerSubsystem::SetCameraEnabled(uint32 player, bool isEnabled) noexcept {
    return core_ ? core_->SetCameraEnabled(player, isEnabled)
                 : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> GameplayDebuggerSubsystem::SetGameUiHidden(uint32 player, bool isHidden) noexcept {
    return core_ ? core_->SetGameUiHidden(player, isHidden)
                 : Result<void>::Failure(ErrorCode::NotReady);
}

bool GameplayDebuggerSubsystem::IsCameraEnabled(uint32 player) const noexcept {
    const detail::DebuggerPlayer* const found = core_ ? core_->FindPlayer(player) : nullptr;
    return found != nullptr && found->camera.IsOn();
}

bool GameplayDebuggerSubsystem::IsGameUiHidden(uint32 player) const noexcept {
    return core_ && core_->IsGameUiHidden(player);
}

bool GameplayDebuggerSubsystem::IsActive(uint32 player) const noexcept {
    const detail::DebuggerPlayer* const found = core_ ? core_->FindPlayer(player) : nullptr;
    return found != nullptr && found->IsActive();
}

ObjectHandle GameplayDebuggerSubsystem::Target(uint32 player) const noexcept {
    const detail::DebuggerPlayer* const found = core_ ? core_->FindPlayer(player) : nullptr;
    return found != nullptr ? found->Target() : ObjectHandle();
}

const GameplayDebuggerReport*
GameplayDebuggerSubsystem::FindReport(uint32 player, StringView category) const noexcept {
    const detail::DebuggerPlayer* const found = core_ ? core_->FindPlayer(player) : nullptr;
    if (found == nullptr || !found->IsActive()) {
        return nullptr;
    }

    const usize index = found->FindCategory(category);
    const Span<const detail::DebuggerCategory> categories = found->Categories();
    return index < categories.Size() && categories[index].isEnabled ? categories[index].report.Get()
                                                                    : nullptr;
}

} // namespace rocks
