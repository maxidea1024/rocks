#include "NewProjectView.h"

#include "CreatedProjectPaths.h"
#include "ProjectCategorySource.h"
#include "ProjectCategoryTile.h"
#include "ProjectTemplateSource.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/ActivityIndicator.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiRender/VectorImageAtlas.h>

namespace rocks::editor {

namespace {

// 치수다(논리 픽셀 — UE SProjectDialog). 창 여백은 (16,8)이고, 분류 칸은 4 위로, 타일 목록과 세로
// 구분선은 창 위와 아래 구획에 닿는다(UE 음수 여백).
constexpr float SideMargin = 16.0f;
constexpr float TopMargin = 8.0f;
constexpr float NewProjectSectionGap = 12.0f;
constexpr float CategoryTop = 4.0f;
constexpr float CategoryListRadius = 4.0f;
constexpr float CategoryGap = 11.0f;
constexpr float SeparatorThickness = 2.0f;
constexpr float DetailsGap = 8.0f;
constexpr Vec2 PreviewSize{400, 200};
constexpr float PreviewBottom = 15.0f;
constexpr float DetailNameBottom = 10.0f;
constexpr float DescriptionWidth = 358.0f;
constexpr float DescriptionWrapWidth = 350.0f;
// 아래 구획의 높이와 여백, 칸 폭이다(UE SFilepath).
constexpr float PlaceAreaHeight = 145.0f;
constexpr float PlaceTop = 36.0f;
constexpr float PlaceLeft = 25.0f;
constexpr float LocationBoxWidth = 595.0f;
constexpr float NameBoxWidth = 275.0f;
constexpr float LabelTop = 4.0f;
constexpr float LabelGap = 8.0f;
constexpr float NameLabelLeft = 32.0f;
constexpr float BrowseLeft = 2.0f;
constexpr float BrowseTop = 2.0f;
constexpr Vec2 BrowseIconSize{16, 16};
constexpr float ErrorTop = 8.0f;
constexpr float ButtonGap = 8.0f;
// 만드는 중 표시다.
constexpr float StatusGap = 8.0f;
// 오류 상자다(UE Padding (8,4,4,4), IconSize 16 — 오른쪽은 글이 테두리에 붙지 않게 왼쪽과 같은
// 8이다, 43.4.3절).
constexpr float ErrorPadding = 4.0f;
constexpr float ErrorSideInset = 4.0f;
constexpr float ErrorIconSize = 16.0f;
// UE HeadingExtraSmall이다.
constexpr ui::FontStyle DetailNameFont{.typeface = ui::Typeface::BoldCondensed, .size = 15.0f};

constexpr ui::VectorImageKey BrowseIcon = ui::VectorImageKey::FromPath("Common/Folder");
constexpr ui::VectorImageKey DefaultCategoryPicture =
    ui::VectorImageKey::FromPath("Projects/CategoryDefault");
constexpr StringView CategoryPicturePrefix = "Projects/Category";
constexpr StringView TemplatePicturePrefix = "ProjectTemplates/";
constexpr StringView PreviewSuffix = "_Preview";
constexpr uint64 MaxTemplatePictureBytes = 256 * 1024;
// 문서 폴더 아래 처음 위치다(UE "Unreal Projects").
constexpr StringView DefaultLocationFolder = "/Rocks Projects";

constexpr TextLiteral CreateText = Loc("Shell.NewProject.Create", "Create");
constexpr TextLiteral LocationText = Loc("Shell.NewProject.Location", "Project Location");
constexpr TextLiteral NameText = Loc("Shell.NewProject.Name", "Project Name");
constexpr TextLiteral BrowseToolTipText =
    Loc("Shell.NewProject.BrowseToolTip", "Browse for a folder");
constexpr TextLiteral NoTemplatesText =
    Loc("Shell.NewProject.NoTemplates", "No project templates were found");
constexpr TextLiteral NoToolText =
    Loc("Shell.NewProject.NoTool", "Creating a project needs an installed Rocks SDK. This editor "
                                   "was started from the engine source.");
constexpr TextLiteral CheckFailedText =
    Loc("Shell.NewProject.CheckFailed", "The project folder could not be read");
constexpr TextLiteral BadLocationText =
    Loc("Shell.NewProject.BadLocation", "The folder path is invalid");
constexpr TextLiteral NameMissingText =
    Loc("Shell.NewProject.NameMissing", "You must specify a project name.");
constexpr TextLiteral NameHasSpaceText =
    Loc("Shell.NewProject.NameHasSpace", "Project names may not contain a space.");
constexpr TextLiteral NameStartText =
    Loc("Shell.NewProject.NameStart", "Project names must begin with an uppercase letter.");
constexpr TextLiteral NameCharactersText =
    Loc("Shell.NewProject.NameCharacters",
        "Project names may not contain the following characters: {Characters}");
constexpr TextLiteral NameLengthText =
    Loc("Shell.NewProject.NameLength", "Project names must be {Min} to {Max} characters long.");
constexpr TextLiteral NameReservedText =
    Loc("Shell.NewProject.NameReserved",
        "The name {Name} is reserved. Please choose a different name.");
constexpr TextLiteral NameHasTemplateText =
    Loc("Shell.NewProject.NameHasTemplate",
        "Project names may not contain the template name {Template}.");
constexpr TextLiteral PathTooLongText = Loc(
    "Shell.NewProject.PathTooLong", "A project's path must not be longer than {Max} characters.");
constexpr TextLiteral UnderEngineText =
    Loc("Shell.NewProject.UnderEngine", "Project cannot be saved under the Engine folder. Please "
                                        "choose a different directory.");
constexpr TextLiteral UnderSdkText =
    Loc("Shell.NewProject.UnderSdk", "Project cannot be saved under the Rocks SDK folder. Please "
                                     "choose a different directory.");
constexpr TextLiteral FolderNotEmptyText =
    Loc("Shell.NewProject.FolderNotEmpty",
        "Project cannot be saved in a folder with existing files. Please choose a different "
        "directory/project name.");

bool ProjectFolderExists(StringView path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().DirectoryExists(path.Data(), path.ByteCount(), exists) &&
           exists;
}

} // namespace

NewProjectView::NewProjectView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               const CreatedProjectPaths& created,
                               ui::VectorImageAtlas& images) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), created_(created),
      images_(images), engineDirectory_(allocator), sdkRoot_(allocator), templates_(allocator),
      pictures_(allocator), categories_(allocator), shown_(allocator) {
}

