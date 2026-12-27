#include <UiWorld/GameViewportUiSubsystem.h>

#include "WidgetTextShaper.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Time/GameClock.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Gameplay/GameInstance.h>
#include <UiCore/UiClock.h>
#include <UiCore/UiClockSource.h>
#include <UiFramework/Text/TextShaper.h>
#include <World/World.h>

#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameViewportUiSubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogGameViewportSubsystem{"UiWorld"};

// 떼는 동안 표시를 켜고 끝나면 앞 값으로 되돌린다(겹친 떼기 — 플레이어 제거 hook 안의 Detach).
class GameViewportDetachingScope final {
public:
    explicit GameViewportDetachingScope(bool& flag) noexcept : flag_(flag), previous_(flag) {
        flag_ = true;
    }

    ~GameViewportDetachingScope() noexcept {
        flag_ = previous_;
    }

    GameViewportDetachingScope(const GameViewportDetachingScope&) = delete;
    GameViewportDetachingScope& operator=(const GameViewportDetachingScope&) = delete;

private:
    bool& flag_;
    bool previous_;
};

// UI 애니메이션의 Game·GameUndilated 시계 소스다(53.6.1절 4항). Subsystem이 정한 GameInstance의
// CurrentWorld 시계를 읽어 지난번 읽은 뒤 늘어난 만큼 누적한다. 같은 프레임에 여러 재생이 읽어도
// 둘째부터는 늘어난 것이 없어 값이 같다. World가 없으면 게임 시간이 흐르지 않으므로 누적값에
// 머문다. World가 바뀐 첫 읽기는 새 시계를 기준점으로 잡고 늘리지 않는다(새 World는 0부터다).
class GameViewportClockSource final : public ui::UiClockSource {
public:
    GameViewportClockSource(const GameViewportUiSubsystem& owner, bool undilated) noexcept
        : owner_(owner), undilated_(undilated) {
    }

    double Seconds() const noexcept override {
        const GameInstance* instance = owner_.ClockInstance();
        const World* world = instance != nullptr ? instance->CurrentWorld() : nullptr;
        if (world == nullptr) {
            world_ = nullptr;
            return accumulated_;
        }

        const GameClock& clock = world->Clock();
        const double raw = undilated_ ? clock.UnscaledTimeSeconds() : clock.GameTimeSeconds();
        if (world != world_) {
            world_ = world;
            raw_ = raw;
            return accumulated_;
        }

        const double delta = raw - raw_;
        raw_ = raw;
        // GameUndilated는 pause 중 흐른 unscaled 시간을 버린다(읽는 순간의 pause 상태로 가른다).
        if (delta > 0.0 && (!undilated_ || !clock.IsPaused())) {
            accumulated_ += delta;
        }

        return accumulated_;
    }

private:
    const GameViewportUiSubsystem& owner_;
    bool undilated_;
    mutable const World* world_ = nullptr;
    mutable double raw_ = 0.0;
    mutable double accumulated_ = 0.0;
};

} // namespace

// 테이블 묶음이다. Subsystem은 기본 생성자로 만들어지므로 Initialize가 엔진 allocator로 만든다.
struct GameViewportUiSubsystem::State {
    struct Entry {
        ObjectHandle widget;
        // 빈 handle이면 전체 화면 canvas다.
        ObjectHandle player;
        World* world = nullptr;
        bool autoRemove = true;
    };

    explicit State(Allocator& allocator) noexcept
        : allocator(allocator), entries(allocator), players(allocator), playerAdded(allocator),
          playerRemoved(allocator) {
    }

    Allocator& allocator;
    Array<Entry> entries;
    // 알려진 플레이어다(PlayerScreenUi가 알린 순서 — Attach가 이 순서로 layer를 만든다).
    Array<ObjectHandle> players;
    MulticastDelegate<void(ObjectHandle)> playerAdded;
    MulticastDelegate<void(ObjectHandle)> playerRemoved;
    // 붙은 창 Application에 거는 Game·GameUndilated 시계 소스다(SyncClockSources).
    SharedPtr<ui::UiClockSource> gameClock;
    SharedPtr<ui::UiClockSource> undilatedClock;
};

