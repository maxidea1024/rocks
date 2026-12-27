#include "HomeTiles.h"

#include "HomeTileSource.h"
#include "../Projects/RecentProjects.h"
#include "../Shell/ShellProjectSwitch.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Platform/RevealInFileManager.h>
#include <Projects/ProjectDescriptor.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/ToolTipStyle.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 빈 목록 안내 글 여백(UE SProjectBrowser "You don't have any projects yet :(" Padding 25)이다.
constexpr float HomeEmptyTextPadding = 25.0f;
// 더 새 엔진 프로젝트 알림이 보이는 시간(초)이다(프로젝트 바꾸기 실패 알림과 같다).
constexpr float HomeNewerProjectExpire = ProjectSwitchFailureExpire;

constexpr TextLiteral HomeEmptyText =
    Loc("Shell.Home.NoProjects", "You don't have any projects yet :(");
constexpr TextLiteral HomeCurrentVersionText = Loc("Shell.Home.CurrentVersion", "Current");
constexpr TextLiteral HomeUnknownVersionText = Invariant("?");
constexpr TextLiteral HomeToolTipDetailsText =
    Loc("Shell.Home.ToolTipDetails", "Description: {Description}\nPath: {Path}\nEngine: {Engine}");
constexpr TextLiteral HomeToolTipNoDescriptionText =
    Loc("Shell.Home.ToolTipNoDescription", "Path: {Path}\nEngine: {Engine}");
constexpr TextLiteral HomeToolTipMissingText =
    Loc("Shell.Home.ToolTipMissing", "{Details}\nStatus: The project file no longer exists");
constexpr TextLiteral HomeUnknownEngineText = Loc("Shell.Home.UnknownEngine", "Unknown");
constexpr TextLiteral HomeShowInFileManagerText =
    Loc("Shell.Home.ShowInExplorer", "Show in Explorer");
constexpr TextLiteral HomeShowInFileManagerToolTipText =
    Loc("Shell.Home.ShowInFileManagerToolTip", "Finds this project on disk");
constexpr TextLiteral HomeRemoveText = Loc("Shell.Home.RemoveFromList", "Remove from List");
constexpr TextLiteral HomeRemoveToolTipText =
    Loc("Shell.Home.RemoveFromListToolTip", "Removes this project from the recent project list");
constexpr TextLiteral HomeNewerProjectText =
    Loc("Shell.Home.NewerProject",
        "Unable to open this project, as it was made with a newer version of Rocks");

} // namespace

HomeTiles::HomeTiles(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, RecentProjects& recent,
                     ShellProjectSwitch& projects, EditorNotifications& notifications,
                     ui::UiRenderer& renderer) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), recent_(recent),
      projects_(projects), notifications_(notifications),
      pictures_(allocator, platform::PhysicalFileSystem(), renderer), entries_(allocator) {
}

HomeTiles::~HomeTiles() noexcept = default;

Result<void> HomeTiles::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = SharedPtr<HomeTileSource>::TryMake(allocator_, *this);
    auto empty = ui::MakePlainLabel(allocator_, shaper_, HomeEmptyText, ui::NormalFontSize);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!source || !empty || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    emptyText_ = empty.Value();
    contextMenu_ = menu.Value();
    auto tiles = SharedPtr<ui::TileView>::TryMake(allocator_, allocator_, source_.ToSharedRef());
    if (!tiles) {
        return Result<void>::Failure(tiles.Error());
    }

    tiles_ = tiles.Value();
    emptyText_->SetVisibility(ui::Visibility::Collapsed);
    contextMenu_->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &HomeTiles::MakeMenu));
    Result<void> built = tiles_->SetTileWidth(HomeTileWidth, false);
    if (built) {
        built = tiles_->SetRowHeight(HomeTileHeight);
    }

    // 한 줄만 보인다(UE 목록 칸 높이 172 — 스크롤 막대·휠 없음).
    tiles_->SetShowScrollbar(false);
    SharedPtr<ui::Element> parts[] = {tiles_, emptyText_, contextMenu_};
    for (const SharedPtr<ui::Element>& part : parts) {
        if (built) {
            built = TryAddChild(part);
        }
    }

    if (!built) {
        return built;
    }

    HomeTiles* self = this;
    tiles_->SetPointerScrolling(false);
    tiles_->SetSelectionMode(ui::ListSelectionMode::Single);
    // 타일이 선택 바탕을 직접 그린다(이름 칸·테두리).
    tiles_->SetRowPainting(ui::ListRowPainting::TextColor);
    tiles_->SetSelectOnNavigation(true);
    tiles_->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([self](uint64) noexcept { self->OpenSelected(); }));
    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