NewProjectView::~NewProjectView() noexcept = default;

Result<void> NewProjectView::Initialize(NewProjectViewArgs&& args) noexcept {
    if (initialized_ || root_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    onCreate_ = Move(args.onCreate);
    onCancel_ = Move(args.onCancel);
    onBrowse_ = Move(args.onBrowse);
    hasBuildTool_ = args.hasBuildTool;
    if (auto kept = engineDirectory_.TryAssign(args.engineDirectory); !kept) {
        return kept;
    }

    if (auto kept = sdkRoot_.TryAssign(args.sdkRoot); !kept) {
        return kept;
    }

    if (auto collected = CollectTemplates(); !collected) {
        return collected;
    }

    auto root = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto separator = SharedPtr<ui::Separator>::TryMake(allocator_, allocator_);
    auto top = BuildTemplateArea();
    if (!root || !separator || !top) {
        return Result<void>::Failure(!top ? top.Error() : ErrorCode::OutOfMemory);
    }

    auto place = BuildPlaceArea();
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    ui::StackSlot topSlot = ui::Fill(1);
    topSlot.crossBefore = SideMargin;
    topSlot.crossAfter = SideMargin;
    Result<void> built = separator.Value()->SetThickness(SeparatorThickness);
    if (built) {
        built = root.Value()->TryAddSlot(top.Value(), topSlot);
    }

    if (built) {
        built = root.Value()->TryAddSlot(separator.Value(), ui::Auto);
    }

    if (built) {
        built = root.Value()->TryAddSlot(
            place.Value(),
            {.after = TopMargin, .crossBefore = SideMargin, .crossAfter = SideMargin});
    }

    if (built) {
        built = TryAddChild(root.Value());
    }

    if (!built) {
        return built;
    }

    root_ = root.Value();
    if (!categories_.IsEmpty()) {
        built = SelectCategory(0);
    }

    if (built) {
        built = ChooseFirstPlace(args.documentsDirectory);
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    if (templates_.IsEmpty()) {
        ShowError(*globalError_, NoTemplatesText);
    } else if (!hasBuildTool_) {
        ShowError(*globalError_, NoToolText);
    }

    Check(true);
    return Result<void>::Success();
}

Result<void> NewProjectView::CollectTemplates() noexcept {
    if (!engineDirectory_.IsEmpty()) {
        if (auto found = FindProjectTemplates(allocator_, engineDirectory_.View(), templates_);
            !found) {
            if (found.Error() == ErrorCode::OutOfMemory) {
                return found;
            }

            Log::Warning(LogEditorFramework, "The project templates could not be read ({Error})",
                         ErrorCodeName(found.Error()));
        }
    }

    for (const ProjectTemplate& entry : templates_) {
        const Pictures pictures{
            .icon = RegisterPicture(entry.templateName.View(), {}, entry.icon.View()),
            .preview =
                RegisterPicture(entry.templateName.View(), PreviewSuffix, entry.preview.View())};
        if (auto added = pictures_.TryPushBack(pictures); !added) {
            return Result<void>::Failure(added.Error());
        }

        // 이름 순으로 한 번씩 넣는다. 대소문자만 다른 이름은 한 분류이고 먼저 온 철자를 보인다.
        usize at = 0;
        while (at < categories_.Size() &&
               CompareIgnoringAsciiCase(categories_[at].View(), entry.category.View()) < 0) {
            ++at;
        }

        if (at < categories_.Size() &&
            EqualsIgnoringAsciiCase(categories_[at].View(), entry.category.View())) {
            continue;
        }

        String name(allocator_);
        Result<void> kept = name.TryAssign(entry.category.View());
        if (kept) {
            kept = categories_.TryInsert(Move(name), at);
        }

        if (!kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

ui::VectorImageKey NewProjectView::RegisterPicture(StringView templateName, StringView suffix,
                                                   StringView path) noexcept {
    if (path.IsEmpty()) {
        return {};
    }

    StringBuilder<> name(allocator_);
    Array<uint8> bytes(allocator_);
    bool existed = false;
    Result<void> read = name.TryAppendFormat("{}{}{}", TemplatePicturePrefix, templateName, suffix);
    if (read) {
        read = ReadWholeFile(platform::PhysicalFileSystem(), path, MaxTemplatePictureBytes, bytes,
                             existed);
    }

    if (read && existed) {
        auto registered = images_.Register(name.View(), bytes.View());
        if (registered) {
            return registered.Value();
        }

        // 앞서 열었던 창이 이미 등록했다.
        if (registered.Error() == ErrorCode::AlreadyExists) {
            return ui::VectorImageKey::FromPath(name.View());
        }

        read = Result<void>::Failure(registered.Error());
    }

    Log::Warning(LogEditorFramework, "The template picture {Path} could not be used ({Error})",
                 path, read ? StringView("missing") : StringView(ErrorCodeName(read.Error())));
    return {};
}

bool NewProjectView::HasImage(ui::VectorImageKey key) const noexcept {
    for (usize index = 0; index < images_.ImageCount(); ++index) {
        if (images_.ImageKey(index) == key) {
            return true;
        }
    }

    return false;
}

Result<void> NewProjectView::ChooseFirstPlace(StringView documentsDirectory) noexcept {
    // 앞서 만든 위치 가운데 아직 있는 첫 폴더, 없으면 문서 폴더 아래다. 폴더는 만들 때 생긴다.
    String location(allocator_);
    Result<void> chosen = Result<void>::Success();
    for (usize index = 0; index < created_.Count() && location.IsEmpty(); ++index) {
        if (ProjectFolderExists(created_.At(index))) {
            chosen = location.TryAssign(created_.At(index));
        }
    }

    if (chosen && location.IsEmpty() && !documentsDirectory.IsEmpty()) {
        chosen = location.TryAssign(documentsDirectory);
        if (chosen) {
            chosen = location.TryAppend(DefaultLocationFolder);
        }
    }

    String name(allocator_);
    if (chosen) {
        const ProjectTemplate* selected = SelectedTemplate();
        chosen = MakeDefaultProjectName(
            allocator_,
            {.location = location.View(),
             .templateName = selected != nullptr ? selected->templateName.View() : StringView(),
             .engineDirectory = engineDirectory_.View(),
             .sdkRoot = sdkRoot_.View()},
            name);
    }

    if (chosen) {
        chosen = ShowLocation(location.View());
    }

    if (chosen) {
        chosen = nameBox_->Editor().SetText(name.View());
    }

    return chosen;
}

Result<SharedPtr<ui::TextLabel>> NewProjectView::MakeLabel(const Text& text) noexcept {
    return ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
}

Result<SharedPtr<ui::NoticeBox>> NewProjectView::MakeErrorBox() noexcept {
    auto box = SharedPtr<ui::NoticeBox>::TryMake(allocator_, allocator_, shaper_);
    if (!box) {
        return box;
    }

    ui::NoticeBoxStyle style = ui::DefaultNoticeBoxStyle();
    style.padding = ErrorPadding;
    style.leadingInset = ErrorSideInset;
    style.trailingInset = ErrorSideInset;
    style.iconSize = ErrorIconSize;
    Result<void> built =
        box.Value()->Initialize({.kind = ui::NoticeKind::Error, .autoWrap = false});
    if (built) {
        built = box.Value()->SetStyle(style);
    }

    if (!built) {
        return Result<SharedPtr<ui::NoticeBox>>::Failure(built.Error());
    }

    box.Value()->SetVisibility(ui::Visibility::Collapsed);
    return box;
}

Result<SharedPtr<ui::EditableTextBox>> NewProjectView::MakeTextBox() noexcept {
    const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                 .writeClipboardText = &platform::WriteClipboardText};
    auto box =
        SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, clipboard, false);
    if (!box) {
        return box;
    }

    if (auto ready = box.Value()->Initialize({}, ui::NormalFontSize); !ready) {
        return Result<SharedPtr<ui::EditableTextBox>>::Failure(ready.Error());
    }

    NewProjectView* self = this;
    box.Value()->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [self](StringView) noexcept { self->Check(true); }));
    return box;
}

Result<SharedPtr<ui::Element>> NewProjectView::BuildCategories() noexcept {
    auto source = SharedPtr<ProjectCategorySource>::TryMake(allocator_, *this);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!source || !frame || !box) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    categorySource_ = source.Value();
    auto list =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, categorySource_.ToSharedRef());
    if (!list) {
        return Result<SharedPtr<ui::Element>>::Failure(list.Error());
    }

    categoryList_ = list.Value();
    categoryList_->SetSelectionMode(ui::ListSelectionMode::Single);
    categoryList_->SetRowPainting(ui::ListRowPainting::TextColor);
    categoryList_->SetSelectOnNavigation(true);
    NewProjectView* self = this;
    categoryList_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [self](ui::SelectionCause) noexcept { self->OnCategoryChanged(); }));
    Result<void> built = categoryList_->SetRowHeight(ProjectCategoryTileHeight);
    // UE ProjectBrowser.MajorCategory.ViewBorder다.
    if (built) {
        built = frame.Value()->SetStyleBrush(
            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, CategoryListRadius));
    }

    if (built) {
        built = frame.Value()->TryAddChild(categoryList_);
    }

    if (built) {
        built = box.Value()->SetWidthOverride(ProjectCategoryTileWidth);
    }

    if (built) {
        built = box.Value()->TryAddChild(frame.Value());
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(box.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> NewProjectView::BuildDetails() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto preview = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty({}), DetailNameFont);
    auto description = MakeLabel(ui::BlankIfEmpty({}));
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!stack || !preview || !name || !description || !scroll || !box || !column) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    preview_ = preview.Value();
    detailName_ = name.Value();
    description_ = description.Value();
    preview_->SetDesiredSize(PreviewSize);
    detailName_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    Result<void> built = preview_->SetStyleBrush(ui::StyleBrush::None());
    if (built) {
        built = detailName_->SetLayoutOptions(PreviewSize.x, text::TextAlignment::Left, true);
    }

    if (built) {
        built =
            description_->SetLayoutOptions(DescriptionWrapWidth, text::TextAlignment::Left, true);
    }

    if (built) {
        built = scroll.Value()->TryAddChild(description_);
    }

    if (built) {
        built = box.Value()->SetWidthOverride(DescriptionWidth);
    }

    if (built) {
        built = box.Value()->TryAddChild(scroll.Value());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(
            preview_, {.after = PreviewBottom, .alignment = ui::StackAlignment::Start});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(detailName_, {.after = DetailNameBottom});
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.alignment = ui::StackAlignment::Start;
        built = stack.Value()->TryAddSlot(box.Value(), slot);
    }

    if (built) {
        built = column.Value()->SetWidthOverride(PreviewSize.x);
    }

    if (built) {
        built = column.Value()->TryAddChild(stack.Value());
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(column.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> NewProjectView::BuildTemplateArea() noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto source = SharedPtr<ProjectTemplateSource>::TryMake(allocator_, *this);
    auto separator =
        SharedPtr<ui::Separator>::TryMake(allocator_, allocator_, ui::Orientation::Vertical);
    if (!row || !source || !separator) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    templateSource_ = source.Value();
    auto tiles =
        SharedPtr<ui::TileView>::TryMake(allocator_, allocator_, templateSource_.ToSharedRef());
    auto categories = BuildCategories();
    auto details = BuildDetails();
    if (!tiles || !categories || !details) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    templateList_ = tiles.Value();
    templateList_->SetSelectionMode(ui::ListSelectionMode::Single);
    templateList_->SetRowPainting(ui::ListRowPainting::TextColor);
    templateList_->SetSelectOnNavigation(true);
    NewProjectView* self = this;
    templateList_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [self](ui::SelectionCause) noexcept { self->OnTemplateChanged(); }));
    Result<void> built = templateList_->SetTileWidth(HomeTileWidth, false);
    if (built) {
        built = templateList_->SetRowHeight(HomeTileHeight);
    }

    if (built) {
        built = separator.Value()->SetThickness(SeparatorThickness);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            categories.Value(),
            {.after = CategoryGap, .crossBefore = CategoryTop, .crossAfter = NewProjectSectionGap});
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.crossBefore = TopMargin;
        built = row.Value()->TryAddSlot(templateList_, slot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(separator.Value(), {.after = DetailsGap});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            details.Value(), {.crossBefore = TopMargin, .crossAfter = NewProjectSectionGap});
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

