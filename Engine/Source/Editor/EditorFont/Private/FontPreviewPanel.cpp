#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPreviewPanel.h"

#include "EditedFontFile.h"
#include "EditedFontFiles.h"
#include "EditedFontSource.h"
#include "EditorFontLog.h"
#include "FontIssueText.h"
#include "FontMetricKey.h"
#include "FontMetricLabel.h"
#include "FontPageTextures.h"
#include "FontPages.h"
#include "FontPreviewSurface.h"
#include "PrebakedTextSample.h"
#include "PreviewFace.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontValidation.h>
#include <Font/PrebakedFontMetrics.h>
#include <Font/PrebakedTextLayout.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiWindowHost/Text/FontText.h>
#include <UiWindowHost/Text/FontTextShaper.h>

// Docs/Design/Font 17.8·17.9절.
namespace rocks::editor {

namespace {

namespace font_preview_panel_file {

constexpr TextLiteral InitialSampleText =
    Loc("FontEditor.Preview.SampleText", "The quick brown fox jumps over the lazy dog");
constexpr TextLiteral ScaleToolTipText =
    Loc("FontEditor.Preview.ScaleToolTip", "How many times the default size to draw the text");
constexpr TextLiteral MetricsText = Loc("FontEditor.Preview.DrawFontMetrics", "Draw Font Metrics");
constexpr TextLiteral MetricsToolTipText =
    Loc("FontEditor.Preview.DrawFontMetricsToolTip",
        "Draws the line height, the glyph bounds and the baseline over the preview text");
constexpr TextLiteral NoRendererText =
    Loc("FontEditor.Preview.NoRenderer", "The preview is not available here.");
constexpr TextLiteral UnreadableFontText =
    Loc("FontEditor.Preview.UnreadableFont", "The font could not be read ({Error}).");
constexpr TextLiteral NotBakedText =
    Loc("FontEditor.Preview.NotBaked", "This font has no characters. Bake the font again.");
constexpr TextLiteral UndrawableText =
    Loc("FontEditor.Preview.Undrawable", "The text could not be drawn with this font ({Error}).");

// 줄 사이와 이름 뒤의 간격이다(UE SFontEditorViewport와 같다).
constexpr float RowGap = 8.0f;
constexpr float NameGap = 12.0f;
constexpr float ScaleBoxMinWidth = 56.0f;

} // namespace font_preview_panel_file

} // namespace

using namespace font_preview_panel_file;

FontPreviewPanel::FontPreviewPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      shaper_(Move(shaper)),
      update_(*this, Delegate<void()>::CreateRaw(this, &FontPreviewPanel::Refresh)),
      rows_(allocator), sampleText_(allocator) {
}

FontPreviewPanel::~FontPreviewPanel() noexcept {
    Release();
}

Result<void> FontPreviewPanel::Initialize(FontPreviewPanelArgs&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    initialized_ = true;
    args_ = Move(args);
    if (!shaper_ || args_.document == nullptr || args_.font.IsNull() || args_.packages == nullptr ||
        args_.source == nullptr || args_.files == nullptr || args_.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.text != nullptr) {
        auto id = args_.source->Attach(*args_.text);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        attached_ = true;
        auto shaper =
            SharedPtr<ui::FontTextShaper>::TryMake(allocator_, allocator_, *args_.text, id.Value());
        if (!shaper) {
            return Result<void>::Failure(shaper.Error());
        }

        sampleShaper_ = SharedPtr<ui::TextShaper>(shaper.Value());
    }

    Result<void> built = SetSpacing(ui::DefaultStyleMetrics().spacing.xSmall);
    if (built) {
        built = BuildSamples();
    }

    if (built) {
        built = BuildControls();
    }

    if (built) {
        update_.Request();
    }

    return built;
}

void FontPreviewPanel::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    update_.Stop();
    colorPopup_.Release();
    if (surface_) {
        surface_->ReleaseColors();
    }

    if (prebaked_) {
        prebaked_->Clear();
    }

    // 레이블이 글꼴을 놓은 뒤에 소스에서 줄을 뺀다.
    while (!rows_.IsEmpty()) {
        RemoveLastRow();
    }

    shownRows_ = 0;
    sampleShaper_ = {};
    if (attached_) {
        // 다른 창이 소스를 계속 쓰면 이 창의 글꼴이 다음 글리프 비움까지 남으므로 지금 놓는다.
        args_.text->ReleaseUnusedFonts();
        args_.source->Detach();
        attached_ = false;
    }

