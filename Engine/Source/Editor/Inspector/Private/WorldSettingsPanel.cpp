#include "WorldSettingsPanel.h"

#include "InspectorLog.h"
#include "InspectorPanel.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <World/World.h>

namespace rocks::editor {

WorldSettingsPanel::WorldSettingsPanel(Allocator& allocator, EditorLevelSession& session,
                                       SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                                       const InspectorValueEditors& editors,
                                       const InspectorClassLayouts& layouts,
                                       InspectorAssetContext assets, InspectorViewState& state,
                                       InspectorPreferences& preferences) noexcept
    : Element(allocator), allocator_(allocator), session_(session), shaper_(Move(shaper)),
      platform_(platform), editors_(editors), layouts_(layouts), assets_(assets), state_(state),
      preferences_(preferences) {
}

WorldSettingsPanel::~WorldSettingsPanel() noexcept {
    UnwatchWorld();
    if (listening_) {
        session_.RemoveListener(*this);
    }
}

Result<void> WorldSettingsPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto view = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    view_ = view.Value();
    // 이름 줄 없음(UE HideNameArea — lockable 아님)·값 열 0.5(UE ColumnWidth)다.
    auto built = view_->Initialize({.editors = &editors_,
                                    .viewId = WorldSettingsViewId,
                                    .state = &state_,
                                    .layouts = &layouts_,
                                    .preferences = &preferences_,
                                    .notifications = notifications_,
                                    .valueColumnRatio = WorldSettingsValueColumnRatio});
    view_->SetAssetContext(assets_);
    if (built) {
        built = TryAddChild(view_);
    }

    if (built) {
        built = session_.AddListener(*this);
    }

    if (!built) {
        return built;
    }

    listening_ = true;
    initialized_ = true;
    WatchWorld();
    Follow();
    return Result<void>::Success();
}

void WorldSettingsPanel::OnLevelChanged(EditorLevelSession&) noexcept {
    // 앞 World는 이미 사라졌다(세션이 닫은 뒤 알린다) — 떼지 않고 잊는다.
    watched_ = nullptr;
    pending_ = false;
    view_->ForgetDocument();
    WatchWorld();
    Follow();
}

void WorldSettingsPanel::OnLevelReadOnlyChanged(EditorLevelSession&) noexcept {
    // 읽기 전용이 풀렸으니 편집 명령을 넘긴다.
    Follow();
}

void WorldSettingsPanel::OnWorldSettingsChanged(void* owner, World&, ObjectHandle,
                                                ObjectHandle) noexcept {
    // World 변경 도중이다 — 격자는 다음 프레임에 다시 건다(화면 트리 밖이면 바로).
    auto& panel = *static_cast<WorldSettingsPanel*>(owner);
    panel.pending_ = true;
    auto started = panel.StartFrameWork();
    if (started) {
        return;
    }

    if (started.Error() != ErrorCode::NotReady) {
        Log::Warning(LogInspector,
                     "The World Settings panel could not defer its rebind; rebinding now "
                     "({Error})",
                     ErrorCodeName(started.Error()));
    }

    panel.FlushPending();
}

void WorldSettingsPanel::WatchWorld() noexcept {
    World* world = session_.GetWorld();
    if (world == nullptr) {
        return;
    }

    if (auto added = world->AddWorldSettingsListener(&OnWorldSettingsChanged, this); !added) {
        // 구독 없이는 수리·재생성으로 바뀐 WorldSettings를 다음 레벨 바뀜까지 모른다.
        Log::Warning(LogInspector,
                     "The World Settings panel could not watch the level WorldSettings; it shows "
                     "the one of the moment the level opened ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    watched_ = world;
    watchedGeneration_ = session_.Generation();
}

void WorldSettingsPanel::UnwatchWorld() noexcept {
    if (watched_ == nullptr) {
        return;
    }

    // 세대가 같으면 단 World가 아직 세션의 것이다(바뀌었으면 OnLevelChanged가 이미 잊었다).
    if (session_.Generation() == watchedGeneration_ && session_.GetWorld() == watched_) {
        if (auto removed = watched_->RemoveWorldSettingsListener(&OnWorldSettingsChanged, this);
            !removed) {
            // 알림 도중(Busy)에 패널이 부서지면 등록이 남는다 — 그 World의 다음 알림이 사라진
            // 패널을 부를 수 있어 Error로 알린다.
            Log::Error(LogInspector,
                       "The World Settings panel could not stop watching the level "
                       "WorldSettings ({Error})",
                       ErrorCodeName(removed.Error()));
        }
    }

    watched_ = nullptr;
}

void WorldSettingsPanel::Follow() noexcept {
    WorldDocument* document = session_.Document();
    World* world = session_.GetWorld();
    if (!session_.IsOpen() || document == nullptr || world == nullptr) {
        target_ = {};
        if (auto shown = view_->ShowMessage(Text(InspectorNoLevelText)); !shown) {
            Log::Warning(LogInspector,
                         "The World Settings panel could not show its empty text ({Error})",
                         ErrorCodeName(shown.Error()));
        }

        return;
    }

    // 유효 WorldSettings가 null이면(코드로 만든 비주 Level만 — WorldSettings 2.4절) 빈 보기다.
    // 읽기 전용 레벨은 편집 명령을 넘기지 않는다(모든 행 읽기 전용).
    target_ = world->WorldSettingsActor();
    const ObjectHandle objects[] = {target_};
    const Span<const ObjectHandle> shown =
        target_.IsNull() ? Span<const ObjectHandle>{} : Span<const ObjectHandle>(objects);
    // 실패는 보기가 알린다(대상 없음 안내가 된다).
    (void)view_->SetTargets({.document = document,
                             .commands = session_.IsReadOnly() ? nullptr : &session_.Commands(),
                             .objects = shown});
}

void WorldSettingsPanel::FlushPending() noexcept {
    if (!pending_) {
        return;
    }

    pending_ = false;
    Follow();
}

Result<void> WorldSettingsPanel::StartFrameWork() noexcept {
    if (frameTimer_) {
        return Result<void>::Success();
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { RunFrameWork(); }));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    frameTimer_ = Move(timer.Value());
    return Result<void>::Success();
}

void WorldSettingsPanel::RunFrameWork() noexcept {
    FlushPending();
    // 타이머 콜백 안에서 토큰을 놓아도 된다(다음 프레임부터 멈춘다).
    frameTimer_.Reset();
}

Vec2 WorldSettingsPanel::ComputeDesiredSize(float) const noexcept {
    return view_ ? view_->GetDesiredSize() : Vec2{};
}

Result<void> WorldSettingsPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!view_) {
        return Result<void>::Success();
    }

    return view_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