Result<SharedPtr<ui::Element>> NewProjectView::BuildPlaceArea() noexcept {
    auto area = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!area || !box) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> built = AddPlaceRow(*area.Value());
    if (built) {
        built = AddButtonRow(*area.Value());
    }

    if (built) {
        built = box.Value()->SetHeightOverride(PlaceAreaHeight);
    }

    if (built) {
        built = box.Value()->TryAddChild(area.Value());
    }

    return built ? Result<SharedPtr<ui::Element>>::Success(box.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(built.Error());
}

Result<void> NewProjectView::AddPlaceRow(ui::VerticalStack& area) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto errorRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto locationLabel = MakeLabel(LocationText);
    // 오류 상자를 위치 칸에 맞추는 자리다. 이름표와 같은 글이라 언어가 바뀌어도 폭이 같다.
    auto errorIndent = MakeLabel(LocationText);
    auto nameLabel = MakeLabel(NameText);
    auto location = MakeTextBox();
    auto name = MakeTextBox();
    auto nameSize = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto browse = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto error = MakeErrorBox();
    if (!row || !errorRow || !locationLabel || !errorIndent || !nameLabel || !location || !name ||
        !nameSize || !browse || !icon || !error) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    locationBox_ = location.Value();
    nameBox_ = name.Value();
    browseButton_ = browse.Value();
    placeError_ = error.Value();
    NewProjectView* self = this;
    icon.Value()->SetDesiredSize(BrowseIconSize);
    errorIndent.Value()->SetVisibility(ui::Visibility::Hidden);
    Result<void> built =
        icon.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(BrowseIcon, BrowseIconSize));
    if (built) {
        built = browseButton_->Construct(ui::Button::Args{
            .content = icon.Value(), .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                                         self->onBrowse_.ExecuteIfBound();
                                     })});
    }

    if (built) {
        built = browseButton_->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*browseButton_, allocator_, shaper_, BrowseToolTipText);
    }

    if (built) {
        built = nameSize.Value()->SetWidthOverride(NameBoxWidth);
    }

    if (built) {
        built = nameSize.Value()->TryAddChild(nameBox_);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            locationLabel.Value(),
            {.after = LabelGap, .crossBefore = LabelTop, .alignment = ui::StackAlignment::Start});
    }

    // 위치 칸은 창이 좁으면 줄어든다(UE는 고정 595).
    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.maxSize = LocationBoxWidth;
        slot.alignment = ui::StackAlignment::Start;
        built = row.Value()->TryAddSlot(locationBox_, slot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(browseButton_, {.before = BrowseLeft,
                                                        .crossBefore = BrowseTop,
                                                        .alignment = ui::StackAlignment::Start});
    }

    if (built) {
        built =
            row.Value()->TryAddSlot(nameLabel.Value(), {.before = NameLabelLeft,
                                                        .after = LabelGap,
                                                        .crossBefore = LabelTop,
                                                        .alignment = ui::StackAlignment::Start});
    }

    if (built) {
        built = row.Value()->TryAddSlot(nameSize.Value(), {.alignment = ui::StackAlignment::Start});
    }

    if (built) {
        built = errorRow.Value()->TryAddSlot(errorIndent.Value(), {.after = LabelGap});
    }

    if (built) {
        built = errorRow.Value()->TryAddSlot(placeError_, ui::Auto);
    }

    if (built) {
        built = area.TryAddSlot(row.Value(), {.before = PlaceTop, .crossBefore = PlaceLeft});
    }

    // 남는 높이를 채워 단추 줄을 바닥에 둔다.
    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.before = ErrorTop;
        slot.crossBefore = PlaceLeft;
        slot.mainAlignment = ui::StackAlignment::Start;
        built = area.TryAddSlot(errorRow.Value(), slot);
    }

    return built;
}

