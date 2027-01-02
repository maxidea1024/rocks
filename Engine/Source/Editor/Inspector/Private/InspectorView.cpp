#include <Inspector/InspectorView.h>

#include "InspectorLog.h"
#include "InspectorNameArea.h"
#include "InspectorSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/WorldEditing/ActorRename.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <ToolElements/Controls/CenteredHint.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 대상이 없을 때의 안내 글이다(29장 STD108 — UE SDetailNameArea.cpp 196행과 같은 글).
constexpr TextLiteral NoSelectionText =
    Loc("Inspector.NoSelection", "Select an object to view details.");
// 대상이 여럿일 때의 이름 줄 글이다(29장 ST6d3a — UE MultipleObjectsSelectedFmt "{0} objects").
constexpr TextLiteral MultipleObjectsText = Loc("Inspector.MultipleObjects", "{Count} objects");
// 이름 칸의 툴팁이다(UE FActorNameEditSink·SObjectNameEditableTextBox).
constexpr TextLiteral RenameOneToolTip =
    Loc("Inspector.Rename.OneToolTip", "Rename the selected {Type}");
constexpr TextLiteral RenameManyToolTip =
    Loc("Inspector.Rename.ManyToolTip", "Rename multiple selected actors at once");
constexpr TextLiteral RenameLockedToolTip =
    Loc("Inspector.Rename.LockedToolTip", "Can't rename selected actor (its label isn't editable)");
constexpr TextLiteral RenameManyLockedToolTip =
    Loc("Inspector.Rename.ManyLockedToolTip",
        "Can't rename selected objects (one or more aren't actors with editable labels)");
// 이름 줄과 격자 사이다(UE SDetailsView — 0·0·0·4. customNameArea면 쓰지 않는다).
constexpr float NameAreaAfter = 4.0f;

// 키보드 초점을 보는 사용자다(편집기는 사용자 하나).
constexpr uint32 InspectorFocusUser = 0;
// 도는 게임의 값은 읽는 데 든 시간의 이 배만큼 쉰 뒤에 다시 읽는다.
constexpr uint64 LiveRereadRest = 10;

} // namespace

InspectorView::InspectorView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                             ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      textCulture_(allocator) {
}

InspectorView::~InspectorView() noexcept {
    frameTimer_.Reset();
    if (watched_ != nullptr) {
        watched_->RemoveListener(*this);
    }

    // 격자는 원본보다 먼저 떼어 낸다(원본은 격자보다 오래 산다 — PropertyGrid 계약).
    if (grid_) {
        (void)RemoveChild(*grid_);
        grid_.Reset();
    }

    if (source_) {
        source_->ClearTargets();
    }
}