void HomeTiles::Refresh() noexcept {
    if (!initialized_) {
        return;
    }

    // 고른 경로를 기억했다가 다시 고른다.
    String selected(allocator_);
    if (const usize index = SelectedIndex(); index < entries_.Size()) {
        (void)selected.TryAssign(entries_[index].path.View());
    }

    generation_ = recent_.Generation();
    const EngineVersion engine = build::CurrentEngineVersion();
    const usize count = recent_.Count();
    entries_.Clear();
    // 자리를 못 잡으면 빈 목록(빈 목록 문구)으로 보인다.
    usize listed = count;
    if (auto reserved = entries_.TryReserve(count); !reserved) {
        Log::Warning(LogEditorFramework,
                     "The recent project tiles could not be refreshed ({Error})",
                     ErrorCodeName(reserved.Error()));
        listed = 0;
    }

    ProjectDescriptor descriptor;
    for (usize index = 0; index < listed; ++index) {
        const StringView path = recent_.At(index).path.View();
        Entry entry(allocator_);
        if (!entry.path.TryAssign(path)) {
            Log::Warning(LogEditorFramework,
                         "The recent project {Path} could not be listed (out of memory)", path);
            continue;
        }

        bool exists = false;
        const platform::FileStatus status =
            platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists);
        entry.missing = !status || !exists;
        // 기술자의 엔진 버전·설명이다(읽지 못하면 "?" — UE도 버전을 모르면 "?"다).
        if (!entry.missing && descriptor.TryRead(path)) {
            entry.major = descriptor.EngineMajorVersion();
            entry.minor = descriptor.EngineMinorVersion();
            if (!entry.description.TryAssign(descriptor.Description())) {
                Log::Warning(LogEditorFramework,
                             "The description of {Path} could not be kept (out of memory)", path);
            }

            const uint32 mine =
                (static_cast<uint32>(engine.majorVersion) << 16) | engine.minorVersion;
            const uint32 theirs = (static_cast<uint32>(entry.major) << 16) | entry.minor;
            entry.match = theirs == mine  ? EngineMatch::Current
                          : theirs < mine ? EngineMatch::Older
                                          : EngineMatch::Newer;
        } else if (!entry.missing) {
            Log::Warning(LogEditorFramework,
                         "The recent project {Path} could not be read: {Reason}", path,
                         descriptor.ErrorText());
        }

        if (!entries_.TryPushBack(Move(entry))) {
            Log::Warning(LogEditorFramework,
                         "The recent project {Path} could not be listed (out of memory)", path);
        }
    }

    RefreshPictures();
    tiles_->ClearSelection();
    tiles_->Refresh();
    emptyText_->SetVisibility(entries_.IsEmpty() ? ui::Visibility::HitTestInvisible
                                                 : ui::Visibility::Collapsed);
    if (entries_.IsEmpty()) {
        return;
    }

    usize restore = 0;
    for (usize index = 0; index < entries_.Size() && !selected.IsEmpty(); ++index) {
        if (RecentProjects::IsSamePath(entries_[index].path.View(), selected.View())) {
            restore = index;
            break;
        }
    }

    (void)Select(restore);
}

void HomeTiles::RefreshPictures() noexcept {
    Array<StringView> descriptors(allocator_);
    for (const Entry& entry : entries_) {
        if (!descriptors.TryPushBack(entry.path.View())) {
            Log::Warning(LogEditorFramework,
                         "The project pictures could not be refreshed (out of memory)");
            break;
        }
    }

    pictures_.Refresh(descriptors.View());
}

void HomeTiles::Update() noexcept {
    if (initialized_ && recent_.Generation() != generation_) {
        Refresh();
    }
}

HomeTile::Content HomeTiles::TileContent(usize index) const noexcept {
    HomeTile::Content content;
    const Entry& entry = entries_[index];
    content.name = Text::FromValue(RecentProjects::NameOf(entry.path.View()));
    content.missing = entry.missing;
    content.image = pictures_.Find(entry.path.View());
    if (entry.match == EngineMatch::Current) {
        content.version = Text(HomeCurrentVersionText);
    } else if (entry.match == EngineMatch::Unknown) {
        content.version = Text(HomeUnknownVersionText);
    } else {
        StringBuilder<> version(allocator_);
        (void)version.TryAppendFormat("{}.{}", entry.major, entry.minor);
        content.version = Text::FromValue(version.View());
    }

    return content;
}