GameViewportUiSubsystem::GameViewportUiSubsystem() noexcept = default;

GameViewportUiSubsystem::~GameViewportUiSubsystem() noexcept = default;

Result<void> GameViewportUiSubsystem::Initialize(Engine& engine) noexcept {
    auto state = UniquePtr<State>::TryMake(engine.GetAllocator(), engine.GetAllocator());
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    Allocator& allocator = engine.GetAllocator();
    auto gameClock = SharedPtr<GameViewportClockSource>::TryMake(allocator, *this, false);
    if (!gameClock) {
        return Result<void>::Failure(gameClock.Error());
    }

    auto undilatedClock = SharedPtr<GameViewportClockSource>::TryMake(allocator, *this, true);
    if (!undilatedClock) {
        return Result<void>::Failure(undilatedClock.Error());
    }

    state.Value()->gameClock = Move(gameClock.Value());
    state.Value()->undilatedClock = Move(undilatedClock.Value());
    engine_ = &engine;
    state_ = Move(state.Value());
    return Result<void>::Success();
}

void GameViewportUiSubsystem::Deinitialize(Engine&) noexcept {
    Detach();
    textShaper_.Reset();
    state_.Reset();
    engine_ = nullptr;
}

void GameViewportUiSubsystem::OnWorldDestroyed(Engine&, World& world) noexcept {
    if (!state_) {
        return;
    }

    RemoveWidgetsWhere([&world](const State::Entry& entry) noexcept {
        return entry.world == &world && entry.autoRemove;
    });
    // 끈 slot은 남기고 포인터만 지운다(주소 재사용에 안전).
    for (auto& entry : state_->entries) {
        if (entry.world == &world) {
            entry.world = nullptr;
        }
    }
}

Result<void> GameViewportUiSubsystem::Attach(GameViewportUi& viewport) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (viewport_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (usize index = 0; index < state_->players.Size(); ++index) {
        auto layer = viewport.AddPlayerLayer(state_->players[index]);
        if (!layer) {
            for (usize undo = 0; undo < index; ++undo) {
                (void)viewport.RemovePlayerLayer(state_->players[undo]);
            }

            return Result<void>::Failure(layer.Error());
        }
    }

    viewport_ = &viewport;
    viewport.attachedTo_ = this;
    ++attachGeneration_;
    SyncClockSources();
    return Result<void>::Success();
}

void GameViewportUiSubsystem::Detach() noexcept {
    if (viewport_ == nullptr || !state_) {
        return;
    }

    // 떼는 동안 해체 통지 hook이 다시 붙이지 못하게 한다(51.5절 수명).
    GameViewportDetachingScope detaching(detaching_);
    RemoveWidgetsWhere([](const State::Entry&) noexcept { return true; });
    for (const ObjectHandle player : state_->players) {
        if (auto removed = viewport_->RemovePlayerLayer(player); !removed) {
            Log::Warning(LogGameViewportSubsystem,
                         "Could not remove a player layer while detaching the game viewport: "
                         "{Error}",
                         ErrorCodeName(removed.Error()));
        }
    }

    // 창 Application이 이 Subsystem보다 오래 살 수 있으므로 소스를 떼고 놓는다.
    (void)viewport_->App().SetClockSource(ui::UiClock::Game, {});
    (void)viewport_->App().SetClockSource(ui::UiClock::GameUndilated, {});

    viewport_->attachedTo_ = nullptr;
    viewport_ = nullptr;
    ++attachGeneration_;
}

GameViewportUi* GameViewportUiSubsystem::Viewport() const noexcept {
    return viewport_;
}

ObjectRegistry* GameViewportUiSubsystem::Objects() const noexcept {
    return engine_ != nullptr ? &engine_->Objects() : nullptr;
}