Result<void> InspectorView::Initialize(const InspectorViewArgs& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const bool ratioValid = math::IsFinite(args.valueColumnRatio) && args.valueColumnRatio > 0.0f &&
                            args.valueColumnRatio < 1.0f;
    if (!shaper_ || args.editors == nullptr || !ratioValid ||
        (args.customNameArea && !args.lockable)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 인스턴스 배치는 같은 타입이 둘이면 안 된다(어느 것을 쓸지 정할 수 없다 — 29장 ST6d4).
    if (args.instanceLayouts.Size() > InspectorMaxInstanceLayouts) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize index = 0; index < args.instanceLayouts.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            if (args.instanceLayouts[other].type == args.instanceLayouts[index].type) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    auto source = UniquePtr<InspectorSource>::TryMake(allocator_, allocator_);
    auto grid = SharedPtr<ui::PropertyGrid>::TryMake(allocator_, allocator_, shaper_, platform_);
    emptyText_ = args.emptyText ? args.emptyText.Value() : NoSelectionText;
    auto message = ui::MakeCenteredHint(allocator_, shaper_, Text(emptyText_.Value()),
                                        ui::ColorRef{ui::ColorSource::SubduedForeground});
    if (!source || !grid || !message) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = Move(source.Value());
    source_->SetAssetContext(assets_);
    source_->SetValueEditors(args.editors, InspectorUiContext{.shaper = shaper_,
                                                              .platform = platform_,
                                                              .fontSize = InspectorValueFontSize});
    grid_ = grid.Value();
    message_ = message.Value();
    // 보기 설정·펼침은 보기 기억이 있으면 그것을 잇는다(29장 ST6c1 세부 8).
    InspectorViewState* state = args.state;
    source_->SetViewState(state);
    source_->SetPlatform(platform_);
    source_->SetClassLayouts(args.layouts);
    source_->SetInstanceLayouts(args.instanceLayouts);
    if (auto woken = source_->SetRefreshWake(Delegate<void(bool)>::CreateLambda(
            [this](bool canRunNow) noexcept { ScheduleReread(canRunNow); }));
        !woken) {
        return woken;
    }

    source_->SetPreferences(args.preferences);
    source_->SetDefaultsProvider(args.defaults);
    source_->SetEditGate(args.editGate);
    source_->SetNotifications(args.notifications);
    ui::PropertyGrid::Args gridArgs{.source = source_.Get(), .viewId = args.viewId};
    gridArgs.valueRatio = args.valueColumnRatio;
    gridArgs.customFilter = args.customFilter;
    if (state != nullptr) {
        gridArgs.viewOptions = state->ViewOptions();
        gridArgs.onViewOptionsChanged =
            Delegate<void(const ui::PropertyGridViewOptions&)>::CreateLambda(
                [state](const ui::PropertyGridViewOptions& options) noexcept {
                    state->SetViewOptions(options);
                });
    }

    auto built = grid_->Initialize(Move(gridArgs));
    if (built) {
        built = TryAddChild(grid_);
    }

    if (built) {
        built = TryAddChild(message_);
    }

    // 잠글 수 있는 보기는 격자 위에 이름 줄을 둔다(29장 ST6d3a — UE bLockable).
    if (built && args.lockable) {
        auto area = SharedPtr<InspectorNameArea>::TryMake(allocator_, allocator_, shaper_);
        if (!area) {
            return Result<void>::Failure(area.Error());
        }

        built = area.Value()->Initialize();
        customNameArea_ = args.customNameArea;
        if (built && !customNameArea_) {
            built = TryAddChild(area.Value());
        }

        if (built) {
            area.Value()->SetOnLockClicked(Delegate<void()>::CreateLambda([this]() noexcept {
                if (auto set = SetLocked(!locked_); !set) {
                    Log::Warning(LogInspector, "The Inspector could not change its lock ({Error})",
                                 ErrorCodeName(set.Error()));
                }
            }));
            nameArea_ = area.Value();
        }
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    ShowGrid(false);
    return Result<void>::Success();
}

Result<void> InspectorView::SetTargets(const InspectorTargets& targets) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Watch(targets.document);
    rereadPending_ = false;
    auto set = source_->SetTargets(targets);
    if (!set) {
        Log::Warning(LogInspector, "The Inspector could not show the selection ({Error})",
                     ErrorCodeName(set.Error()));
    }

    ShowTargets();
    return set;
}

Result<void> InspectorView::ShowMessage(const Text& message) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Watch(nullptr);
    rereadPending_ = false;
    source_->ClearTargets();
    if (auto refreshed = grid_->Refresh(); !refreshed) {
        Log::Warning(LogInspector, "The Inspector could not clear its rows ({Error})",
                     ErrorCodeName(refreshed.Error()));
    }

    auto shown = ShowLabel(message);
    ShowGrid(false);
    ApplyLock(false);
    return shown;
}

Result<void> InspectorView::SetLocked(bool locked) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (locked && !nameArea_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 볼 것 없이 잠그지 않는다(UE는 보는 객체가 없으면 풀린다).
    if (locked && TargetCount() == 0) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ApplyLock(locked);
    return Result<void>::Success();
}

void InspectorView::SetOnLockChanged(Delegate<void(bool)>&& callback) noexcept {
    lockChanged_ = Move(callback);
}

void InspectorView::ApplyLock(bool locked) noexcept {
    if (locked_ == locked) {
        return;
    }

    locked_ = locked;
    if (nameArea_) {
        nameArea_->SetLocked(locked);
    }

    lockChanged_.ExecuteIfBound(locked);
}

Text InspectorView::CommonActorName(World& world, Span<const ObjectHandle> actors) const noexcept {
    String common(allocator_);
    String name(allocator_);
    for (usize index = 0; index < actors.Size(); ++index) {
        String& into = index == 0 ? common : name;
        auto read = world.With<Actor>(actors[index], [&into](Actor& value) noexcept {
            return into.TryAssign(value.Label());
        });
        if (!read || (index != 0 && name.View() != common.View())) {
            return {};
        }
    }

    return common.View().IsEmpty() ? Text() : Text::FromValue(common.View());
}

Result<void> InspectorView::NamedActors(Array<ObjectHandle>& out) const noexcept {
    return initialized_ ? source_->NamedActors(out) : Result<void>::Failure(ErrorCode::NotReady);
}

void InspectorView::UpdateName() noexcept {
    if (!nameArea_ || source_->Targets().IsEmpty()) {
        return;
    }

    Array<ObjectHandle> actors(allocator_);
    if (auto listed = source_->NamedActors(actors); !listed) {
        Log::Warning(LogInspector, "The Inspector could not list its actors ({Error})",
                     ErrorCodeName(listed.Error()));
        actors.Clear();
    }

    InspectorNameShown content;
    EditDocument* document = source_->Document();
    WorldDocument* worldDocument = document != nullptr ? document->AsWorldDocument() : nullptr;
    content.editable = worldDocument != nullptr && !actors.IsEmpty();
    for (const ObjectHandle actor : actors) {
        content.editable =
            content.editable && ActorRename::CanRename(worldDocument->GetWorld(), actor);
    }

    TypeId type{};
    TypeRegistry* types = source_->NamedType(type);
    if (source_->NamedObject().IsNull()) {
        // Actor를 골랐으면 Actor 수다(한 Actor의 컴포넌트 둘은 하나다).
        const usize count = actors.IsEmpty() ? source_->Targets().Size() : actors.Size();
        content.count = Text::Format(MultipleObjectsText, {{"Count", static_cast<int64>(count)}});
        content.toolTip = Text(content.editable ? RenameManyToolTip : RenameManyLockedToolTip);
        if (worldDocument != nullptr) {
            content.name = CommonActorName(worldDocument->GetWorld(), actors.View());
        }
    } else {
        auto named = source_->TargetName();
        if (named) {
            content.name = Move(named.Value());
        } else {
            Log::Warning(LogInspector, "The Inspector could not name its object ({Error})",
                         ErrorCodeName(named.Error()));
        }

        if (content.editable && types != nullptr) {
            auto lease = types->Acquire(type);
            auto typeName = lease ? TypeDisplayName(lease.Value().Schema())
                                  : Result<Text>::Failure(lease.Error());
            if (typeName) {
                content.toolTip =
                    Text::Format(RenameOneToolTip, {{"Type", typeName.Value().Clone()}});
            }
        } else if (!actors.IsEmpty()) {
            content.toolTip = Text(RenameLockedToolTip);
        }
    }

    nameArea_->SetClassIcon(types, type);
    if (auto shown = nameArea_->SetSelection(Move(content)); !shown) {
        Log::Warning(LogInspector, "The Inspector could not show the selection name ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void InspectorView::ForgetDocument() noexcept {
    // 문서는 이미 사라졌다 — 구독을 풀지 않는다.
    watched_ = nullptr;
    rereadPending_ = false;
    if (!initialized_) {
        return;
    }

    source_->ForgetDocument();
    if (auto refreshed = grid_->Refresh(); !refreshed) {
        Log::Warning(LogInspector, "The Inspector could not clear its rows ({Error})",
                     ErrorCodeName(refreshed.Error()));
    }

    ApplyLock(false);
}

void InspectorView::Watch(EditDocument* document) noexcept {
    if (document == watched_) {
        return;
    }

    if (watched_ != nullptr) {
        watched_->RemoveListener(*this);
        watched_ = nullptr;
    }

    if (document == nullptr) {
        return;
    }

    if (auto added = document->AddListener(*this); !added) {
        // 구독 없이는 다른 편집(undo·다른 보기)이 값 칸에 닿지 않는다 — 다음 SetTargets에서 다시
        // 한다.
        Log::Warning(LogInspector,
                     "The Inspector could not watch the document; edits elsewhere will show after "
                     "the selection changes ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    watched_ = document;
}

void InspectorView::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    ScheduleReread(!source_->IsResetting());
}

void InspectorView::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    const StringView culture = host.TextContext().Culture();
    if (textCulture_.View() == culture) {
        return;
    }

    const bool first = textCulture_.IsEmpty();
    if (auto kept = textCulture_.TryAssign(culture); !kept) {
        textCulture_.Clear();
        Log::Warning(LogInspector,
                     "The Inspector could not keep the interface language ({Error}); value cells "
                     "named in that language update with the next edit",
                     ErrorCodeName(kept.Error()));
        return;
    }

    // 측정 중이라 바로 다시 읽지 않는다(다음 프레임).
    if (!first) {
        ScheduleReread(false);
    }
}

void InspectorView::ScheduleReread(bool canRunNow) noexcept {
    if (!initialized_) {
        return;
    }

    rereadPending_ = true;
    auto started = StartFrameWork();
    if (started) {
        return;
    }

    // 바로 다시 읽으면 안 되는 자리(사용자 정의 delegate 안 — 29장 ST6d4)면 미뤄 둔다(다음
    // revision·FlushPending이 다시 읽는다).
    if (!canRunNow) {
        return;
    }

    // 화면 트리에 붙지 않았으면(탭 숨김·창 없는 시험) 합칠 프레임이 없다 — 바로 다시 읽는다.
    if (started.Error() != ErrorCode::NotReady) {
        Log::Warning(LogInspector,
                     "The Inspector could not defer its reread; rereading now ({Error})",
                     ErrorCodeName(started.Error()));
    }

    Reread();
}

Result<void> InspectorView::StartFrameWork() noexcept {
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

void InspectorView::RunFrameWork() noexcept {
    if (rereadPending_) {
        const uint64 started = platform::MonotonicTicks();
        Reread();
        const uint64 now = platform::MonotonicTicks();
        nextLiveReread_ = now + (now - started) * LiveRereadRest;
    }

    // 타이머 콜백 안에서 토큰을 놓아도 된다(다음 프레임부터 멈춘다).
    if (!rereadPending_) {
        frameTimer_.Reset();
    }
}

void InspectorView::SetAssetContext(InspectorAssetContext context) noexcept {
    assets_ = context;
    if (source_) {
        source_->SetAssetContext(context);
    }
}

void InspectorView::FollowLiveValues() noexcept {
    if (platform::MonotonicTicks() >= nextLiveReread_) {
        ScheduleReread(false);
    }
}

void InspectorView::FlushPending() noexcept {
    if (rereadPending_) {
        Reread();
    }
}

bool InspectorView::IsDragging() const noexcept {
    return source_ && source_->DragKey() != 0;
}

void InspectorView::Reread() noexcept {
    // 자기 끌기 중이면 기다린다(끌기 행은 원본이 바로 다시 읽었다 — 끝난 뒤 revision에서 맞춘다).
    if (source_->DragKey() != 0) {
        rereadPending_ = false;
        return;
    }

    rereadPending_ = false;
    if (source_->Document() == nullptr) {
        return;
    }

    if (source_->HasMissingTargets()) {
        if (auto dropped = source_->DropMissingTargets(); !dropped) {
            Log::Warning(LogInspector,
                         "The Inspector could not drop the deleted objects from its rows ({Error})",
                         ErrorCodeName(dropped.Error()));
        }

        ShowTargets();
        return;
    }

    source_->ReadValues();
    // 원소 수가 바뀌었으면(undo·다른 쪽 편집) 표를 다시 짓고 격자도 다시 짓는다(29장 ST6b3b 세부
    // 3 — STD113).
    if (source_->StructureChanged()) {
        if (auto rebuilt = source_->Rebuild(); !rebuilt) {
            Log::Warning(LogInspector, "The Inspector could not rebuild its rows ({Error})",
                         ErrorCodeName(rebuilt.Error()));
        }

        ShowTargets();
        return;
    }

    if (auto updated = grid_->UpdateItemStates(); !updated) {
        Log::Warning(LogInspector, "The Inspector could not update its rows ({Error})",
                     ErrorCodeName(updated.Error()));
    }

    // 격자 hook이 스스로 다시 지은 뒤다(컨테이너 단추).
    source_->ApplyShowAdvanced(*grid_);
    source_->SyncCells(FocusedElement());
    // 이름(Actor label)이 바뀌었을 수 있다.
    UpdateName();
}

void InspectorView::ShowTargets() noexcept {
    if (auto refreshed = grid_->Refresh(); !refreshed) {
        Log::Warning(LogInspector, "The Inspector could not rebuild its rows ({Error})",
                     ErrorCodeName(refreshed.Error()));
    }

    source_->ApplyShowAdvanced(*grid_);
    // 두 번 누르기를 쓰는 행이 있을 때만 묶는다(묶으면 모든 행에 접근성 동작이 생긴다).
    grid_->SetOnItemDoubleClicked(
        source_->TakesDoubleClicks()
            ? Delegate<void(uint64)>::CreateLambda(
                  [this](uint64 key) noexcept { source_->DoubleClick(key); })
            : Delegate<void(uint64)>{});
    const bool any = !source_->Targets().IsEmpty();
    if (!any) {
        if (auto shown = ShowLabel(Text(emptyText_.Value())); !shown) {
            Log::Warning(LogInspector, "The Inspector could not show its empty text ({Error})",
                         ErrorCodeName(shown.Error()));
        }

    } else {
        UpdateName();
    }

    ShowGrid(any);
    // 보는 객체가 없으면 잠금이 풀린다(UE SDetailsView "viewing nothing"). 알림은 끝에 둔다 —
    // 받는 쪽이 그 자리에서 SetTargets를 불러도 된다.
    if (!any) {
        ApplyLock(false);
    }
}

Result<void> InspectorView::ShowLabel(const Text& message) noexcept {
    auto bound = ui::BindPlainLabel(*message_, shaper_, message, ui::NormalFontSize);
    if (bound) {
        InvalidateLayout();
    }

    return bound;
}

void InspectorView::ShowGrid(bool shown) noexcept {
    const ui::Visibility grid = shown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    const ui::Visibility message =
        shown ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible;
    if (grid_->GetVisibility() != grid || message_->GetVisibility() != message) {
        grid_->SetVisibility(grid);
        message_->SetVisibility(message);
        // 이름 줄은 격자와 같이 보인다(대상 없음 안내에는 없다).
        if (nameArea_) {
            nameArea_->SetVisibility(grid);
        }

        InvalidateLayout();
    }
}

const ui::Element* InspectorView::FocusedElement() const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    return app != nullptr ? app->GetFocus(InspectorFocusUser).Get() : nullptr;
}

usize InspectorView::TargetCount() const noexcept {
    return source_ ? source_->Targets().Size() : 0;
}

bool InspectorView::IsShowingGrid() const noexcept {
    return grid_ && grid_->GetVisibility() == ui::Visibility::Visible;
}

FieldHandle InspectorView::FindField(StringView persistId) noexcept {
    return source_ ? source_->Handle(source_->FindKey(persistId)) : FieldHandle{};
}

usize InspectorView::LiveCellCount() const noexcept {
    return source_ ? source_->LiveCellCount() : 0;
}

ui::PropertyGrid* InspectorView::Grid() const noexcept {
    return grid_.Get();
}

ui::TextLabel* InspectorView::Message() const noexcept {
    return message_.Get();
}

InspectorNameArea* InspectorView::NameArea() const noexcept {
    return nameArea_.Get();
}

SharedPtr<ui::Element> InspectorView::SharedNameArea() const noexcept {
    return nameArea_;
}

bool InspectorView::PlacesNameArea() const noexcept {
    return nameArea_ && !customNameArea_ && nameArea_->GetVisibility() != ui::Visibility::Collapsed;
}

Vec2 InspectorView::ComputeDesiredSize(float) const noexcept {
    Vec2 size = grid_ ? grid_->GetDesiredSize() : Vec2{};
    if (PlacesNameArea()) {
        const Vec2 name = nameArea_->GetDesiredSize();
        size.x = size.x > name.x ? size.x : name.x;
        size.y += name.y + NameAreaAfter;
    }

    return size;
}

Result<void> InspectorView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!grid_) {
        return Result<void>::Success();
    }

    if (grid_->GetVisibility() != ui::Visibility::Collapsed) {
        // 이름 줄은 위, 격자는 그 아래 나머지다(UE SDetailsView 이름 줄 → 검색 줄 → 트리).
        float top = 0;
        if (PlacesNameArea()) {
            top = nameArea_->GetDesiredSize().y;
            top = top < geometry.size.y ? top : geometry.size.y;
            if (auto placed = nameArea_->ArrangeIfNeeded(
                    geometry.MakeChild({geometry.size.x, top}, {1, 0, 0, 1, 0, 0}, {}, {}));
                !placed) {
                return placed;
            }

            top = top + NameAreaAfter < geometry.size.y ? top + NameAreaAfter : geometry.size.y;
        }

        return grid_->ArrangeIfNeeded(geometry.MakeChild({geometry.size.x, geometry.size.y - top},
                                                         {1, 0, 0, 1, 0, top}, {}, {}));
    }

    // 안내 글은 가운데에 둔다(UE SDetailsView 빈 글). 좁은 패널에서는 줄을 바꾼다.
    return ui::ArrangeCenteredHint(*message_, geometry);
}

} // namespace rocks::editor
