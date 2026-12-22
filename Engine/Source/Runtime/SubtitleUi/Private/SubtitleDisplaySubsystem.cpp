#include <SubtitleUi/SubtitleDisplaySubsystem.h>

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <SubtitleUi/SubtitleUiSettings.h>
#include <SubtitleUi/SubtitleWidget.generated.h>
#include <SubtitleUi/SubtitleWidget.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::SubtitleDisplaySubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogSubtitleUi{"SubtitleUi"};

// 게임 HUD 위에 그린다(UE는 ZOrder 상수를 쓴다).
constexpr float SubtitleViewportOrder = 1000.0f;

// 늦은 OnReady callback이 Subsystem이 사라진 뒤에 와도 안전하게 버리도록 나눠 쥐는 상자다.
struct SubtitleWidgetInbox {
    bool closed = false;
    bool arrived = false;
    Result<AssetLease> lease = Result<AssetLease>::Failure(ErrorCode::NotReady);
};

} // namespace

struct SubtitleDisplaySubsystem::State {
    State(Allocator& allocator, World& world) noexcept
        : allocator(allocator), world(world), path(allocator) {
    }

    ObjectRegistry& Objects() noexcept {
        return world.Objects();
    }

    // 설정의 Widget을 요청한다. 요청하지 못하면 Error를 남기고 기본 Widget을 쓴다.
    void RequestConfigured() noexcept;
    // 도착한 에셋을 읽어 screen에 둔다. 아직이면 거짓이다.
    bool FinishConfigured() noexcept;
    Result<RootRef<SubtitleWidget>> Adopt(Result<AssetLease> lease) noexcept;
    Result<void> EnsureScreen() noexcept;
    // 글꼴 서비스를 주고 viewport에 붙인다. 아직 붙일 수 없으면 거짓이다.
    Result<bool> EnsureAttached() noexcept;
    void Detach() noexcept;
    Result<void> Refresh() noexcept;

    Allocator& allocator;
    World& world;
    GameViewportUiSubsystem* viewports = nullptr;
    SubtitleWorldSubsystem* subtitles = nullptr;

    // 설정에 적힌 경로와 그 요청이다.
    String path;
    AssetManager* assets = nullptr;
    LoadTicket ticket;
    SharedPtr<SubtitleWidgetInbox> inbox;

    // SetWidget이 준 Widget과, 설정·기본으로 만든 Widget이다. 앞이 있으면 앞을 쓴다.
    RootRef<SubtitleWidget> replacement;
    RootRef<SubtitleWidget> screen;
    ObjectHandle attached;
    uint64 generation = 0;
    // 마지막으로 그린 SubtitleWorldSubsystem::Revision이다. dirty면 값과 무관하게 다시 그린다.
    uint64 revision = 0;
    bool dirty = true;
    bool warnedNoShaper = false;
    bool failing = false;
};

SubtitleDisplaySubsystem::SubtitleDisplaySubsystem(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

SubtitleDisplaySubsystem::~SubtitleDisplaySubsystem() = default;

WorldSubsystemType SubtitleDisplaySubsystem::Type() noexcept {
    static const SubsystemKey after[] = {SubsystemKeyOf<SubtitleWorldSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<SubtitleDisplaySubsystem>();
    type.name = "SubtitleDisplay";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<SubtitleDisplaySubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WorldSubsystemGameOnly;
    type.optionalDependencies = Span<const SubsystemKey>(after, 1);
    return type;
}

Result<void> SubtitleDisplaySubsystem::Initialize(World& world) noexcept {
    auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(world);
    auto* subtitles = world.GetSubsystem<SubtitleWorldSubsystem>();
    if (viewports == nullptr || subtitles == nullptr) {
        // 화면이 없는 구성(서버·헤드리스)이거나 자막 목록이 없는 World다.
        return Result<void>::Success();
    }

    auto state = UniquePtr<State>::TryMake(allocator_, allocator_, world);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    state_->viewports = viewports;
    state_->subtitles = subtitles;
    if (const SubtitleUiSettings* settings = FindSubtitleUiSettings(world.Settings())) {
        if (auto copied = state_->path.TryAssign(settings->widget.View()); !copied) {
            return copied;
        }
    }

    state_->RequestConfigured();
    return Result<void>::Success();
}

void SubtitleDisplaySubsystem::OnWorldEndPlay(World&) noexcept {
    Release();
}

void SubtitleDisplaySubsystem::Deinitialize(World&) noexcept {
    Release();
}

void SubtitleDisplaySubsystem::Release() noexcept {
    if (!state_) {
        return;
    }

    if (state_->inbox) {
        state_->inbox->closed = true;
    }

    state_->Detach();
    state_.Reset();
}

ObjectHandle SubtitleDisplaySubsystem::DisplayedWidget() const noexcept {
    return state_ && state_->viewports->IsWidgetAdded(state_->attached) ? state_->attached
                                                                        : ObjectHandle{};
}

Result<void> SubtitleDisplaySubsystem::SetWidget(ObjectHandle widget) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    RootRef<SubtitleWidget> replacement;
    if (!widget.IsNull()) {
        ObjectRegistry& objects = state_->Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto pinned = objects.TryPin<SubtitleWidget>(access, widget);
        if (!pinned) {
            return Result<void>::Failure(pinned.Error());
        }

        if (widget == state_->replacement.Handle()) {
            return Result<void>::Success();
        }

        auto screen = objects.Resolve<SubtitleWidget>(access, widget);
        if (!screen) {
            return Result<void>::Failure(screen.Error());
        }

        if (screen.Value().Get().Value()->IsInViewport()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        replacement = Move(pinned.Value());
    }

    state_->Detach();
    state_->replacement = Move(replacement);
    state_->dirty = true;
    state_->failing = false;
    return state_->Refresh();
}

void SubtitleDisplaySubsystem::OnTick(World&, const TickContext&) noexcept {
    if (!state_) {
        return;
    }

    if (auto refreshed = state_->Refresh(); !refreshed && !state_->failing) {
        // 같은 실패를 프레임마다 남기지 않는다. 다음 성공 뒤 다시 실패하면 또 남긴다.
        state_->failing = true;
        Log::Error(LogSubtitleUi, "Could not show subtitles: {Error}",
                   ErrorCodeName(refreshed.Error()));
    } else if (refreshed) {
        state_->failing = false;
    }
}

void SubtitleDisplaySubsystem::State::RequestConfigured() noexcept {
    if (path.IsEmpty()) {
        return;
    }

    const auto refuse = [this](ErrorCode error) noexcept {
        Log::Error(LogSubtitleUi,
                   "Could not request the subtitle widget {Path}: {Error}; the built-in subtitle "
                   "layout is used",
                   path.View(), ErrorCodeName(error));
        ticket = LoadTicket{};
        inbox.Reset();
        assets = nullptr;
    };
    assets = viewports->InputAssets();
    if (assets == nullptr) {
        refuse(ErrorCode::NotReady);
        return;
    }

    auto id = assets->FindByPath(path.View());
    if (!id) {
        refuse(id.Error());
        return;
    }

    AssetRequest request;
    request.id = id.Value();
    request.expectedType = GeneratedType<ui::WidgetAsset>::Id();
    auto requested = assets->RequestAsset(request);
    auto box = SharedPtr<SubtitleWidgetInbox>::TryMake(allocator);
    if (!requested || !box) {
        refuse(!requested ? requested.Error() : box.Error());
        return;
    }

    ticket = Move(requested.Value());
    inbox = Move(box.Value());
    auto callback = AssetReadyCallback::TryCreate(
        allocator, [target = inbox](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            if (!target->closed) {
                target->lease = Move(lease);
                target->arrived = true;
            }
        });
    auto waiting = callback ? assets->OnReady(ticket, TaskLane::Game, Move(callback.Value()))
                            : Result<void>::Failure(callback.Error());
    if (!waiting) {
        refuse(waiting.Error());
    }
}

bool SubtitleDisplaySubsystem::State::FinishConfigured() noexcept {
    if (!inbox) {
        return true;
    }

    if (!inbox->arrived) {
        return false;
    }

    auto adopted = Adopt(Move(inbox->lease));
    if (adopted) {
        screen = Move(adopted.Value());
    } else {
        Log::Error(LogSubtitleUi,
                   "Could not use the subtitle widget {Path}: {Error}; the built-in subtitle "
                   "layout is used",
                   path.View(), ErrorCodeName(adopted.Error()));
    }

    ticket = LoadTicket{};
    inbox.Reset();
    return true;
}

Result<RootRef<SubtitleWidget>>
SubtitleDisplaySubsystem::State::Adopt(Result<AssetLease> lease) noexcept {
    using Adopted = Result<RootRef<SubtitleWidget>>;
    if (!lease) {
        return Adopted::Failure(lease.Error());
    }

    // template은 객체 그래프 byte를 복사해 쥐므로 만든 뒤 lease를 놓는다.
    auto compiled = Result<ui::WidgetTemplate>::Failure(ErrorCode::NotReady);
    auto opened = assets->With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& source = assets->Registry();
        auto asset = source.Resolve<ui::WidgetAsset>(source.OwnerAccess(), object);
        compiled = asset ? asset.Value().Get().Value()->Compile(source, allocator)
                         : Result<ui::WidgetTemplate>::Failure(asset.Error());
    });
    if (!opened) {
        return Adopted::Failure(opened.Error());
    }

    if (!compiled) {
        return Adopted::Failure(compiled.Error());
    }

    ObjectRegistry& objects = Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = compiled.Value().Instantiate(objects);
    if (!made) {
        return Adopted::Failure(made.Error());
    }

    return objects.TryPin<SubtitleWidget>(access, made.Value().Handle());
}

Result<void> SubtitleDisplaySubsystem::State::EnsureScreen() noexcept {
    if (!replacement.Handle().IsNull() || !screen.Handle().IsNull()) {
        return Result<void>::Success();
    }

    ObjectRegistry& objects = Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = objects.NewObject<SubtitleWidget>(access, GeneratedType<SubtitleWidget>::Id());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    screen = Move(made.Value());
    return Result<void>::Success();
}

Result<bool> SubtitleDisplaySubsystem::State::EnsureAttached() noexcept {
    const ObjectHandle target =
        replacement.Handle().IsNull() ? screen.Handle() : replacement.Handle();
    if (viewports->IsWidgetAdded(target)) {
        return Result<bool>::Success(true);
    }

    ObjectRegistry& objects = Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto widget = objects.ResolveForWrite<SubtitleWidget>(access, target);
    if (!widget) {
        return Result<bool>::Failure(widget.Error());
    }

    if (auto initialized = widget.Value().Get().Value()->Initialize(objects); !initialized) {
        return Result<bool>::Failure(initialized.Error());
    }

    auto tree =
        objects.ResolveForWrite<ui::WidgetTree>(access, widget.Value().Get().Value()->Tree());
    if (!tree) {
        return Result<bool>::Failure(tree.Error());
    }

    ui::WidgetTree& widgets = *tree.Value().Get().Value();
    if (!widgets.GetTextShaper()) {
        if (!viewports->TextShaper()) {
            if (!warnedNoShaper) {
                warnedNoShaper = true;
                Log::Warning(LogSubtitleUi, "Subtitles are not drawn: the game viewport has no "
                                            "text shaper (set GameViewportUiSubsystem::"
                                            "SetTextShaper)");
            }

            return Result<bool>::Success(false);
        }

        widgets.SetTextShaper(viewports->TextShaper());
    }

    GameViewportWidgetSlot slot;
    slot.world = &world;
    slot.zOrder = SubtitleViewportOrder;
    if (auto added = viewports->AddWidget(target, slot); !added) {
        return Result<bool>::Failure(added.Error());
    }

    attached = target;
    dirty = true;
    return Result<bool>::Success(true);
}

void SubtitleDisplaySubsystem::State::Detach() noexcept {
    if (viewports->IsWidgetAdded(attached)) {
        if (auto removed = viewports->RemoveWidget(attached); !removed) {
            Log::Warning(LogSubtitleUi, "Could not remove the subtitle widget: {Error}",
                         ErrorCodeName(removed.Error()));
        }
    }

    attached = ObjectHandle{};
}

Result<void> SubtitleDisplaySubsystem::State::Refresh() noexcept {
    // 창이 없으면 그릴 곳이 없다. 다시 붙은 창에는 새로 붙인다(Detach가 앞 창에서 떼었다).
    if (viewports->Viewport() == nullptr) {
        return Result<void>::Success();
    }

    if (generation != viewports->AttachGeneration()) {
        generation = viewports->AttachGeneration();
        attached = ObjectHandle{};
        dirty = true;
    }

    if (!dirty && revision == subtitles->Revision()) {
        return Result<void>::Success();
    }

    // 설정 Widget을 기다리는 동안은 그리지 않는다. 준비되면 그때의 목록을 보인다.
    if (replacement.Handle().IsNull() && !FinishConfigured()) {
        dirty = true;
        return Result<void>::Success();
    }

    const ActiveSubtitle* lines[SubtitleTypeCount];
    bool any = false;
    for (usize lane = 0; lane < SubtitleTypeCount; ++lane) {
        lines[lane] = subtitles->Visible(static_cast<SubtitleType>(lane));
        any = any || lines[lane] != nullptr;
    }

    // 보일 자막이 처음 생길 때 만든다. 만든 뒤에는 보일 것이 없어도 접어 둔다.
    if (any || !attached.IsNull()) {
        if (auto ready = EnsureScreen(); !ready) {
            return ready;
        }

        auto placed = EnsureAttached();
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        if (!placed.Value()) {
            // 글꼴 서비스가 오면 그린다.
            dirty = true;
            return Result<void>::Success();
        }

        ObjectRegistry& objects = Objects();
        const auto access = objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto widget = objects.ResolveForWrite<SubtitleWidget>(access, attached);
        if (!widget) {
            return Result<void>::Failure(widget.Error());
        }

        const Text empty;
        for (usize lane = 0; lane < SubtitleTypeCount; ++lane) {
            auto set = widget.Value().Get().Value()->SetLine(
                objects, static_cast<SubtitleType>(lane),
                lines[lane] != nullptr ? lines[lane]->text : empty);
            if (!set) {
                return set;
            }
        }
    }

    revision = subtitles->Revision();
    dirty = false;
    return Result<void>::Success();
}

} // namespace rocks