Result<SharedPtr<ui::Element>> HomeTiles::MakeToolTip(usize index) noexcept {
    if (index >= entries_.Size()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    // 모든 툴팁이 같은 모양이다(활성 "ToolTip" — 제목은 이름, 설명은 설명·경로·엔진 줄).
    const Entry& entry = entries_[index];
    const ui::ToolTipStyle& style =
        FindStyle<ui::ToolTipStyle>(ui::ToolTipStyleName, ui::DefaultToolTipStyle());
    const Text engine = entry.match == EngineMatch::Unknown ? Text(HomeUnknownEngineText)
                                                            : TileContent(index).version.Clone();
    const Text path = Text::FromValue(entry.path.View());
    Text details = entry.description.IsEmpty()
                       ? Text::Format(HomeToolTipNoDescriptionText,
                                      {{"Path", path.Clone()}, {"Engine", engine.Clone()}})
                       : Text::Format(HomeToolTipDetailsText,
                                      {{"Description", Text::FromValue(entry.description.View())},
                                       {"Path", path.Clone()},
                                       {"Engine", engine.Clone()}});
    if (entry.missing) {
        details = Text::Format(HomeToolTipMissingText, {{"Details", details.Clone()}});
    }

    auto title = ui::MakeStyledLabel(allocator_, shaper_,
                                     Text::FromValue(RecentProjects::NameOf(entry.path.View())),
                                     style.title.font);
    auto description = ui::MakeStyledLabel(allocator_, shaper_, details, style.description.font);
    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
    if (!title || !description || !tip) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto made =
            tip.Value()->Construct({.title = title.Value(), .description = description.Value()});
        !made) {
        return Result<SharedPtr<ui::Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(tip.Value());
}

bool HomeTiles::IsMissing(usize index) const noexcept {
    return index < entries_.Size() && entries_[index].missing;
}

bool HomeTiles::IsNewer(usize index) const noexcept {
    return index < entries_.Size() && entries_[index].match == EngineMatch::Newer;
}

bool HomeTiles::IsCurrentEngine(usize index) const noexcept {
    return index < entries_.Size() && entries_[index].match == EngineMatch::Current;
}

StringView HomeTiles::PathOf(usize index) const noexcept {
    return index < entries_.Size() ? entries_[index].path.View() : StringView();
}

usize HomeTiles::SelectedIndex() const noexcept {
    const Optional<uint64> key = tiles_ ? tiles_->SelectedKey() : Optional<uint64>{};
    const usize index = key ? IndexOf(key.Value()) : entries_.Size();
    return index < entries_.Size() ? index : entries_.Size();
}

Result<void> HomeTiles::Select(usize index) noexcept {
    if (!tiles_ || index >= entries_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return tiles_->SelectIndex(static_cast<uint32>(index));
}

bool HomeTiles::CanOpenSelected() const noexcept {
    const usize index = SelectedIndex();
    return index < entries_.Size() && !entries_[index].missing;
}

void HomeTiles::OpenSelected() noexcept {
    if (!CanOpenSelected()) {
        return;
    }

    const usize index = SelectedIndex();
    // 더 새 엔진으로 만든 프로젝트는 열지 않는다(UE SProjectBrowser OpenProject — 943–960행).
    if (entries_[index].match == EngineMatch::Newer) {
        Log::Warning(LogEditorFramework,
                     "The project {Path} was made with a newer engine version ({Major}.{Minor}) "
                     "and cannot be opened",
                     entries_[index].path.View(), entries_[index].major, entries_[index].minor);
        ui::NotificationInfo info(allocator_);
        info.text = Text(HomeNewerProjectText);
        info.subText = Text::FromValue(entries_[index].path.View());
        info.defaultState = ui::NotificationCompletionState::Fail;
        info.expireDuration = HomeNewerProjectExpire;
        (void)notifications_.Add(Move(info));
        return;
    }

    projects_.SwitchTo(entries_[index].path.View());
}

void HomeTiles::RemoveSelected() noexcept {
    const usize index = SelectedIndex();
    if (index >= entries_.Size()) {
        return;
    }

    // 지우는 값을 빌린 채 저장소를 바꾸지 않게 복사한다.
    String path(allocator_);
    if (auto copied = path.TryAssign(entries_[index].path.View()); !copied) {
        Log::Warning(LogEditorFramework, "The project could not be removed from the list ({Error})",
                     ErrorCodeName(copied.Error()));
        return;
    }

    (void)recent_.Remove(path.View());
    if (auto saved = recent_.Save(); !saved && saved.Error() != ErrorCode::NotReady) {
        Log::Warning(LogEditorFramework,
                     "The recent project list could not be saved after removing {Path} ({Error})",
                     path.View(), ErrorCodeName(saved.Error()));
    }

    Refresh();
    if (index < entries_.Size()) {
        (void)Select(index);
    } else if (!entries_.IsEmpty()) {
        (void)Select(entries_.Size() - 1);
    }
}

bool HomeTiles::CanShowSelectedInFileManager() const noexcept {
    const usize index = SelectedIndex();
    return index < entries_.Size() && !entries_[index].missing;
}

void HomeTiles::ShowSelectedInFileManager() noexcept {
    if (!CanShowSelectedInFileManager()) {
        return;
    }

    const StringView path = entries_[SelectedIndex()].path.View();
    const platform::FileStatus revealed =
        platform::RevealInFileManager(path.Data(), path.ByteCount());
    if (!revealed) {
        Log::Warning(LogEditorFramework, "{Path} could not be shown in the file manager ({Error})",
                     path, ErrorCodeName(FileErrorCode(revealed)));
    }
}

Result<void> HomeTiles::OpenContextMenu(Vec2 local, uint32 user) noexcept {
    if (!contextMenu_ || SelectedIndex() >= entries_.Size()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return contextMenu_->OpenAt(local, user, ui::FocusCause::Pointer);
}

Result<SharedPtr<ui::Element>> HomeTiles::MakeMenu() noexcept {
    const usize index = SelectedIndex();
    if (index >= entries_.Size()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // UE SProjectBrowser OnGetContextMenuContent — 프로젝트 이름 머리 아래 두 항목이다.
    HomeTiles* self = this;
    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    menu.BeginSection(Text::FromValue(RecentProjects::NameOf(entries_[index].path.View())));
    menu.AddEntry(Text(HomeShowInFileManagerText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->ShowSelectedInFileManager(); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->CanShowSelectedInFileManager(); }),
                   .toolTip = Text(HomeShowInFileManagerToolTipText)});
    menu.AddEntry(Text(HomeRemoveText), {.execute = Delegate<void()>::CreateLambda(
                                             [self]() noexcept { self->RemoveSelected(); }),
                                         .toolTip = Text(HomeRemoveToolTipText)});
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

bool HomeTiles::IsEmptyTextShown() const noexcept {
    return emptyText_ && emptyText_->GetVisibility() != ui::Visibility::Collapsed;
}

uint64 HomeTiles::TileKeyAt(Vec2 window) const noexcept {
    if (!tiles_) {
        return 0;
    }

    for (usize i = 0; i < tiles_->ChildCount(); ++i) {
        auto* tile = ui::ElementCast<HomeTile>(tiles_->ChildAt(i));
        if (tile != nullptr && tile->GetGeometry().Contains(window)) {
            return tile->Key();
        }
    }

    return 0;
}

const HomeTile* HomeTiles::ShownTile(usize index) const noexcept {
    for (usize i = 0; tiles_ && i < tiles_->ChildCount(); ++i) {
        const auto* tile = ui::ElementCast<HomeTile>(tiles_->ChildAt(i));
        if (tile != nullptr && tile->Key() == KeyOf(index)) {
            return tile;
        }
    }

    return nullptr;
}

Vec2 HomeTiles::ComputeDesiredSize(float) const noexcept {
    return {0, HomeTileHeight};
}

Result<void> HomeTiles::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    auto arranged =
        tiles_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged) {
        // 판 안 가로 가운데, 위 여백 25다.
        const Vec2 size = emptyText_->GetDesiredSize();
        arranged = emptyText_->ArrangeIfNeeded(geometry.MakeChild(
            size, {1, 0, 0, 1, (geometry.size.x - size.x) * 0.5f, HomeEmptyTextPadding}, {}, {}));
    }

    // 문맥 메뉴 자리 anchor는 원점에 크기 0이다(지점은 OpenAt이 준다 — UiToolkit 26.9절).
    if (arranged) {
        arranged =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

ui::KeyReply HomeTiles::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // Enter는 열기(두 번 누르기와 같다), F5는 다시 읽기다(UE SProjectBrowser OnKeyDown 922행).
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat) {
        if (key.input.key == input::Key::Enter && CanOpenSelected()) {
            OpenSelected();
            return ui::KeyReply::Handled();
        }

        if (key.input.key == input::Key::F5) {
            Refresh();
            return ui::KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply HomeTiles::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 오른쪽 누름은 타일 위에서만 그 타일을 고르고 메뉴를 연다(UE OnContextMenuOpening — 빈 자리는
    // 메뉴가 없다).
    if (!tiles_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    const uint64 key = TileKeyAt(event.position);
    if (key == 0) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        (void)Select(IndexOf(key));
        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = OpenContextMenu(inverse.Apply(event.position), event.userId);
                !opened) {
                Log::Warning(LogEditorFramework,
                             "The recent project menu could not be opened ({Error})",
                             ErrorCodeName(opened.Error()));
            }
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor
