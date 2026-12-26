#include "GameplayDebuggerCore.h"

#include "DebuggerRunScope.h"
#include "DrawDebuggerScreen.h"
#include "DrawReport.h"
#include "FindViewedPawn.h"
#include "GameplayDebuggerLog.h"

#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Core/Time/GameClock.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <GameplayDebugger/GameplayDebuggerCategoryState.h>
#include <GameplayDebugger/GameplayDebuggerSettings.h>
#include <Platform/Fatal.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr double SecondsPerMillisecond = 0.001;

} // namespace

GameplayDebuggerCore::GameplayDebuggerCore(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), world_(world), players_(allocator), choices_(allocator) {
}

Result<void> GameplayDebuggerCore::AddSources() noexcept {
    auto* const texts = world_.GetSubsystem<DebugTextSubsystem>();
    if (texts != nullptr) {
        if (auto added = texts->AddSource(*this); !added) {
            return added;
        }
    }

    auto* const lines = world_.GetSubsystem<LineBatchSubsystem>();
    if (lines != nullptr) {
        if (auto added = lines->AddSource(*this); !added) {
            RemoveSources();
            return added;
        }
    }

    return Result<void>::Success();
}

void GameplayDebuggerCore::RemoveSources() noexcept {
    // 더하지 못한 곳이면 NotFound다.
    if (auto* const texts = world_.GetSubsystem<DebugTextSubsystem>()) {
        (void)texts->RemoveSource(*this);
    }

    if (auto* const lines = world_.GetSubsystem<LineBatchSubsystem>()) {
        (void)lines->RemoveSource(*this);
    }
}