    args_ = {};
}

Result<void> FontPreviewPanel::BuildSamples() noexcept {
    auto surface = SharedPtr<FontPreviewSurface>::TryMake(allocator_, allocator_);
    auto scroll =
        SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto grid = SharedPtr<ui::Grid>::TryMake(allocator_, allocator_);
    auto message =
        ui::MakePlainLabel(allocator_, shaper_, Text(NoRendererText), ui::NormalFontSize);
    auto key = MakeFontMetricKey(allocator_, shaper_);
    if (!surface || !scroll || !grid || !message || !key) {
        return Result<void>::Failure(!message ? message.Error()
                                     : !key   ? key.Error()
                                              : ErrorCode::OutOfMemory);
    }

    surface_ = Move(surface.Value());
    grid_ = Move(grid.Value());
    message_ = Move(message.Value());
    key_ = Move(key.Value());
    // 요소가 붙기 전에 그려도 고른 색이다. 묶은 뒤에는 다른 창이나 설정 창에서 바꾼 색도 따른다.
    const FontEditorPreferences* const preferences = args_.preferences;
    surface_->BindColors(Delegate<LinearColor()>::CreateLambda([preferences]() noexcept {
                             return preferences->ColorOf(FontPreviewColor::Background);
                         }),
                         Delegate<LinearColor()>::CreateLambda([preferences]() noexcept {
                             return preferences->ColorOf(FontPreviewColor::Foreground);
                         }));
    message_->SetVisibility(ui::Visibility::Collapsed);
    key_->SetVisibility(ui::Visibility::Collapsed);

    const float inset = ui::DefaultStyleMetrics().spacing.small;
    const Vec4 padding{inset, inset, inset, inset};
    Result<void> built = message_->SetLayoutOptions(0.0f, text::TextAlignment::Left, true);
    if (built) {
        built = surface_->SetColumnFill(0, 1.0f);
    }

    if (built) {
        built = surface_->SetRowFill(0, 1.0f);
    }

    if (built) {
        built = scroll.Value()->TryAddChild(SharedPtr<ui::Element>(grid_));
    }

    if (built) {
        built = surface_->TryAddSlot(SharedPtr<ui::Element>(scroll.Value()), {.padding = padding});
    }

    if (built) {
        built = surface_->TryAddSlot(SharedPtr<ui::Element>(message_),
                                     {.padding = padding, .vertical = ui::StackAlignment::Start});
    }

    if (built) {
        built = surface_->TryAddSlot(key_, {.layer = 1,
                                            .padding = padding,
                                            .horizontal = ui::StackAlignment::End,
                                            .vertical = ui::StackAlignment::End});
    }

    if (built) {
        built = colorPopup_.Initialize(allocator_, shaper_);
    }

    if (built) {
        built = surface_->TryAddSlot(colorPopup_.Anchor(), {.horizontal = ui::StackAlignment::Start,
                                                            .vertical = ui::StackAlignment::Start});
    }

    if (built && args_.isPrebaked) {
        built = BuildPrebakedSample();
    }

    return built ? TryAddSlot(SharedPtr<ui::Element>(surface_), ui::Fill(1.0f)) : Move(built);
}

Result<void> FontPreviewPanel::BuildPrebakedSample() noexcept {
    auto sample = SharedPtr<PrebakedTextSample>::TryMake(allocator_, allocator_);
    if (!sample) {
        return Result<void>::Failure(sample.Error());
    }

    prebaked_ = Move(sample.Value());
    return grid_->TryAddSlot(SharedPtr<ui::Element>(prebaked_),
                             {.horizontal = ui::StackAlignment::Start});
}