void GameViewportUiSubsystem::SetInputAssets(AssetManager* assets) noexcept {
    inputAssets_ = assets;
}

void GameViewportUiSubsystem::SetViewModelCollection(ObjectHandle collection) noexcept {
    viewModelCollection_ = collection;
}

ObjectHandle GameViewportUiSubsystem::ViewModelCollection() const noexcept {
    return viewModelCollection_;
}

void GameViewportUiSubsystem::SetTextShaper(SharedPtr<ui::TextShaper> shaper) noexcept {
    textShaper_ = Move(shaper);
}

const SharedPtr<ui::TextShaper>& GameViewportUiSubsystem::TextShaper() const noexcept {
    return textShaper_;
}

void GameViewportUiSubsystem::SetClockInstance(GameInstance* instance) noexcept {
    clockInstance_ = instance;
    SyncClockSources();
}

GameInstance* GameViewportUiSubsystem::ClockInstance() const noexcept {
    return clockInstance_;
}

void GameViewportUiSubsystem::SyncClockSources() noexcept {
    if (viewport_ == nullptr || !state_) {
        return;
    }

    const bool active = clockInstance_ != nullptr;
    auto apply = [this, active](ui::UiClock clock,
                                const SharedPtr<ui::UiClockSource>& source) noexcept {
        auto set = viewport_->App().SetClockSource(clock, active ? source
                                                                 : SharedPtr<ui::UiClockSource>{});
        if (!set) {
            Log::Warning(
                LogGameViewportSubsystem,
                "Could not set a game UI clock source on the viewport application: {Error}",
                ErrorCodeName(set.Error()));
        }
    };
    apply(ui::UiClock::Game, state_->gameClock);
    apply(ui::UiClock::GameUndilated, state_->undilatedClock);
}

AssetManager* GameViewportUiSubsystem::InputAssets() const noexcept {
    if (inputAssets_ != nullptr) {
        return inputAssets_;
    }

    EngineAssetsSubsystem* engineAssets =
        engine_ != nullptr ? engine_->GetSubsystem<EngineAssetsSubsystem>() : nullptr;
    return engineAssets != nullptr ? &engineAssets->Manager() : nullptr;
}

uint64 GameViewportUiSubsystem::AttachGeneration() const noexcept {
    return attachGeneration_;
}

Result<void> GameViewportUiSubsystem::AddWidget(ObjectHandle widget,
                                                const GameViewportWidgetSlot& slot) noexcept {
    return AddEntry(widget, {}, slot);
}

Result<void>
GameViewportUiSubsystem::AddWidgetForPlayer(ObjectHandle widget, ObjectHandle player,
                                            const GameViewportWidgetSlot& slot) noexcept {
    if (player.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AddEntry(widget, player, slot);
}

Result<void> GameViewportUiSubsystem::AddEntry(ObjectHandle widget, ObjectHandle player,
                                               const GameViewportWidgetSlot& slot) noexcept {
    if (!state_ || viewport_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (detaching_) {
        Log::Warning(LogGameViewportSubsystem,
                     "A widget cannot be added to the game viewport while it detaches widgets");
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (widget.IsNull() || (slot.autoRemoveOnWorldDestroyed && slot.world == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsWidgetAdded(widget)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const SharedPtr<ui::AnchorCanvas> layer =
        player.IsNull() ? viewport_->FullScreenLayer() : viewport_->PlayerLayer(player);
    if (!layer) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ObjectRegistry& objects = engine_->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = objects.ResolveForWrite<ui::UserWidget>(access, widget);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto& screen = *borrowed.Value().Get().Value();
    // 소유 플레이어 규칙(51.5절): 없으면 이 플레이어로 정하고, 다르면 거절한다. 실패하면 되돌린다.
    bool ownerSet = false;
    if (!player.IsNull()) {
        const ObjectHandle owner = screen.OwningPlayer();
        if (!owner.IsNull() && owner != player) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (owner.IsNull()) {
            if (auto set = screen.SetOwningPlayer(objects, player); !set) {
                return set;
            }

            ownerSet = true;
        }
    }

    // 전역 ViewModel 모음도 같은 규칙으로 없을 때만 준다(53.5.1절 10항).
    const bool collectionSet =
        screen.ViewModelCollectionHandle().IsNull() && !viewModelCollection_.IsNull();
    if (collectionSet) {
        screen.SetViewModelCollection(viewModelCollection_);
    }

    const auto undoOwner = [&]() noexcept {
        if (ownerSet) {
            (void)screen.SetOwningPlayer(objects, {});
        }

        if (collectionSet) {
            screen.SetViewModelCollection({});
        }
    };
    if (auto reserved = state_->entries.TryReserve(state_->entries.Size() + 1); !reserved) {
        undoOwner();
        return reserved;
    }

    // 글꼴 서비스도 화면이 스스로 정하지 않았을 때만 준다(AudioSystem 3.59.4절).
    if (auto shaped = ui::ProvideTextShaper(objects, screen, textShaper_); !shaped) {
        undoOwner();
        return shaped;
    }

    if (auto placed = screen.SetViewportLayout(slot.layout); !placed) {
        undoOwner();
        return placed;
    }

    if (auto added = screen.AddToViewport(objects, layer, slot.zOrder, this); !added) {
        undoOwner();
        return added;
    }

    (void)state_->entries.TryPushBack(
        State::Entry{widget, player, slot.world, slot.autoRemoveOnWorldDestroyed});
    return Result<void>::Success();
}

Result<void> GameViewportUiSubsystem::RemoveWidget(ObjectHandle widget) noexcept {
    if (!IsWidgetAdded(widget)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ObjectRegistry& objects = engine_->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = objects.ResolveForWrite<ui::UserWidget>(access, widget);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    // 떼면 통지(OnViewportWidgetRemoved)가 테이블 항목을 지운다.
    return borrowed.Value().Get().Value()->RemoveFromParent(objects);
}

bool GameViewportUiSubsystem::IsWidgetAdded(ObjectHandle widget) const noexcept {
    if (!state_) {
        return false;
    }

    for (const auto& entry : state_->entries) {
        if (entry.widget == widget) {
            return true;
        }
    }

    return false;
}

usize GameViewportUiSubsystem::WidgetCount() const noexcept {
    return state_ ? state_->entries.Size() : 0;
}

Result<void> GameViewportUiSubsystem::FocusWidget(ObjectHandle player,
                                                  ObjectHandle widget) noexcept {
    if (!state_ || viewport_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto user = viewport_->PlayerUser(player);
    if (!user) {
        return Result<void>::Failure(user.Error());
    }

    ObjectRegistry& objects = engine_->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = objects.ResolveForWrite<ui::Widget>(access, widget);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto focused = borrowed.Value().Get().Value()->SetUserFocus(viewport_->App(), user.Value());
    // UI focus가 바뀌면 커서 보임이 바뀐다(viewport focus — GetCursor).
    viewport_->SyncWindow();
    return focused;
}

Result<void> GameViewportUiSubsystem::AddPlayer(ObjectHandle player) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (player.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ObjectHandle known : state_->players) {
        if (known == player) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (auto reserved = state_->players.TryReserve(state_->players.Size() + 1); !reserved) {
        return reserved;
    }

    if (viewport_ != nullptr) {
        auto layer = viewport_->AddPlayerLayer(player);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }
    }

    (void)state_->players.TryPushBack(player);
    state_->playerAdded.Broadcast(player);
    return Result<void>::Success();
}

Span<const ObjectHandle> GameViewportUiSubsystem::Players() const noexcept {
    return state_ ? state_->players.View() : Span<const ObjectHandle>{};
}

MulticastDelegate<void(ObjectHandle)>& GameViewportUiSubsystem::OnPlayerAdded() noexcept {
    if (!state_) {
        Log::Fatal(
            LogGameViewportSubsystem,
            "GameViewportUiSubsystem::OnPlayerAdded was called outside Initialize-Deinitialize");
    }

    return state_->playerAdded;
}

MulticastDelegate<void(ObjectHandle)>& GameViewportUiSubsystem::OnPlayerRemoved() noexcept {
    if (!state_) {
        Log::Fatal(
            LogGameViewportSubsystem,
            "GameViewportUiSubsystem::OnPlayerRemoved was called outside Initialize-Deinitialize");
    }

    return state_->playerRemoved;
}

void GameViewportUiSubsystem::RemovePlayer(ObjectHandle player) noexcept {
    if (!state_) {
        return;
    }

    for (usize index = 0; index < state_->players.Size(); ++index) {
        if (state_->players[index] != player) {
            continue;
        }

        {
            GameViewportDetachingScope detaching(detaching_);
            RemoveWidgetsWhere(
                [player](const State::Entry& entry) noexcept { return entry.player == player; });
            if (viewport_ != nullptr) {
                if (auto removed = viewport_->RemovePlayerLayer(player); !removed) {
                    Log::Warning(LogGameViewportSubsystem,
                                 "Could not remove the layer of a removed player: {Error}",
                                 ErrorCodeName(removed.Error()));
                }
            }

            (void)state_->players.TryRemoveAt(index);
        }

        // 떼는 범위를 닫은 뒤 알린다(처리기가 viewport Widget을 다룰 수 있다 — aeff2f473 리뷰 L3).
        state_->playerRemoved.Broadcast(player);
        return;
    }
}

void GameViewportUiSubsystem::OnViewportWidgetRemoved(ObjectHandle widget) noexcept {
    if (!state_) {
        return;
    }

    for (usize index = 0; index < state_->entries.Size(); ++index) {
        if (state_->entries[index].widget == widget) {
            (void)state_->entries.TryRemoveAt(index);
            return;
        }
    }
}

template <class Predicate>
void GameViewportUiSubsystem::RemoveWidgetsWhere(Predicate&& predicate) noexcept {
    Array<ObjectHandle> targets(state_->allocator);
    for (const auto& entry : state_->entries) {
        if (predicate(entry) && !targets.TryPushBack(entry.widget)) {
            Log::Error(LogGameViewportSubsystem,
                       "Could not collect the game viewport widgets to remove (out of memory)");
            return;
        }
    }

    for (const ObjectHandle widget : targets) {
        // 앞 Widget의 사용자 hook(OnDestruct)이 이미 뗐을 수 있다.
        if (!IsWidgetAdded(widget)) {
            continue;
        }

        auto removed = RemoveWidget(widget);
        if (!removed || IsWidgetAdded(widget)) {
            // 떼지 못했거나 통지가 오지 않은 Widget도 테이블에서 지우고 Widget의 owner 포인터도
            // 지운다(테이블이 창과 어긋나거나 낡은 포인터가 남지 않게 — 경고로 알린다).
            Log::Warning(LogGameViewportSubsystem,
                         "Could not remove a game viewport widget cleanly ({Error}); it is dropped "
                         "from the table",
                         ErrorCodeName(removed ? ErrorCode::None : removed.Error()));
            OnViewportWidgetRemoved(widget);
            ForgetOwnerOf(widget);
        }
    }
}

void GameViewportUiSubsystem::ForgetOwnerOf(ObjectHandle widget) noexcept {
    ObjectRegistry& objects = engine_->Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = objects.ResolveForWrite<ui::UserWidget>(access, widget);
    if (!borrowed) {
        Log::Warning(LogGameViewportSubsystem,
                     "Could not clear the viewport owner of a dropped widget ({Error})",
                     ErrorCodeName(borrowed.Error()));
        return;
    }

    borrowed.Value().Get().Value()->ForgetViewportOwner(this);
}

} // namespace rocks
