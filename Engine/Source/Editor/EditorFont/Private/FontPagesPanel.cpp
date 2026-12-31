#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPagesPanel.h"

#include "EditorFontLog.h"
#include "FontIssueMarker.h"
#include "FontPageTextures.h"
#include "FontPageTile.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontValidation.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// Docs/Design/Font 17.7·17.10절.
namespace rocks::editor {

namespace {

namespace font_pages_panel_file {

constexpr TextLiteral ListNameText = Loc("FontEditor.Pages.ListName", "Texture pages");
constexpr TextLiteral NoPagesText =
    Loc("FontEditor.Pages.NoPages", "This font has no texture pages. Bake the font again.");
constexpr TextLiteral UnreadableText =
    Loc("FontEditor.Pages.Unreadable", "The texture pages could not be read ({Error}).");
constexpr TextLiteral MissingPageText = Loc("FontEditor.Pages.MissingPage", "Missing page");
constexpr TextLiteral UndrawablePageText =
    Loc("FontEditor.Pages.UndrawablePage", "This page could not be shown ({Error}).");

// 아직 재지 않은 행의 높이이자 가장 낮은 행이다.
constexpr float MinPageHeight = 8.0f;

} // namespace font_pages_panel_file

} // namespace

using namespace font_pages_panel_file;

// 목록의 행 소스다. 키는 페이지의 번호다.
class FontPagesPanel::RowSource final : public ui::TableRowSource {
public:
    explicit RowSource(FontPagesPanel& panel) noexcept : panel_(panel) {
    }

    uint32 RootCount() const noexcept override {
        return static_cast<uint32>(panel_.pages_.Size());
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index;
    }

    Optional<uint32> FindRootIndex(uint64 key) const noexcept override {
        return key < panel_.pages_.Size() ? Optional<uint32>(static_cast<uint32>(key))
                                          : Optional<uint32>();
    }

    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override {
        using Made = Result<SharedPtr<ui::Element>>;
        auto tile = SharedPtr<FontPageTile>::TryMake(allocator, allocator, panel_.args_.shaper);
        if (!tile) {
            return Made::Failure(tile.Error());
        }

        const auto built = tile.Value()->Initialize();
        return built ? Made::Success(tile.Value()) : Made::Failure(built.Error());
    }

    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override {
        return panel_.ShowTile(ui::StaticElementCast<FontPageTile>(row),
                               static_cast<uint32>(item.key));
    }

    void SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept override {
        ui::StaticElementCast<FontPageTile>(row).SetSelected(selected);
    }

private:
    FontPagesPanel& panel_;
};

FontPagesPanel::FontPagesPanel(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      update_(*this, Delegate<void()>::CreateRaw(this, &FontPagesPanel::Refresh)),
      pages_(allocator), issues_(allocator) {
}

FontPagesPanel::~FontPagesPanel() noexcept {
    Release();
}

Result<void> FontPagesPanel::Initialize(FontPagesPanelArgs&& args) noexcept {
    if (body_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.document == nullptr || args.font.IsNull() || args.packages == nullptr ||
        !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    Result<void> built = SetSpacing(ui::DefaultStyleMetrics().spacing.small);
    if (built) {
        built = BuildNote();
    }

    if (built) {
        built = BuildList();
    }

    if (built) {
        update_.Request();
    }

    return built;
}

void FontPagesPanel::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    update_.Stop();
    if (list_) {
        list_->SetOnSelectionChanged({});
        list_->ReleaseAllRows();
        list_->Refresh();
    }

    pages_.Clear();
    args_ = {};
}

Result<void> FontPagesPanel::BuildNote() noexcept {
    auto note =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, args_.shaper);
    auto text =
        ui::MakePlainLabel(allocator_, args_.shaper, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    if (!note || !marker || !text) {
        return Result<void>::Failure(!text ? text.Error() : ErrorCode::OutOfMemory);
    }

    note_ = Move(note.Value());
    noteMarker_ = Move(marker.Value());
    noteText_ = Move(text.Value());
    note_->SetVisibility(ui::Visibility::Collapsed);
    const float inset = ui::DefaultStyleMetrics().spacing.small;
    Result<void> built = noteText_->SetLayoutOptions(0.0f, text::TextAlignment::Left, true);
    if (built) {
        built = note_->SetSpacing(inset);
    }

    if (built) {
        built = note_->TryAddSlot(SharedPtr<ui::Element>(noteMarker_), ui::Auto);
    }

    if (built) {
        built = note_->TryAddSlot(SharedPtr<ui::Element>(noteText_), ui::Fill(1.0f));
    }

    return built ? TryAddSlot(SharedPtr<ui::Element>(note_), ui::Auto) : Move(built);
}

Result<void> FontPagesPanel::BuildList() noexcept {
    auto body = SharedPtr<ui::Grid>::TryMake(allocator_, allocator_);
    auto source = SharedPtr<RowSource>::TryMake(allocator_, *this);
    auto scroll =
        SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto width = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::ScrollBar>::TryMake(allocator_, allocator_);
    auto message =
        ui::MakePlainLabel(allocator_, args_.shaper, Text(NoPagesText), ui::NormalFontSize);
    if (!body || !source || !scroll || !width || !bar || !message) {
        return Result<void>::Failure(!message ? message.Error() : ErrorCode::OutOfMemory);
    }

    auto list =
        SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, source.Value().ToSharedRef());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    body_ = Move(body.Value());
    source_ = Move(source.Value());
    width_ = Move(width.Value());
    bar_ = Move(bar.Value());
    message_ = Move(message.Value());
    list_ = Move(list.Value());
    message_->SetVisibility(ui::Visibility::Collapsed);

    list_->SetRowHeightMode(ui::ListRowHeightMode::Measured);
    list_->SetSelectionMode(ui::ListSelectionMode::Single);
    // 고른 모양은 타일이 그린다. 목록의 바탕은 체크무늬 옆의 빈 자리까지 칠한다.
    list_->SetRowPainting(ui::ListRowPainting::TextColor);
    list_->SetExternalScrollBar(bar_);
    list_->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [this](ui::SelectionCause) noexcept { NotifyChosen(); }));

    const float inset = ui::DefaultStyleMetrics().spacing.small;
    Result<void> built = list_->SetRowHeight(MinPageHeight);
    if (built) {
        built = list_->SetAccessibility(Text(ListNameText), {}, ui::AccessibleBehavior::Custom,
                                        ui::AccessibleBehavior::Auto, true);
    }

    if (built) {
        built = message_->SetLayoutOptions(0.0f, text::TextAlignment::Left, true);
    }

    if (built) {
        built = body_->SetColumnFill(0, 1.0f);
    }

    if (built) {
        built = body_->SetRowFill(0, 1.0f);
    }

    if (built) {
        built = width_->TryAddChild(SharedPtr<ui::Element>(list_));
    }

    if (built) {
        built = scroll.Value()->TryAddChild(SharedPtr<ui::Element>(width_));
    }

    if (built) {
        built = body_->TryAddSlot(SharedPtr<ui::Element>(scroll.Value()), {});
    }

    if (built) {
        built = body_->TryAddSlot(SharedPtr<ui::Element>(bar_), {.column = 1});
    }

    if (built) {
        built = body_->TryAddSlot(
            SharedPtr<ui::Element>(message_),
            {.padding = {inset, inset, inset, inset}, .vertical = ui::StackAlignment::Start});
    }

    return built ? TryAddSlot(SharedPtr<ui::Element>(body_), ui::Fill(1.0f)) : Move(built);
}

Result<void> FontPagesPanel::Arrange(const ui::Geometry& geometry) noexcept {
    update_.OnArranged();
    auto arranged = StackPanel::Arrange(geometry);
    if (arranged && bar_) {
        // 손잡이는 목록이 맞춘다. 자리는 늘 두어, 넘침이 바뀔 때 페이지가 옆으로 움직이지 않는다.
        bar_->SetVisibility(list_->IsScrollbarVisible() ? ui::Visibility::Visible
                                                        : ui::Visibility::Hidden);
    }

    return arranged;
}

void FontPagesPanel::Invalidate() noexcept {
    isStale_ = true;
    update_.Request();
}

void FontPagesPanel::AnnounceChosen() noexcept {
    announces_ = true;
    Invalidate();
}

void FontPagesPanel::Refresh() noexcept {
    if (released_ || !list_) {
        return;
    }

    if (isStale_) {
        isStale_ = false;
        const Result<void> updated = Update();
        if (!updated && updated.Error() != reported_) {
            Log::Warning(LogEditorFont, "The font pages could not be updated ({Error})",
                         ErrorCodeName(updated.Error()));
        }

        reported_ = updated ? ErrorCode::None : updated.Error();
    }

    // 고른 것과 그 텍스처가 그대로면 알리지 않는다.
    const Optional<uint32> chosen = ChosenIndex();
    const FontPageView* const page = ChosenPage();
    const ObjectHandle texture = page != nullptr ? page->texture : ObjectHandle{};
    if (!announces_ && chosen == toldIndex_ && texture == toldTexture_) {
        return;
    }

    announces_ = false;
    toldIndex_ = chosen;
    toldTexture_ = texture;
    args_.chosenChanged.ExecuteIfBound();
}

Result<void> FontPagesPanel::Update() noexcept {
    const TransactionHistory& history = args_.document->History();
    Text problem;
    if (auto read = ReadFontPages(history, *args_.packages, args_.font, pages_); !read) {
        pages_.Clear();
        problem =
            Text::Format(UnreadableText, {{"Error", Text::FromValue(ErrorCodeName(read.Error()))}});
    } else if (pages_.IsEmpty()) {
        problem = Text(NoPagesText);
    }

    if (args_.textures != nullptr) {
        args_.textures->Keep(pages_.View());
    }

    float widest = 0.0f;
    for (const FontPageView& page : pages_) {
        widest = math::Max(widest, static_cast<float>(page.shape.width));
    }

    problem_ = Move(problem);
    message_->SetVisibility(problem_.IsEmpty() ? ui::Visibility::Collapsed
                                               : ui::Visibility::Visible);
    // 페이지의 내용은 번호가 같아도 바뀐다. 텍스처는 화소가 바뀐 것만 다시 올린다.
    list_->Refresh();
    Result<void> updated =
        ui::BindPlainLabel(*message_, args_.shaper, ui::BlankIfEmpty(problem_), ui::NormalFontSize);
    if (updated) {
        updated = width_->SetWidthOverride(widest);
    }

    if (updated) {
        updated = ReadIssues();
    }

    return updated ? ShowNote() : Move(updated);
}

Result<void> FontPagesPanel::ReadIssues() noexcept {
    const TransactionHistory& history = args_.document->History();
    Array<FontIssue> found(allocator_);
    if (auto checked = ValidateFont(history.Registry(), history.Access(), args_.font, found);
        !checked) {
        return checked;
    }

    auto borrowed = history.Registry().Resolve<Font>(history.Access(), args_.font);
    const auto font = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    return font ? CollectFontPageIssues(found.View(), font.Value()->prebaked, issues_)
                : Result<void>::Failure(font.Error());
}

Result<void> FontPagesPanel::ShowNote() noexcept {
    const FontIssueNotes& notes = issues_.general;
    note_->SetVisibility(notes.IsEmpty() ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    if (auto shown = noteMarker_->Show(notes); !shown) {
        return shown;
    }

    return ui::BindPlainLabel(*noteText_, args_.shaper, ui::BlankIfEmpty(notes.text),
                              ui::NormalFontSize);
}

Result<void> FontPagesPanel::ShowTile(FontPageTile& tile, uint32 page) noexcept {
    if (page >= pages_.Size()) {
        return Result<void>::Success();
    }

    const FontPageView& view = pages_[page];
    const FontIssueNotes none;
    const FontIssueNotes& notes = page < issues_.pages.Size() ? issues_.pages[page] : none;
    if (view.texture.IsNull()) {
        return tile.Show(page, {}, ui::NoUiTexture, Text(MissingPageText), notes);
    }

    if (args_.textures == nullptr) {
        return tile.Show(page, view.shape, ui::NoUiTexture, {}, notes);
    }

    const auto texture = args_.textures->Load(view, FontPageTextureUse::Picture);
    return texture ? tile.Show(page, view.shape, texture.Value(), {}, notes)
                   : tile.Show(
                         page, {}, ui::NoUiTexture,
                         Text::Format(UndrawablePageText,
                                      {{"Error", Text::FromValue(ErrorCodeName(texture.Error()))}}),
                         notes);
}

void FontPagesPanel::NotifyChosen() noexcept {
    // 목록은 배치 중에도 알린다. 세부 보기를 바꾸는 일은 다음 프레임에 한다.
    update_.Request();
}

Optional<uint32> FontPagesPanel::ChosenIndex() const noexcept {
    const Optional<uint64> key = list_ ? list_->SelectedKey() : Optional<uint64>();
    return key && *key < pages_.Size() ? Optional<uint32>(static_cast<uint32>(*key))
                                       : Optional<uint32>();
}

const FontPageView* FontPagesPanel::ChosenPage() const noexcept {
    const Optional<uint32> index = ChosenIndex();
    return index && !pages_[*index].texture.IsNull() ? &pages_[*index] : nullptr;
}

Result<void> FontPagesPanel::Choose(uint32 page) noexcept {
    return page < pages_.Size() ? list_->SelectIndex(page)
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