Result<void> GameplayDebuggerCore::Connect(GameInstance& game,
                                           const GameplayDebuggerCatalog& catalog) noexcept {
    if (game_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const GameplayDebuggerSettings* settings = GameplayDebuggerSettings::Find(world_);
    if (auto loaded = choices_.Load(settings); !loaded) {
        return loaded;
    }

    const GameplayDebuggerSettings defaults(allocator_);
    settings = settings != nullptr ? settings : &defaults;
    keys_ = DebuggerKeys::From(settings);
    holdSeconds_ = static_cast<double>(settings->holdMilliseconds) * SecondsPerMillisecond;
    maxSelectDistance_ = settings->maxSelectDistance;
    maxSelectAngle_ = static_cast<double>(settings->maxSelectAngle);
    game_ = &game;
    catalog_ = &catalog;
    return Result<void>::Success();
}

void GameplayDebuggerCore::Disconnect() noexcept {
    if (game_ == nullptr) {
        return;
    }

    if (isRunning_) {
        platform::Fatal("A gameplay debugger category disconnected the debugger that calls it");
    }

    const DebuggerRunScope scope(isRunning_);
    for (const UniquePtr<DebuggerPlayer>& player : players_) {
        RestoreScreen(*player);
        RemoveInterceptor(player->controller);
    }

    players_.Clear();
    choices_.Flush(world_.Settings());
    game_ = nullptr;
    catalog_ = nullptr;
}

void GameplayDebuggerCore::OnTick(double unscaledDeltaSeconds) noexcept {
    if (game_ == nullptr) {
        return;
    }

    const DebuggerRunScope scope(isRunning_);
    SyncPlayers();
    for (const UniquePtr<DebuggerPlayer>& player : players_) {
        player->CheckTarget(world_);
        player->camera.Tick(world_, player->controller, player->Target(), unscaledDeltaSeconds);
        if (player->IsActive() || !player->input.Requests().IsEmpty()) {
            ReadViewPoint(*player);
        }

        for (const DebuggerRequest& request : player->input.Requests()) {
            Run(*player, request);
        }

        player->input.ClearRequests();
        if (player->IsActive()) {
            player->Collect(world_, world_.Clock().UnscaledTimeSeconds());
        }
    }

    choices_.Save(world_.Settings());
}

void GameplayDebuggerCore::SyncPlayers() noexcept {
    const uint32 count = game_->LocalPlayerCount();
    for (usize at = players_.Size(); at > 0; --at) {
        bool isPresent = false;
        for (uint32 index = 0; index < count; ++index) {
            isPresent = isPresent || game_->LocalPlayerAt(index) == players_[at - 1]->LocalPlayer();
        }

        if (!isPresent) {
            RestoreScreen(*players_[at - 1]);
            RemoveInterceptor(players_[at - 1]->controller);
            (void)players_.TryRemoveAt(at - 1);
        }
    }

    for (uint32 index = 0; index < count; ++index) {
        const ObjectHandle local = game_->LocalPlayerAt(index);
        usize at = 0;
        while (at < players_.Size() && players_[at]->LocalPlayer() != local) {
            ++at;
        }

        if (at == players_.Size()) {
            // 만들지 못하면 다음 프레임에 다시 한다.
            auto made = UniquePtr<DebuggerPlayer>::TryMake(allocator_, allocator_, local);
            if (!made || !players_.TryPushBack(Move(made.Value()))) {
                return;
            }

            players_[at]->input.SetKeys(keys_);
        }

        players_[at]->index = index;
        SyncController(*players_[at]);
    }
}

void GameplayDebuggerCore::SyncController(DebuggerPlayer& player) noexcept {
    const auto found =
        game_->WithLocalPlayer(player.LocalPlayer(), [](LocalPlayer& local) noexcept {
            return local.PlayerControllerHandle();
        });
    if (!found || found.Value() == player.controller) {
        return;
    }

    RemoveInterceptor(player.controller);
    player.camera.Leave(world_, player.controller);
    player.gameUi.Leave(world_, player.controller);
    player.controller = {};
    if (found.Value().IsNull()) {
        return;
    }

    const auto added =
        world_.With<PlayerController>(found.Value(), [&](PlayerController& controller) noexcept {
            const auto result = controller.AddInputInterceptor(*this);
            return result.IsOk() || result.Error() == ErrorCode::AlreadyExists;
        });
    // 더하지 못하면 다음 프레임에 다시 한다.
    if (added && added.Value()) {
        player.controller = found.Value();
        player.gameUi.Apply(world_, player.controller);
    }
}

void GameplayDebuggerCore::RemoveInterceptor(ObjectHandle controller) noexcept {
    if (controller.IsNull()) {
        return;
    }

    // 이미 사라진 PlayerController면 뺄 것도 없다.
    const auto removed =
        world_.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
            const auto result = value.RemoveInputInterceptor(*this);
            return result ? ErrorCode::None : result.Error();
        });
    if (removed && removed.Value() != ErrorCode::None && removed.Value() != ErrorCode::NotFound) {
        // 남으면 PlayerController가 사라진 디버거를 부른다.
        Log::Error(LogGameplayDebugger,
                   "The gameplay debugger could not leave a player controller: {Error}",
                   ErrorCodeName(removed.Value()));
    }
}

void GameplayDebuggerCore::ReadViewPoint(DebuggerPlayer& player) noexcept {
    player.pawn = {};
    // 볼 자리가 없으면 앞의 시점을 그대로 둔다.
    (void)world_.With<PlayerController>(player.controller, [&](PlayerController& value) noexcept {
        player.pawn = value.PawnHandle();
        player.isGameUiHidden = value.IsGameUiHidden();
        Rotator<double> rotation;
        if (value.PlayerViewPoint(player.viewLocation, rotation)) {
            player.viewDirection = rotation.Vector();
        }
    });
    if (player.camera.IsOn()) {
        player.viewLocation = player.camera.Camera().Location();
        player.viewDirection = player.camera.Camera().Rotation().Vector();
    }
}

void GameplayDebuggerCore::RestoreScreen(DebuggerPlayer& player) noexcept {
    player.camera.Stop(world_, player.controller);
    player.gameUi.Reset(world_, player.controller);
}

