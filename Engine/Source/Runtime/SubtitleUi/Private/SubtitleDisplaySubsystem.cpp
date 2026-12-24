#include <SubtitleUi/SubtitleDisplaySubsystem.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <SubtitleUi/SubtitleUiSettings.h>
#include <SubtitleUi/SubtitleWidget.generated.h>
#include <SubtitleUi/SubtitleWidget.h>
#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/WidgetTemplateLoad.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::SubtitleDisplaySubsystem)

namespace rocks {

namespace {

constexpr LogCategory LogSubtitleUi{"SubtitleUi"};

// 게임 HUD 위에 그린다(UE는 ZOrder 상수를 쓴다).
constexpr float SubtitleViewportOrder = 1000.0f;

// 설정 Widget의 비동기
// 준비다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.8절). World allocator를
// 쓰므로, AssetManager가 더 오래 살면 늦은 로드 알림이 놓일 때(다음 Pump나 Manager 파괴)까지 그
// allocator도 살아 있어야 한다(GameViewportUiSubsystem::SetInputAssets와 같은 조건이다).
struct SubtitleTemplateLoad {
    SubtitleTemplateLoad(AssetManager& manager, Allocator& allocator) noexcept
        : source(manager), library(source, allocator), load(library, manager) {
    }

    ui::AssetManagerWidgetAssetSource source;
    ui::WidgetTemplateLibrary library;
    ui::WidgetTemplateLoad load;
};

} // namespace

struct SubtitleDisplaySubsystem::State {
    State(Allocator& allocator, World& world, ObjectRegistry& objects) noexcept
        : allocator(allocator), world(world), objects(objects), path(allocator) {
    }

    // 설정의 Widget을 요청한다. 요청하지 못하면 Error를 남기고 기본 Widget을 쓴다.
    void RequestConfigured() noexcept;
    // 준비된 화면을 만들어 screen에 둔다. 아직 준비 중이면 아무것도 하지 않는다.
    void FinishConfigured() noexcept;
    Result<RootRef<SubtitleWidget>> Adopt(const ui::WidgetTemplate& design) noexcept;
    // 이 World의 화면으로 표시한다. 다른 World가 쥔 화면이면 AlreadyExists다.
    Result<void> Claim(ObjectHandle widget) noexcept;
    // 표시를 지우고 강한 참조를 놓는다.
    void Drop(RootRef<SubtitleWidget>& widget) noexcept;
    Result<void> EnsureScreen() noexcept;
    // 글꼴 서비스를 주고 viewport에 붙인다. 아직 붙일 수 없으면 거짓이다.
    Result<bool> EnsureAttached() noexcept;
    void Detach() noexcept;
    // 붙은 화면을 viewport 너비에 맞춘다. 너비가 그대로면 아무것도 하지 않는다. 실패하면 너비가
    // 다시 바뀔 때까지 다시 하지 않는다.
    Result<void> FitScreen() noexcept;
    // 바뀐 것이 있으면 그린다. 실패하면 Error를 남기고, 자막 목록이나 창이 바뀔 때까지 다시 하지
    // 않는다. 이어지는 실패는 처음 한 번만 남긴다.
    Result<void> Refresh() noexcept;
    Result<void> Draw() noexcept;

    Allocator& allocator;
    World& world;
    // 엔진 Registry다. viewport에 붙는 Widget은 여기에 산다.
    ObjectRegistry& objects;
    GameViewportUiSubsystem* viewports = nullptr;
    SubtitleWorldSubsystem* subtitles = nullptr;

    // 설정에 적힌 경로와 그 준비다(끝나면 비운다).
    String path;
    UniquePtr<SubtitleTemplateLoad> loading;

    // SetWidget이 준 Widget과, 설정·기본으로 만든 Widget이다. 앞이 있으면 앞을 쓴다.
    RootRef<SubtitleWidget> replacement;
    RootRef<SubtitleWidget> screen;
    // screen이 설정의 Widget인지다(붙이지 못하면 기본 Widget으로 바꾼다).
    bool configured = false;
    ObjectHandle attached;
    // attached를 맞춘 화면 너비(UI 좌표)다. 0이면 아직 맞추지 않았다.
    float fittedWidth = 0.0f;
    uint64 generation = 0;
    // 마지막으로 그리려 한 SubtitleWorldSubsystem::Revision이다. dirty면 값과 무관하게 다시
    // 그린다.
    uint64 revision = 0;
    bool dirty = true;
    // 글꼴 서비스가 없어 그리지 못했다. 생기면 다시 그린다.
    bool waitingForShaper = false;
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
    ObjectRegistry* objects = viewports != nullptr ? viewports->Objects() : nullptr;
    if (objects == nullptr || subtitles == nullptr) {
        // 화면이 없는 구성(서버·헤드리스)이거나 자막 목록이 없는 World다.
        return Result<void>::Success();
    }