Result<void> NewProjectView::AddButtonRow(ui::VerticalStack& area) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto statusRow = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto indicator = SharedPtr<ui::ActivityIndicator>::TryMake(allocator_, allocator_, false);
    auto status = MakeLabel(ui::BlankIfEmpty({}));
    auto error = MakeErrorBox();
    auto create = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    auto cancel = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto cancelLabel = MakeLabel(ui::CommonText::Cancel);
    if (!row || !statusRow || !indicator || !status || !error || !create || !cancel ||
        !cancelLabel) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    statusRow_ = statusRow.Value();
    indicator_ = indicator.Value();
    status_ = status.Value();
    globalError_ = error.Value();
    createButton_ = create.Value();
    cancelButton_ = cancel.Value();
    // 쉬는 동안에도 자리를 지켜 단추를 오른쪽으로 민다.
    statusRow_->SetVisibility(ui::Visibility::Hidden);
    indicator_->SetAnimating(false);
    NewProjectView* self = this;
    Result<void> built = ui::EnableEllipsis(*status_, allocator_, shaper_, ui::NormalFontSize);
    if (built) {
        built = statusRow_->TryAddSlot(
            indicator_, {.after = StatusGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.alignment = ui::StackAlignment::Center;
        built = statusRow_->TryAddSlot(status_, slot);
    }

    if (built) {
        built = createButton_->Initialize(
            {.kind = ui::ActionButtonKind::Primary,
             .text = CreateText,
             .onClicked = Delegate<void()>::CreateLambda(
                 [self]() noexcept { self->onCreate_.ExecuteIfBound(); })});
    }

    if (built) {
        built = createButton_->BindEnabled(
            Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanCreate(); }));
    }

    if (built) {
        built = cancelButton_->Construct(
            ui::Button::Args{.content = cancelLabel.Value(),
                             .horizontalAlignment = ui::StackAlignment::Center,
                             .verticalAlignment = ui::StackAlignment::Center,
                             .onClicked = Delegate<void()>::CreateLambda(
                                 [self]() noexcept { self->onCancel_.ExecuteIfBound(); })});
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.before = PlaceLeft;
        slot.alignment = ui::StackAlignment::Center;
        built = row.Value()->TryAddSlot(statusRow_, slot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            globalError_, {.before = ButtonGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            createButton_,
            {.before = ButtonGap, .after = ButtonGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            cancelButton_, {.before = ButtonGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = area.TryAddSlot(row.Value(), {.after = TopMargin});
    }

    return built;
}

Text NewProjectView::CategoryName(usize index) const noexcept {
    return Text::FromValue(index < categories_.Size() ? categories_[index].View() : StringView());
}

ui::VectorImageKey NewProjectView::CategoryPicture(usize index) const noexcept {
    StringBuilder<> path(allocator_);
    if (index < categories_.Size() &&
        path.TryAppendFormat("{}{}", CategoryPicturePrefix, categories_[index].View())) {
        const ui::VectorImageKey key = ui::VectorImageKey::FromPath(path.View());
        if (HasImage(key)) {
            return key;
        }
    }

    return DefaultCategoryPicture;
}

Result<void> NewProjectView::SelectCategory(usize index) noexcept {
    if (!categoryList_ || index >= categories_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return categoryList_->SelectIndex(static_cast<uint32>(index));
}

HomeTile::Content NewProjectView::TemplateContent(usize index) const noexcept {
    HomeTile::Content content;
    if (index < shown_.Size()) {
        content.name = Text::FromValue(templates_[shown_[index]].displayName.View());
        content.picture = pictures_[shown_[index]].icon;
    }

    return content;
}

Result<void> NewProjectView::SelectTemplate(usize index) noexcept {
    if (!templateList_ || index >= shown_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return templateList_->SelectIndex(static_cast<uint32>(index));
}

const ProjectTemplate* NewProjectView::SelectedTemplate() const noexcept {
    return template_ < shown_.Size() ? &templates_[shown_[template_]] : nullptr;
}

void NewProjectView::OnCategoryChanged() noexcept {
    const Optional<uint64> key = categoryList_->SelectedKey();
    const usize index = key ? IndexOf(key.Value()) : categories_.Size();
    if (index >= categories_.Size()) {
        return;
    }

    category_ = index;
    shown_.Clear();
    for (usize entry = 0; entry < templates_.Size(); ++entry) {
        if (!EqualsIgnoringAsciiCase(templates_[entry].category.View(),
                                     categories_[category_].View())) {
            continue;
        }

        if (auto added = shown_.TryPushBack(entry); !added) {
            Log::Warning(LogEditorFramework, "A project template could not be listed ({Error})",
                         ErrorCodeName(added.Error()));
            break;
        }
    }

    template_ = 0;
    templateList_->ClearSelection();
    templateList_->Refresh();
    if (auto selected = SelectTemplate(0); !selected) {
        Log::Warning(LogEditorFramework,
                     "The first project template could not be selected "
                     "({Error})",
                     ErrorCodeName(selected.Error()));
    }

    ShowDetails();
    Check(true);
}

void NewProjectView::OnTemplateChanged() noexcept {
    const Optional<uint64> key = templateList_->SelectedKey();
    const usize index = key ? IndexOf(key.Value()) : shown_.Size();
    if (index >= shown_.Size()) {
        return;
    }

    template_ = index;
    ShowDetails();
    Check(true);
}

void NewProjectView::ShowDetails() noexcept {
    const ProjectTemplate* selected = SelectedTemplate();
    const ui::VectorImageKey picture =
        selected != nullptr ? pictures_[shown_[template_]].preview : ui::VectorImageKey{};
    Result<void> shown = preview_->SetStyleBrush(
        picture.IsNull() ? ui::StyleBrush::None()
                         : ui::StyleBrush::Svg(picture, PreviewSize, ui::ThemeSlot::White));
    const Text name =
        Text::FromValue(selected != nullptr ? selected->displayName.View() : StringView());
    const Text description =
        Text::FromValue(selected != nullptr ? selected->description.View() : StringView());
    if (shown) {
        shown = detailName_->BindText(ui::BlankIfEmpty(name), shaper_, DetailNameFont);
    }

    if (shown) {
        shown = ui::BindPlainLabel(*description_, shaper_, ui::BlankIfEmpty(description),
                                   ui::NormalFontSize);
    }

    if (!shown) {
        Log::Warning(LogEditorFramework,
                     "The project template details could not be shown "
                     "({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

NewProjectPlace NewProjectView::Place() const noexcept {
    const ProjectTemplate* selected = SelectedTemplate();
    return {.location = Location(),
            .name = Name(),
            .templateName = selected != nullptr ? selected->templateName.View() : StringView(),
            .engineDirectory = engineDirectory_.View(),
            .sdkRoot = sdkRoot_.View()};
}

void NewProjectView::ClearCallbacks() noexcept {
    onCreate_ = {};
    onCancel_ = {};
    onBrowse_ = {};
}

void NewProjectView::Validate() noexcept {
    Check(false);
}

void NewProjectView::Check(bool inputChanged) noexcept {
    // 만드는 동안에는 만든 폴더가 문제로 보이므로 보지 않는다.
    if (!initialized_ || busy_) {
        return;
    }

    const auto checked = CheckNewProject(allocator_, Place());
    const bool failed = !checked;
    const NewProjectProblem problem = checked ? checked.Value() : NewProjectProblem::None;
    if (!inputChanged && failed == checkFailed_ && problem == problem_) {
        return;
    }

    if (failed && !checkFailed_) {
        Log::Warning(LogEditorFramework, "The new project folder could not be checked ({Error})",
                     ErrorCodeName(checked.Error()));
    }

    checkFailed_ = failed;
    problem_ = problem;
    ShowError(*placeError_, failed ? Text(CheckFailedText) : ProblemText(problem));
}

Text NewProjectView::ProblemText(NewProjectProblem problem) const noexcept {
    switch (problem) {
    case NewProjectProblem::None:
        return {};
    case NewProjectProblem::BadLocation:
        return BadLocationText;
    case NewProjectProblem::NameMissing:
        return NameMissingText;
    case NewProjectProblem::NameHasSpace:
        return NameHasSpaceText;
    case NewProjectProblem::NameStart:
        return NameStartText;
    case NewProjectProblem::NameCharacters: {
        String characters(allocator_);
        if (auto collected = CollectBadProjectNameCharacters(Name(), characters); !collected) {
            Log::Warning(LogEditorFramework,
                         "The characters of the project name could not be listed ({Error})",
                         ErrorCodeName(collected.Error()));
        }

        return NameCharactersText.Format({{"Characters", Text::FromValue(characters.View())}});
    }
    case NewProjectProblem::NameLength:
        return NameLengthText.Format({{"Min", static_cast<int64>(MinProjectNameLength)},
                                      {"Max", static_cast<int64>(MaxProjectNameLength)}});
    case NewProjectProblem::NameReserved:
        return NameReservedText.Format({{"Name", Text::FromValue(Name())}});
    case NewProjectProblem::NameHasTemplate:
        return NameHasTemplateText.Format({{"Template", Text::FromValue(Place().templateName)}});
    case NewProjectProblem::PathTooLong:
        return PathTooLongText.Format({{"Max", static_cast<int64>(MaxProjectPathLength)}});
    case NewProjectProblem::UnderEngine:
        return UnderEngineText;
    case NewProjectProblem::UnderSdk:
        return UnderSdkText;
    case NewProjectProblem::FolderNotEmpty:
        return FolderNotEmptyText;
    }

    return {};
}

void NewProjectView::ShowError(ui::NoticeBox& box, const Text& message) noexcept {
    if (message.IsEmpty()) {
        box.SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    if (auto bound = box.SetMessage(message); !bound) {
        Log::Warning(LogEditorFramework, "A new project error could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }

    box.SetVisibility(ui::Visibility::Visible);
}

Result<void> NewProjectView::SetLocation(StringView location) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = ShowLocation(location);
    Check(true);
    return set;
}

Result<void> NewProjectView::ShowLocation(StringView location) noexcept {
    // UE도 MakePlatformFilename으로 바꿔 보인다.
    auto shown = Path::MakePlatformFilename(allocator_, location);
    return shown ? locationBox_->Editor().SetText(shown.Value().View())
                 : Result<void>::Failure(shown.Error());
}

Result<void> NewProjectView::SetName(StringView name) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = nameBox_->Editor().SetText(name);
    Check(true);
    return set;
}

StringView NewProjectView::Location() const noexcept {
    return locationBox_ ? locationBox_->Editor().GetText().TrimAscii() : StringView();
}

StringView NewProjectView::Name() const noexcept {
    return nameBox_ ? nameBox_->Editor().GetText() : StringView();
}

bool NewProjectView::CanCreate() const noexcept {
    return initialized_ && !busy_ && hasBuildTool_ && !checkFailed_ &&
           problem_ == NewProjectProblem::None && SelectedTemplate() != nullptr;
}

void NewProjectView::SetBusy(bool busy) noexcept {
    if (!initialized_ || busy_ == busy) {
        return;
    }

    busy_ = busy;
    ui::Element* const inputs[] = {categoryList_.Get(), templateList_.Get(), locationBox_.Get(),
                                   nameBox_.Get(), browseButton_.Get()};
    for (ui::Element* input : inputs) {
        input->SetEnabled(!busy);
    }

    indicator_->SetAnimating(busy);
    statusRow_->SetVisibility(busy ? ui::Visibility::HitTestInvisible : ui::Visibility::Hidden);
    // 만들다 만 폴더나 이름이 다시 문제일 수 있다.
    Check(true);
}

void NewProjectView::SetStatus(const Text& status) noexcept {
    if (!initialized_) {
        return;
    }

    if (auto bound =
            ui::BindPlainLabel(*status_, shaper_, ui::BlankIfEmpty(status), ui::NormalFontSize);
        !bound) {
        Log::Warning(LogEditorFramework, "The new project status could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

Vec2 NewProjectView::ComputeDesiredSize(float) const noexcept {
    return root_ ? root_->GetDesiredSize() : Vec2{};
}

Result<void> NewProjectView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return root_ ? root_->ArrangeIfNeeded(
                       geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                 : Result<void>::Success();
}

ui::KeyReply NewProjectView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // Escape는 Cancel이다(Open Project 창과 같다).
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat &&
        key.input.key == input::Key::Escape && onCancel_.IsBound()) {
        onCancel_.ExecuteIfBound();
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::editor