void GameplayDebuggerCore::Deactivate(DebuggerPlayer& player) noexcept {
    RestoreScreen(player);
    player.SetActive(false);
}

Result<DebuggerPlayer*> GameplayDebuggerCore::EditPlayer(uint32 player) noexcept {
    using Found = Result<DebuggerPlayer*>;
    if (isRunning_) {
        return Found::Failure(ErrorCode::WrongContext);
    }

    if (game_ == nullptr) {
        return Found::Failure(ErrorCode::NotReady);
    }

    const DebuggerRunScope scope(isRunning_);
    SyncPlayers();
    for (const UniquePtr<DebuggerPlayer>& candidate : players_) {
        if (candidate->index == player) {
            candidate->CheckTarget(world_);
            ReadViewPoint(*candidate);
            return Found::Success(candidate.Get());
        }
    }

    return Found::Failure(player < game_->LocalPlayerCount() ? ErrorCode::OutOfMemory
                                                             : ErrorCode::NotFound);
}

bool GameplayDebuggerCore::IsGameUiHidden(uint32 player) const noexcept {
    const DebuggerPlayer* const found = FindPlayer(player);
    if (found == nullptr) {
        return false;
    }

    const auto hidden = world_.With<PlayerController>(
        found->controller, [](PlayerController& value) noexcept { return value.IsGameUiHidden(); });
    return hidden && hidden.Value();
}

const DebuggerPlayer* GameplayDebuggerCore::FindPlayer(uint32 player) const noexcept {
    for (const UniquePtr<DebuggerPlayer>& candidate : players_) {
        if (candidate->index == player) {
            return candidate.Get();
        }
    }

    return nullptr;
}

Result<void> GameplayDebuggerCore::SetActive(uint32 player, bool isActive) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const DebuggerRunScope scope(isRunning_);
    DebuggerPlayer& value = *found.Value();
    if (isActive) {
        return Activate(value, DebuggerSelection::ViewedPawn);
    }

    Deactivate(value);
    return Result<void>::Success();
}

Result<void> GameplayDebuggerCore::Activate(DebuggerPlayer& player,
                                            DebuggerSelection selection) noexcept {
    if (player.IsActive()) {
        return Result<void>::Success();
    }

    if (auto prepared = player.Prepare(*catalog_, keys_, choices_); !prepared) {
        return prepared;
    }

    player.SetActive(true);
    if (selection == DebuggerSelection::Keep) {
        return Result<void>::Success();
    }

    ObjectHandle picked;
    if (selection == DebuggerSelection::ViewedPawn) {
        picked = PickViewedPawn(player);
    }

    if (picked.IsNull()) {
        picked = PickOwnPawn(player);
    }

    if (picked.IsNull()) {
        player.SetTarget(world_, {});
    }

    return Result<void>::Success();
}

Result<void> GameplayDebuggerCore::SetTarget(uint32 player, ObjectHandle actor) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!actor.IsNull()) {
        const Result<ActorState> state = world_.GetActorState(actor);
        if (!state || state.Value() == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const DebuggerRunScope scope(isRunning_);
    found.Value()->SetTarget(world_, actor);
    return Result<void>::Success();
}

Result<ObjectHandle> GameplayDebuggerCore::SelectViewedPawn(uint32 player) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<ObjectHandle>::Failure(found.Error());
    }

    const DebuggerRunScope scope(isRunning_);
    return Result<ObjectHandle>::Success(PickViewedPawn(*found.Value()));
}

Result<ObjectHandle> GameplayDebuggerCore::SelectOwnPawn(uint32 player) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<ObjectHandle>::Failure(found.Error());
    }

    const DebuggerRunScope scope(isRunning_);
    const ObjectHandle target = PickOwnPawn(*found.Value());
    return target.IsNull() ? Result<ObjectHandle>::Failure(ErrorCode::NotFound)
                           : Result<ObjectHandle>::Success(target);
}

ObjectHandle GameplayDebuggerCore::PickViewedPawn(DebuggerPlayer& player) noexcept {
    if (player.controller.IsNull()) {
        return {};
    }

    ViewedPawnQuery query;
    query.location = player.viewLocation;
    query.direction = player.viewDirection;
    query.maxDistance = maxSelectDistance_;
    query.maxAngleDegrees = maxSelectAngle_;
    query.ownPawn = OwnPawn(player);
    const ObjectHandle pawn = FindViewedPawn(world_, query);
    if (!pawn.IsNull()) {
        player.SetTarget(world_, pawn);
    }

    return pawn;
}

ObjectHandle GameplayDebuggerCore::PickOwnPawn(DebuggerPlayer& player) noexcept {
    const ObjectHandle pawn = OwnPawn(player);
    const ObjectHandle target = pawn.IsNull() ? player.controller : pawn;
    if (!target.IsNull()) {
        player.SetTarget(world_, target);
    }

    return target;
}

ObjectHandle GameplayDebuggerCore::OwnPawn(const DebuggerPlayer& player) noexcept {
    const auto pawn = world_.With<PlayerController>(
        player.controller, [](PlayerController& value) noexcept { return value.PawnHandle(); });
    return pawn ? pawn.Value() : ObjectHandle();
}

Result<void> GameplayDebuggerCore::SetCategoryEnabled(uint32 player, StringView category,
                                                      bool isEnabled) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const DebuggerRunScope scope(isRunning_);
    DebuggerPlayer& value = *found.Value();
    if (auto prepared = value.Prepare(*catalog_, keys_, choices_); !prepared) {
        return prepared;
    }

    const usize index = value.FindCategory(category);
    return index < value.Categories().Size() ? EnableCategory(value, index, isEnabled)
                                             : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> GameplayDebuggerCore::EnableCategory(DebuggerPlayer& player, usize category,
                                                  bool isEnabled) noexcept {
    if (auto chosen = choices_.Set(player.Categories()[category].type, isEnabled); !chosen) {
        return chosen;
    }

    player.SetCategoryEnabled(category, isEnabled);
    return Result<void>::Success();
}

Result<void> GameplayDebuggerCore::SetCameraEnabled(uint32 player, bool isEnabled) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const DebuggerRunScope scope(isRunning_);
    return found.Value()->IsActive() ? EnableCamera(*found.Value(), isEnabled)
                                     : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> GameplayDebuggerCore::EnableCamera(DebuggerPlayer& player, bool isEnabled) noexcept {
    if (isEnabled) {
        if (auto started = player.camera.Start(world_, player.controller); !started) {
            return started;
        }
    } else {
        player.camera.Stop(world_, player.controller);
    }

    ReadViewPoint(player);
    return Result<void>::Success();
}

Result<void> GameplayDebuggerCore::SetGameUiHidden(uint32 player, bool isHidden) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const DebuggerRunScope scope(isRunning_);
    if (!found.Value()->IsActive()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    HideGameUi(*found.Value(), isHidden);
    return Result<void>::Success();
}

void GameplayDebuggerCore::HideGameUi(DebuggerPlayer& player, bool isHidden) noexcept {
    player.gameUi.SetHidden(world_, player.controller, isHidden);
    ReadViewPoint(player);
}

Result<void> GameplayDebuggerCore::Categories(uint32 player,
                                              Array<GameplayDebuggerCategoryState>& out) noexcept {
    auto found = EditPlayer(player);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const DebuggerRunScope scope(isRunning_);
    DebuggerPlayer& value = *found.Value();
    if (auto prepared = value.Prepare(*catalog_, keys_, choices_); !prepared) {
        return prepared;
    }

    const Span<const DebuggerCategory> categories = value.Categories();
    if (auto reserved = out.TryEnsureCapacity(out.Size() + categories.Size()); !reserved) {
        return reserved;
    }

    for (const DebuggerCategory& category : categories) {
        const GameplayDebuggerCategoryState state{category.type.name, category.slot,
                                                  category.isEnabled, category.type.keys};
        // 자리를 잡아 두었으므로 실패하지 않는다.
        (void)out.TryPushBack(state);
    }

    return Result<void>::Success();
}