    auto state = UniquePtr<State>::TryMake(allocator_, allocator_, world, *objects);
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

    state_->loading.Reset();
    state_->Detach();
    state_->Drop(state_->replacement);
    state_->Drop(state_->screen);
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

    State& state = *state_;
    // 설정·기본 Widget의 handle은 빈 handle과 같은 뜻이다(그 Widget으로 돌아간다).
    const bool own = widget.IsNull() || widget == state.screen.Handle();
    if (own ? state.replacement.Handle().IsNull() : widget == state.replacement.Handle()) {
        return Result<void>::Success();
    }

    RootRef<SubtitleWidget> replacement;
    if (!own) {
        const auto access = state.objects.OwnerAccess();
        ObjectAccessScope scope(access);
        auto pinned = state.objects.TryPin<SubtitleWidget>(access, widget);
        if (!pinned) {
            return Result<void>::Failure(pinned.Error());
        }

        if (auto claimed = state.Claim(widget); !claimed) {
            return claimed;
        }

        replacement = Move(pinned.Value());
    }

    state.Detach();
    state.Drop(state.replacement);
    state.replacement = Move(replacement);
    state.dirty = true;
    state.waitingForShaper = false;
    state.failing = false;
    return state.Refresh();
}

void SubtitleDisplaySubsystem::OnTick(World&, const TickContext&) noexcept {
    if (state_) {
        // 실패는 Refresh가 남긴다.
        (void)state_->Refresh();
    }
}

void SubtitleDisplaySubsystem::State::RequestConfigured() noexcept {
    if (path.IsEmpty()) {
        return;
    }

    AssetManager* const assets = viewports->InputAssets();
    auto id = assets != nullptr ? assets->FindByPath(path.View())
                                : Result<AssetId>::Failure(ErrorCode::NotReady);
    Result<void> started = id ? Result<void>::Success() : Result<void>::Failure(id.Error());
    if (started) {
        auto made = UniquePtr<SubtitleTemplateLoad>::TryMake(allocator, *assets, allocator);
        started = made ? made.Value()->load.Start(id.Value()) : Result<void>::Failure(made.Error());
        if (started) {
            loading = Move(made.Value());
        }
    }

    if (!started) {
        Log::Error(LogSubtitleUi,
                   "Could not request the subtitle widget {Path}: {Error}; the built-in subtitle "
                   "layout is used",
                   path.View(), ErrorCodeName(started.Error()));
    }
}

void SubtitleDisplaySubsystem::State::FinishConfigured() noexcept {
    if (!loading) {
        return;
    }

    ui::WidgetCompileDiagnostic why(allocator);
    auto done = loading->load.Poll(&why);
    if (!done) {
        return;
    }

    auto adopted =
        *done ? Adopt(*done->Value()) : Result<RootRef<SubtitleWidget>>::Failure(done->Error());
    if (adopted) {
        screen = Move(adopted.Value());
        configured = true;
    } else {
        Log::Error(LogSubtitleUi,
                   "Could not use the subtitle widget {Path}: {Error} ({Code}); the built-in "
                   "subtitle layout is used",
                   path.View(), ErrorCodeName(adopted.Error()),
                   ui::WidgetCompileDiagnosticName(why.code));
    }

    // 만든 화면은 필요한 자료를 스스로 쥔다.
    loading.Reset();
}

Result<RootRef<SubtitleWidget>>
SubtitleDisplaySubsystem::State::Adopt(const ui::WidgetTemplate& design) noexcept {
    using Adopted = Result<RootRef<SubtitleWidget>>;
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = design.Instantiate(objects);
    if (!made) {
        return Adopted::Failure(made.Error());
    }

    auto pinned = objects.TryPin<SubtitleWidget>(access, made.Value().Handle());
    if (pinned) {
        if (auto claimed = Claim(pinned.Value().Handle()); !claimed) {
            return Adopted::Failure(claimed.Error());
        }
    }

    return pinned;
}

Result<void> SubtitleDisplaySubsystem::State::Claim(ObjectHandle widget) noexcept {
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = objects.ResolveForWrite<SubtitleWidget>(access, widget);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    SubtitleWidget& target = *borrowed.Value().Get().Value();
    if (target.IsInViewport() || (target.display_ != nullptr && target.display_ != this)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    target.display_ = this;
    return Result<void>::Success();
}

void SubtitleDisplaySubsystem::State::Drop(RootRef<SubtitleWidget>& widget) noexcept {
    if (widget.Handle().IsNull()) {
        return;
    }

    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    if (auto borrowed = objects.ResolveForWrite<SubtitleWidget>(access, widget.Handle())) {
        borrowed.Value().Get().Value()->display_ = nullptr;
    } else {
        Log::Warning(LogSubtitleUi, "Could not release the subtitle widget: {Error}",
                     ErrorCodeName(borrowed.Error()));
    }

    widget = RootRef<SubtitleWidget>{};
}

Result<void> SubtitleDisplaySubsystem::State::EnsureScreen() noexcept {
    if (!replacement.Handle().IsNull() || !screen.Handle().IsNull()) {
        return Result<void>::Success();
    }

    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = objects.NewObject<SubtitleWidget>(access, GeneratedType<SubtitleWidget>::Id());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto claimed = Claim(made.Value().Handle()); !claimed) {
        return claimed;
    }

    screen = Move(made.Value());
    configured = false;
    return Result<void>::Success();
}

Result<bool> SubtitleDisplaySubsystem::State::EnsureAttached() noexcept {
    const ObjectHandle target =
        replacement.Handle().IsNull() ? screen.Handle() : replacement.Handle();
    if (viewports->IsWidgetAdded(target)) {
        return Result<bool>::Success(true);
    }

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
    fittedWidth = 0.0f;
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

Result<void> SubtitleDisplaySubsystem::State::FitScreen() noexcept {
    const float width = viewports->Viewport()->LogicalSize().x;
    if (attached.IsNull() || width == fittedWidth) {
        return Result<void>::Success();
    }

    fittedWidth = width;
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto widget = objects.ResolveForWrite<SubtitleWidget>(access, attached);
    return widget ? widget.Value().Get().Value()->FitToScreen(objects, width)
                  : Result<void>::Failure(widget.Error());
}

Result<void> SubtitleDisplaySubsystem::State::Refresh() noexcept {
    // 그릴 것이 없거나 SetWidget의 화면을 쓰는 동안에도 준비를 이어 가고 읽은 에셋은 바로 놓는다.
    FinishConfigured();

    // 창이 없으면 그릴 곳이 없다. 다시 붙은 창에는 새로 붙인다(Detach가 앞 창에서 떼었다).
    if (viewports->Viewport() == nullptr) {
        return Result<void>::Success();
    }

    if (generation != viewports->AttachGeneration()) {
        generation = viewports->AttachGeneration();
        attached = ObjectHandle{};
        dirty = true;
    }

    if (waitingForShaper && viewports->TextShaper()) {
        waitingForShaper = false;
        dirty = true;
    }

    if (!dirty && revision == subtitles->Revision()) {
        // 자막은 그대로여도 창 너비가 바뀌면 줄을 다시 나눈다.
        auto fitted = FitScreen();
        if (!fitted) {
            Log::Error(LogSubtitleUi, "Could not fit subtitles to the screen width: {Error}",
                       ErrorCodeName(fitted.Error()));
        }

        return fitted;
    }

    // 설정 Widget을 기다리는 동안은 그리지 않는다. 준비되면 그때의 목록을 보인다.
    if (replacement.Handle().IsNull() && loading) {
        dirty = true;
        return Result<void>::Success();
    }

    auto drawn = Draw();
    // 실패해도 이 목록은 다시 그리지 않는다(같은 실패를 프레임마다 되풀이하지 않는다).
    revision = subtitles->Revision();
    dirty = false;
    if (!drawn && !failing) {
        Log::Error(LogSubtitleUi, "Could not show subtitles: {Error}",
                   ErrorCodeName(drawn.Error()));
    }

    failing = !drawn;
    return drawn;
}

Result<void> SubtitleDisplaySubsystem::State::Draw() noexcept {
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
        // Busy는 창을 떼는 중이라는 뜻이라 화면 탓이 아니다. 창이 다시 붙으면 다시 해 본다.
        if (!placed && replacement.Handle().IsNull() && configured &&
            placed.Error() != ErrorCode::Busy) {
            Log::Error(LogSubtitleUi,
                       "Could not show the subtitle widget {Path}: {Error}; the built-in subtitle "
                       "layout is used",
                       path.View(), ErrorCodeName(placed.Error()));
            Drop(screen);
            if (auto ready = EnsureScreen(); !ready) {
                return ready;
            }

            placed = EnsureAttached();
        }

        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        if (!placed.Value()) {
            waitingForShaper = true;
            return Result<void>::Success();
        }

        if (auto fitted = FitScreen(); !fitted) {
            return fitted;
        }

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

    return Result<void>::Success();
}

} // namespace rocks