Result<void> FontPreviewPanel::BuildControls() noexcept {
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto textBox =
        SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform, false);
    auto scaleBox =
        SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, platform);
    auto metricsBox = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto metricsLabel =
        ui::MakePlainLabel(allocator_, shaper_, Text(MetricsText), ui::NormalFontSize);
    if (!row || !textBox || !scaleBox || !metricsBox || !metricsLabel) {
        return Result<void>::Failure(!metricsLabel ? metricsLabel.Error() : ErrorCode::OutOfMemory);
    }

    textBox_ = Move(textBox.Value());
    scaleBox_ = Move(scaleBox.Value());
    metricsBox_ = Move(metricsBox.Value());
    // 표시는 On Demand 글꼴의 배치에서 나온다.
    metricsBox_->SetVisibility(args_.isPrebaked ? ui::Visibility::Collapsed
                                                : ui::Visibility::Visible);

    // 처음 글은 창의 언어로 푼다. 풀지 못하면 원문이다.
    const Text initial(InitialSampleText);
    if (auto resolved = ResolveDisplayText(initial, sampleText_);
        !resolved && sampleText_.IsEmpty()) {
        if (auto assigned = sampleText_.TryAssign(initial.SourcePattern()); !assigned) {
            return assigned;
        }
    }

    FontPreviewPanel* self = this;
    Result<void> built = textBox_->Initialize(sampleText_.View(), ui::NormalFontSize);
    if (built) {
        textBox_->SetSelectAllTextWhenFocused(true);
        textBox_->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
            [self](StringView value) noexcept { self->SetPreviewText(value); }));
        built = scaleBox_->Initialize(ui::NormalFontSize, false);
    }

    if (built) {
        built = scaleBox_->SetNumericKind(ui::NumericKind::Float);
    }

    if (built) {
        built = scaleBox_->SetValueRange(static_cast<double>(MinFontPreviewScale),
                                         static_cast<double>(MaxFontPreviewScale));
    }

    if (built) {
        built = scaleBox_->SetValue(static_cast<double>(scale_));
    }

    if (built) {
        scaleBox_->SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
            [self](double value, ui::SpinCommitReason) noexcept {
                self->SetPreviewScale(static_cast<float>(value));
            }));
        built = ui::SetTextToolTip(*scaleBox_, allocator_, shaper_, Text(ScaleToolTipText));
    }

    if (built) {
        metricsBox_->SetOnChanged(
            Delegate<void(ui::CheckState)>::CreateLambda([self](ui::CheckState state) noexcept {
                self->SetDrawsMetrics(state == ui::CheckState::Checked);
            }));
        built = metricsBox_->AddLabel(SharedPtr<ui::Element>(metricsLabel.Value()));
    }

    if (built) {
        built = ui::SetTextToolTip(*metricsBox_, allocator_, shaper_, Text(MetricsToolTipText));
    }

    if (built) {
        built = row.Value()->SetSpacing(ui::DefaultStyleMetrics().spacing.xSmall);
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(textBox_), ui::Fill(1.0f));
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(scaleBox_),
            {.minSize = ScaleBoxMinWidth, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(metricsBox_),
                                        {.alignment = ui::StackAlignment::Center});
    }

    return built ? TryAddSlot(SharedPtr<ui::Element>(row.Value()), ui::Auto) : Move(built);
}

Result<void> FontPreviewPanel::Arrange(const ui::Geometry& geometry) noexcept {
    update_.OnArranged();
    return StackPanel::Arrange(geometry);
}

void FontPreviewPanel::Invalidate() noexcept {
    update_.Request();
}

void FontPreviewPanel::Refresh() noexcept {
    if (released_ || !grid_) {
        return;
    }

    const Result<void> updated = prebaked_ ? RefreshPrebaked() : RefreshRows();
    Report(updated ? ErrorCode::None : updated.Error());
    if (wantedPicker_) {
        const FontPreviewColor which = *wantedPicker_;
        wantedPicker_ = {};
        ShowColorPicker(which);
    }
}

Result<void> FontPreviewPanel::RefreshRows() noexcept {
    Text problem;
    CompositeFontView view(allocator_);
    if (!sampleShaper_) {
        problem = Text(NoRendererText);
    } else if (auto read = ReadCompositeFont(args_.document->History(), args_.font, view); !read) {
        problem = Text::Format(UnreadableFontText,
                               {{"Error", Text::FromValue(ErrorCodeName(read.Error()))}});
        view.families.Clear();
    } else if (view.families[0].entries.IsEmpty()) {
        problem = Text(FontIssueText(FontIssue::Kind::EmptyDefaultTypeface));
    }

    const bool hasRows = problem.IsEmpty();
    Result<void> updated = ShowProblem(Move(problem));
    if (hasRows && updated) {
        updated = SyncRows(view);
    } else {
        while (!rows_.IsEmpty()) {
            RemoveLastRow();
        }
    }

    shownRows_ = rows_.Size();
    key_->SetVisibility(drawsMetrics_ && shownRows_ != 0 ? ui::Visibility::HitTestInvisible
                                                         : ui::Visibility::Collapsed);
    return updated;
}