void GameplayDebuggerCore::Run(DebuggerPlayer& player, const DebuggerRequest& request) noexcept {
    const bool toggles = request.kind == DebuggerRequestKind::Toggle ||
                         request.kind == DebuggerRequestKind::ToggleOwn;
    const bool selects = request.kind == DebuggerRequestKind::SelectViewed ||
                         request.kind == DebuggerRequestKind::SelectOwn;
    if (!player.IsActive()) {
        if (!toggles && !selects) {
            return;
        }

        const DebuggerSelection selection =
            request.kind == DebuggerRequestKind::Toggle      ? DebuggerSelection::ViewedPawn
            : request.kind == DebuggerRequestKind::ToggleOwn ? DebuggerSelection::OwnPawn
                                                             : DebuggerSelection::Keep;
        if (auto activated = Activate(player, selection); !activated) {
            Log::Error(LogGameplayDebugger, "The gameplay debugger could not be opened: {Error}",
                       ErrorCodeName(activated.Error()));
            return;
        }

        if (toggles) {
            return;
        }
    }

    switch (request.kind) {
    case DebuggerRequestKind::Toggle:
    case DebuggerRequestKind::ToggleOwn:
        Deactivate(player);
        break;
    case DebuggerRequestKind::SelectViewed:
        (void)PickViewedPawn(player);
        break;
    case DebuggerRequestKind::SelectOwn:
        (void)PickOwnPawn(player);
        break;
    case DebuggerRequestKind::NextRow:
        player.MoveRow(true);
        break;
    case DebuggerRequestKind::PreviousRow:
        player.MoveRow(false);
        break;
    case DebuggerRequestKind::ToggleCamera:
        if (auto changed = EnableCamera(player, !player.camera.IsOn()); !changed) {
            Log::Warning(LogGameplayDebugger, "The free camera could not be started: {Error}",
                         ErrorCodeName(changed.Error()));
        }

        break;
    case DebuggerRequestKind::ToggleGameUi:
        HideGameUi(player, !player.isGameUiHidden);
        break;
    case DebuggerRequestKind::Slot: {
        const usize category = player.FindSlot(request.index);
        if (category < player.Categories().Size()) {
            // 메모리가 모자라면 상태가 그대로다. 다시 누르면 된다.
            (void)EnableCategory(player, category, !player.Categories()[category].isEnabled);
        }

        break;
    }
    case DebuggerRequestKind::CategoryKey:
        player.PressKey(world_, request.index);
        break;
    }
}

void GameplayDebuggerCore::OnPlayerInput(PlayerController& player,
                                         input::InputState& input) noexcept {
    for (const UniquePtr<DebuggerPlayer>& candidate : players_) {
        if (candidate->controller == player.Handle()) {
            candidate->input.Read(input, world_.Clock().UnscaledTimeSeconds(), holdSeconds_,
                                  candidate->IsActive(), candidate->Bindings());
            // 디버거와 항목의 키는 위에서 숨겼다. 나머지를 카메라가 쓴다.
            candidate->camera.ReadInput(input, player.InputGamepad());
        }
    }
}

void GameplayDebuggerCore::DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept {
    const DebuggerPlayer* const player = FindPlayer(view.player);
    if (player != nullptr && player->IsActive()) {
        DrawDebuggerScreen(*player, keys_, world_.Clock().GameTimeSeconds(), out);
    }
}

void GameplayDebuggerCore::DrawDebug(const DebugDrawView&, LineBatcher& out) noexcept {
    for (const UniquePtr<DebuggerPlayer>& player : players_) {
        if (!player->IsActive()) {
            continue;
        }

        player->camera.DrawGameCamera(world_, player->controller, out);
        for (const DebuggerCategory& category : player->Categories()) {
            if (category.isEnabled) {
                DrawShapes(*category.report, out);
            }
        }
    }
}

} // namespace rocks::detail
