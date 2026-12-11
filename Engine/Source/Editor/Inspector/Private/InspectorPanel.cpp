#include "InspectorPanel.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

// 레벨이 없을 때의 글이다(29.4절 9 — Outliner 빈 글과 같은 글).
constexpr TextLiteral NoLevelText = Loc("Inspector.NoLevel", "No level is open");

} // namespace

InspectorPanel::InspectorPanel(Allocator& allocator, EditorLevelSession& session,
                               SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                               const InspectorValueEditors& editors,
                               const InspectorClassLayouts& layouts, InspectorAssetContext assets,
                               StringView viewId, InspectorViewState& state,
                               InspectorPreferences& preferences) noexcept
    : Element(allocator), allocator_(allocator), session_(session), shaper_(Move(shaper)),
      platform_(platform), editors_(editors), layouts_(layouts), assets_(assets), viewId_(viewId),
      state_(state), preferences_(preferences) {
}

InspectorPanel::~InspectorPanel() noexcept {
    if (document_ != nullptr) {
        document_->Selection().RemoveListener(*this);
    }

    if (listening_) {
        session_.RemoveListener(*this);
    }
}

Result<void> InspectorPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto view = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    view_ = view.Value();
    auto built = view_->Initialize({.editors = &editors_,
                                    .viewId = viewId_,
                                    .state = &state_,
                                    .layouts = &layouts_,
                                    .preferences = &preferences_,
                                    .lockable = true});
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
    // 풀리면 지금 선택을 따른다(UE는 다음 선택 바뀜까지 옛 객체를 보인다 — 29장 ST6d3a).
    view_->SetOnLockChanged(Delegate<void(bool)>::CreateLambda([this](bool locked) noexcept {
        if (!locked) {
            Follow();
        }
    }));
    WatchSelection();
    Follow();
    return Result<void>::Success();
}

void InspectorPanel::OnLevelChanged(EditorLevelSession&) noexcept {
    // 앞 문서는 이미 사라졌다(세션이 닫은 뒤 알린다) — 풀지 않고 잊는다.
    document_ = nullptr;
    view_->ForgetDocument();
    WatchSelection();
    Follow();
}

void InspectorPanel::OnSelectionChanged(const SelectionSet&, const SelectionEvent&) noexcept {
    Follow();
}

void InspectorPanel::WatchSelection() noexcept {
    WorldDocument* document = session_.Document();
    if (document == nullptr) {
        return;
    }

    if (auto added = document->Selection().AddListener(*this); !added) {
        // 구독 없이는 선택이 Inspector에 닿지 않는다 — 레벨 바뀜에서 다시 한다.
        Log::Warning(LogInspector,
                     "The Inspector could not watch the level selection; it shows the selection "
                     "of the moment the level opened ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    document_ = document;
}

void InspectorPanel::Follow() noexcept {
    WorldDocument* document = session_.Document();
    if (!session_.IsOpen() || document == nullptr) {
        if (auto shown = view_->ShowMessage(Text(NoLevelText)); !shown) {
            Log::Warning(LogInspector, "The Inspector could not show its empty text ({Error})",
                         ErrorCodeName(shown.Error()));
        }

        return;
    }

    // 잠긴 보기는 선택을 따르지 않는다(29장 ST6d3a — UE SActorDetails bOverrideLock 없음). 레벨이
    // 바뀌면 ForgetDocument가 먼저 풀었다.
    if (view_->IsLocked()) {
        return;
    }

    // 실패는 보기가 알린다(대상 없음 안내가 된다).
    (void)view_->SetTargets({.document = document,
                             .commands = &session_.Commands(),
                             .objects = document->Selection().Elements()});
}

Vec2 InspectorPanel::ComputeDesiredSize(float) const noexcept {
    return view_ ? view_->GetDesiredSize() : Vec2{};
}

Result<void> InspectorPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!view_) {
        return Result<void>::Success();
    }

    return view_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