Result<void> FontPreviewPanel::RefreshPrebaked() noexcept {
    Text problem;
    Result<void> updated = Result<void>::Success();
    if (args_.pages == nullptr) {
        problem = Text(NoRendererText);
    } else {
        updated = SyncPrebaked(problem);
    }

    const bool isShown = updated && problem.IsEmpty();
    prebaked_->SetVisibility(isShown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!isShown) {
        prebaked_->Clear();
    }

    return updated ? ShowProblem(Move(problem)) : Move(updated);
}

Result<void> FontPreviewPanel::SyncPrebaked(Text& problem) noexcept {
    const TransactionHistory& history = args_.document->History();
    auto borrowed = history.Registry().Resolve<Font>(history.Access(), args_.font);
    const auto font = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    Array<FontPageView> pages(allocator_);
    if (auto read = font ? ReadFontPages(history, *args_.packages, args_.font, pages)
                         : Result<void>::Failure(font.Error());
        !read) {
        problem = Text::Format(UnreadableFontText,
                               {{"Error", Text::FromValue(ErrorCodeName(read.Error()))}});
        return Result<void>::Success();
    }

    const PrebakedFontData& data = font.Value()->prebaked;
    const float radius = data.distanceFieldRadius;
    const bool isField = radius != 0.0f;
    if (data.characters.IsEmpty() || pages.IsEmpty()) {
        problem = Text(NotBakedText);
        return Result<void>::Success();
    }

    if (isField && (!math::IsFinite(radius) || radius < 0.0f)) {
        problem = Text(FontIssueText(FontIssue::Kind::InvalidDistanceFieldRadius));
        return Result<void>::Success();
    }

    PrebakedFontMetrics metrics(allocator_);
    if (auto assigned = metrics.Assign(data); !assigned) {
        return assigned;
    }

    const float em = metrics.EmSize();
    if (isField && !(em > 0.0f)) {
        problem = Text(FontIssueText(FontIssue::Kind::MetricNotFinite));
        return Result<void>::Success();
    }

    PrebakedTextLayout line(allocator_);
    if (auto laid = LayPrebakedText(
            metrics, sampleText_.View(),
            {.verticalSpacing = metrics.Leading(), .lineBreaks = PrebakedLineBreaks::None}, line);
        !laid) {
        // 유한하지만 지나치게 큰 값이다. 까닭을 창에 보인다.
        if (laid.Error() == ErrorCode::Overflow) {
            problem = Text::Format(UndrawableText,
                                   {{"Error", Text::FromValue(ErrorCodeName(laid.Error()))}});
            return Result<void>::Success();
        }

        return laid;
    }

    // 이 글에 쓰는 페이지만 올린다. 올리지 못한 페이지의 까닭은 Texture Pages가 보인다.
    Array<ui::UiTextureId> textures(allocator_);
    if (auto sized = textures.TryResize(pages.Size()); !sized) {
        return sized;
    }

    for (const PrebakedTextQuad& quad : line.quads) {
        if (quad.page >= pages.Size() || textures[quad.page] != ui::NoUiTexture) {
            continue;
        }

        const auto texture =
            args_.pages->Load(pages[quad.page], isField ? FontPageTextureUse::DistanceField
                                                        : FontPageTextureUse::Picture);
        textures[quad.page] = texture ? texture.Value() : ui::NoUiTexture;
    }

    return prebaked_->Show(line, textures.View(), sampleText_.View(),
                           {.scale = scale_, .distanceFieldRadius = radius, .emSize = em});
}

void FontPreviewPanel::OpenColorPicker(FontPreviewColor which) noexcept {
    wantedPicker_ = which;
    update_.Request();
}

void FontPreviewPanel::ShowColorPicker(FontPreviewColor which) noexcept {
    FontEditorPreferences* const preferences = args_.preferences;
    const auto opened = colorPopup_.Open({}, preferences->ColorOf(which),
                                         Delegate<void(LinearColor)>::CreateLambda(
                                             [preferences, which](LinearColor chosen) noexcept {
                                                 // 실패는 설정을 쓰는 쪽이 남긴다.
                                                 (void)preferences->SetColor(which, chosen);
                                             }));
    if (!opened) {
        Log::Warning(LogEditorFont, "The font preview color picker could not open ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

Result<void> FontPreviewPanel::SyncRows(const CompositeFontView& view) noexcept {
    const Array<TypefaceEntryView>& entries = view.families[0].entries;
    // 벗어난 크기는 세부가 알리고 여기서는 잘라 그린다.
    baseSize_ =
        static_cast<float>(math::Clamp(view.defaultSize, MinDefaultFontSize, MaxDefaultFontSize));
    while (rows_.Size() > entries.Size()) {
        RemoveLastRow();
    }

    while (rows_.Size() < entries.Size()) {
        if (auto added = AddRow(); !added) {
            return added;
        }
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        if (auto synced = SyncRow(rows_[index], entries[index], view.usesLineOverrides); !synced) {
            return synced;
        }
    }

    return Result<void>::Success();
}

Result<void> FontPreviewPanel::AddRow() noexcept {
    auto key = TryNewGuid();
    auto name =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    auto sample = SharedPtr<FontMetricLabel>::TryMake(allocator_, allocator_);
    auto reason =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    if (!key || !name || !sample || !reason) {
        return Result<void>::Failure(!key      ? key.Error()
                                     : !name   ? name.Error()
                                     : !sample ? sample.Error()
                                               : reason.Error());
    }

    if (auto reserved = rows_.TryReserve(rows_.Size() + 1); !reserved) {
        return reserved;
    }

    const uint32 at = static_cast<uint32>(rows_.Size());
    const float top = at == 0 ? 0.0f : RowGap;
    sample.Value()->SetDrawsMetrics(drawsMetrics_);
    sample.Value()->SetVisibility(ui::Visibility::Collapsed);
    reason.Value()->SetVisibility(ui::Visibility::Collapsed);
    Result<void> added = grid_->TryAddSlot(
        SharedPtr<ui::Element>(name.Value()),
        {.row = at, .padding = {0.0f, top, 0.0f, 0.0f}, .vertical = ui::StackAlignment::Center});
    if (added) {
        added = grid_->TryAddSlot(SharedPtr<ui::Element>(sample.Value()),
                                  {.column = 1,
                                   .row = at,
                                   .padding = {NameGap, top, 0.0f, 0.0f},
                                   .horizontal = ui::StackAlignment::Start,
                                   .vertical = ui::StackAlignment::Center});
    }

    if (added) {
        added = grid_->TryAddSlot(SharedPtr<ui::Element>(reason.Value()),
                                  {.column = 1,
                                   .row = at,
                                   .padding = {NameGap, top, 0.0f, 0.0f},
                                   .horizontal = ui::StackAlignment::Start,
                                   .vertical = ui::StackAlignment::Center});
    }

    if (!added) {
        (void)grid_->RemoveChild(*sample.Value());
        (void)grid_->RemoveChild(*name.Value());
        return added;
    }

    return rows_.TryPushBack(Row{.font = {key.Value()},
                                 .name = Move(name.Value()),
                                 .sample = Move(sample.Value()),
                                 .reason = Move(reason.Value())});
}

void FontPreviewPanel::RemoveLastRow() noexcept {
    const usize last = rows_.Size() - 1;
    const ui::UiAssetKey font = rows_[last].font;
    (void)grid_->RemoveChild(*rows_[last].name);
    (void)grid_->RemoveChild(*rows_[last].sample);
    (void)grid_->RemoveChild(*rows_[last].reason);
    // 레이블이 글꼴을 놓은 뒤에 소스에서 뺀다.
    (void)rows_.TryRemoveAt(last);
    if (attached_) {
        args_.source->RemoveRow(font);
    }
}

Result<void> FontPreviewPanel::SyncRow(Row& row, const TypefaceEntryView& entry,
                                       bool useLineOverrides) noexcept {
    // 빈 이름은 조합 글꼴 패널처럼 "None"이다.
    String name(allocator_);
    NamePool* const names = args_.packages->Registry().Names();
    Result<void> named = Result<void>::Success();
    if (entry.name.IsNone() || names == nullptr) {
        named = name.TryAssign("None");
    } else if (const auto lease = names->Acquire(entry.name); lease) {
        named = name.TryAssign(lease.Value().View());
    } else {
        named = Result<void>::Failure(lease.Error());
    }

    if (!named) {
        return named;
    }

    if (auto bound = ui::BindPlainLabel(*row.name, shaper_, Text::FromValue(name.View()),
                                        ui::NormalFontSize);
        !bound) {
        return bound;
    }

    if (entry.face.IsNull()) {
        return ShowRowProblem(row, Text(FontIssueText(FontIssue::Kind::UnreadableFace)));
    }

    PreviewFace face;
    Text problem;
    if (!ReadPreviewFace(allocator_, *args_.packages, *args_.files, entry.face, useLineOverrides,
                         face, problem)) {
        return ShowRowProblem(row, Move(problem));
    }

    if (entry.subFaceIndex < 0 ||
        static_cast<usize>(entry.subFaceIndex) >= face.file->faces.Size()) {
        return ShowRowProblem(row, Text(FontIssueText(FontIssue::Kind::SubFaceOutOfRange)));
    }

    face.desc.subFaceIndex = entry.subFaceIndex;
    if (auto set = args_.source->SetRow(row.font, face.desc); !set) {
        return set;
    }

    row.file = Move(face.file);
    return BindSample(row);
}

Result<void> FontPreviewPanel::ShowRowProblem(Row& row, Text&& problem) noexcept {
    row.problem = Move(problem);
    // 앞에 그리던 글꼴을 놓는다.
    row.file = {};
    row.sample->SetVisibility(ui::Visibility::Collapsed);
    if (auto cleared = row.sample->SetShapedText({}, {}, {}, 0.0f, false); !cleared) {
        return cleared;
    }

    args_.source->RemoveRow(row.font);
    row.reason->SetVisibility(ui::Visibility::Visible);
    return ui::BindPlainLabel(*row.reason, shaper_, row.problem, ui::NormalFontSize);
}

Result<void> FontPreviewPanel::BindSample(Row& row) noexcept {
    if (auto bound = row.sample->BindText(Text::FromValue(sampleText_.View()), sampleShaper_,
                                          {.size = baseSize_ * scale_, .font = row.font});
        !bound) {
        return ShowRowProblem(
            row, Text::Format(UndrawableText,
                              {{"Error", Text::FromValue(ErrorCodeName(bound.Error()))}}));
    }

    row.problem = Text();
    row.reason->SetVisibility(ui::Visibility::Collapsed);
    row.sample->SetVisibility(ui::Visibility::Visible);
    return Result<void>::Success();
}

void FontPreviewPanel::RebindSamples() noexcept {
    if (released_) {
        return;
    }

    if (prebaked_) {
        update_.Request();
        return;
    }

    for (Row& row : rows_) {
        if (!row.problem.IsEmpty()) {
            // 이 글이나 크기에서만 그리지 못한 줄일 수 있다. 글꼴부터 다시 맞춘다.
            update_.Request();
            continue;
        }

        if (auto bound = BindSample(row); !bound) {
            Report(bound.Error());
            return;
        }
    }

    Report(ErrorCode::None);
}

Result<void> FontPreviewPanel::ShowProblem(Text&& problem) noexcept {
    problem_ = Move(problem);
    if (problem_.IsEmpty()) {
        message_->SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    message_->SetVisibility(ui::Visibility::Visible);
    return ui::BindPlainLabel(*message_, shaper_, problem_, ui::NormalFontSize);
}

void FontPreviewPanel::SetPreviewText(StringView value) noexcept {
    if (auto assigned = sampleText_.TryAssign(value); !assigned) {
        Report(assigned.Error());
        return;
    }

    RebindSamples();
}

void FontPreviewPanel::SetPreviewScale(float scale) noexcept {
    const float clamped = math::IsFinite(scale)
                              ? math::Clamp(scale, MinFontPreviewScale, MaxFontPreviewScale)
                              : scale_;
    if (scaleBox_ && !released_) {
        if (auto shown = scaleBox_->SetValue(static_cast<double>(clamped)); !shown) {
            Report(shown.Error());
        }
    }

    if (clamped != scale_) {
        scale_ = clamped;
        RebindSamples();
    }
}

void FontPreviewPanel::SetDrawsMetrics(bool draws) noexcept {
    drawsMetrics_ = draws;
    if (metricsBox_ && !released_) {
        if (auto shown =
                metricsBox_->SetState(draws ? ui::CheckState::Checked : ui::CheckState::Unchecked);
            !shown) {
            Report(shown.Error());
        }
    }

    for (Row& row : rows_) {
        row.sample->SetDrawsMetrics(draws);
    }

    if (key_) {
        key_->SetVisibility(draws && shownRows_ != 0 ? ui::Visibility::HitTestInvisible
                                                     : ui::Visibility::Collapsed);
    }
}

void FontPreviewPanel::Report(ErrorCode error) noexcept {
    if (error != ErrorCode::None && error != reported_) {
        Log::Warning(LogEditorFont, "The font preview could not be updated ({Error})",
                     ErrorCodeName(error));
    }

    reported_ = error;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
