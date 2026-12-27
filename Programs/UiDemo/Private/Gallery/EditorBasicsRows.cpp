#include "EditorBasicsRows.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui::gallery {

namespace {

constexpr uint64 FilterInitial[] = {0};
constexpr StringView QualityOptions[] = {"Low", "Medium", "High", "Epic"};
constexpr StringView PresetOptions[] = {"Default", "Cinematic", "Mobile"};
constexpr StringView SuggestionWords[] = {"Stat FPS", "Stat Unit", "Stat GPU", "Show Collision",
                                          "Show Bounds"};
constexpr StringView HistoryWords[] = {"Stat FPS", "Show Bounds"};
constexpr TextLiteral NoticeText =
    Loc("Gallery.EditorBasics.Notice", "Unsaved changes will be lost when the editor closes.");
constexpr Vec2 ExpandableBodySize{220, 48};
constexpr Vec2 SuggestionBoxSize{220, 22};

} // namespace

void AddEditorBasicsRows(GalleryContext& context, GalleryGrid& rows, BuildStatus& status,
                         EditorBasicsSamples& samples) noexcept {
    Allocator& allocator = context.allocator;
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    auto navigations = SharedPtr<uint32>::TryMake(allocator, 0u);
    auto renames = SharedPtr<uint32>::TryMake(allocator, 0u);
    auto adds = SharedPtr<uint32>::TryMake(allocator, 0u);
    if (!status.Take(shaper, "editor basics shaper") || !status.Take(navigations) ||
        !status.Take(renames) || !status.Take(adds)) {
        return;
    }

    const SharedPtr<TextShaper> text = shaper.Value();
    samples.navigations = navigations.Value();
    samples.renames = renames.Value();
    samples.adds = adds.Value();

    // 세그먼트 하나 고름·여럿 고름이다.
    {
        auto single = SharedPtr<SegmentedControl>::TryMake(allocator, allocator, text);
        auto multi = SharedPtr<SegmentedControl>::TryMake(allocator, allocator, text);
        if (status.Take(single) && status.Take(multi)) {
            const SegmentOption alignmentOptions[] = {
                {.value = 0,
                 .text = Loc("Gallery.EditorBasics.Left", "Left"),
                 .toolTip = Loc("Gallery.EditorBasics.AlignLeft", "Align left")},
                {.value = 1,
                 .text = Loc("Gallery.EditorBasics.Center", "Center"),
                 .toolTip = Loc("Gallery.EditorBasics.AlignCenter", "Align center")},
                {.value = 2,
                 .text = Loc("Gallery.EditorBasics.Right", "Right"),
                 .toolTip = Loc("Gallery.EditorBasics.AlignRight", "Align right")}};
            const SegmentOption filterOptions[] = {
                {.value = 0, .text = Loc("Gallery.EditorBasics.Meshes", "Meshes")},
                {.value = 1, .text = Loc("Gallery.EditorBasics.Materials", "Materials")},
                {.value = 2, .icon = icons::Search}};
            auto ready = single.Value()->Initialize({.options = alignmentOptions});
            if (ready) {
                ready = multi.Value()->Initialize(
                    {.options = filterOptions, .multiSelect = true, .initial = FilterInitial});
            }

            if (status.Take(ready, "segmented control")) {
                samples.segmented = single.Value();
                samples.segmentedMulti = multi.Value();
                const SharedPtr<Element> parts[] = {single.Value(), multi.Value()};
                rows.AddRow("Segmented Control", "single / multi (Shift, Ctrl)", parts);
            }
        }
    }

    // 머리글·구분선이다.
    {
        auto header = SharedPtr<SectionHeader>::TryMake(allocator, allocator);
        auto title = MakeText(context, "Section");
        auto line = SharedPtr<Separator>::TryMake(allocator, allocator);
        auto sized = line ? Sized(context, line.Value(), {120, SeparatorDefaultThickness})
                          : Result<SharedPtr<Element>>::Failure(line.Error());
        if (status.Take(header) && status.Take(title) && status.Take(sized, "separator")) {
            auto ready = header.Value()->Initialize(title.Value());
            auto box = ready ? Sized(context, header.Value(), {200, 16})
                             : Result<SharedPtr<Element>>::Failure(ready.Error());
            if (status.Take(box, "section header")) {
                samples.header = header.Value();
                rows.AddRow("Section Header", "SectionHeader (line, content, line)", box.Value());
                rows.AddRow("Separator", "Separator (Recessed, thickness 3)", sized.Value());
            }
        }
    }

    // 링크다(누르면 횟수를 센다 — 실제 브라우저는 열지 않는다).
    {
        auto link = SharedPtr<Hyperlink>::TryMake(allocator, allocator, text);
        if (status.Take(link)) {
            const SharedPtr<uint32> counter = samples.navigations;
            auto ready = link.Value()->Initialize(
                {.text = Loc("Gallery.EditorBasics.Documentation", "Documentation"),
                 .onNavigate =
                     Delegate<void()>::CreateLambda([counter]() noexcept { ++*counter; })});
            if (status.Take(ready, "hyperlink")) {
                samples.hyperlink = link.Value();
                rows.AddRow("Hyperlink", "Hyperlink (dotted, hover solid, hand cursor)",
                            link.Value());
            }
        }
    }

    // 동작 버튼 여섯이다(Positive는 메뉴를 여는 콤보).
    {
        struct ActionSample {
            ActionButtonKind kind;
            Text text;
            Optional<VectorImageKey> icon;
        };
        const ActionSample kinds[ActionButtonSampleCount] = {
            {ActionButtonKind::Default, Loc("Gallery.EditorBasics.Cancel", "Cancel"), {}},
            {ActionButtonKind::Primary, Loc("Gallery.EditorBasics.Save", "Save"), {}},
            {ActionButtonKind::Positive, Loc("Gallery.EditorBasics.Add", "Add"), {}},
            {ActionButtonKind::NegativeWarning, Loc("Gallery.EditorBasics.Revert", "Revert"), {}},
            {ActionButtonKind::NegativeError, Loc("Gallery.EditorBasics.Delete", "Delete"), {}},
            {ActionButtonKind::Simple, Text(), icons::Search}};
        SharedPtr<Element> parts[ActionButtonSampleCount];
        for (usize i = 0; i < ActionButtonSampleCount && status.Ok(); ++i) {
            auto button = SharedPtr<ActionButton>::TryMake(allocator, allocator, text);
            if (!status.Take(button)) {
                break;
            }

            ActionButton::Args args{
                .kind = kinds[i].kind, .text = kinds[i].text.Clone(), .icon = kinds[i].icon};
            if (kinds[i].kind == ActionButtonKind::Positive) {
                GalleryContext* shared = &context;
                args.makeMenu = MenuAnchor::MenuFactory::CreateLambda(
                    [shared]() noexcept -> Result<SharedPtr<Element>> {
                        auto item = MakeText(*shared, "Blueprint Class");
                        if (!item) {
                            return Result<SharedPtr<Element>>::Failure(item.Error());
                        }

                        return Result<SharedPtr<Element>>::Success(item.Value());
                    });
            } else {
                args.onClicked = Delegate<void()>::CreateLambda([]() noexcept {});
            }

            auto ready = button.Value()->Initialize(Move(args));
            if (status.Take(ready, "action button")) {
                samples.actions[i] = button.Value();
                parts[i] = button.Value();
            }
        }

        if (status.Ok()) {
            rows.AddRow("Action Buttons",
                        "ActionButton (Default, Primary, Positive, Negative, Simple)", parts);
        }
    }

    // 문자열 콤보·편집 콤보다.
    {
        auto quality = SharedPtr<TextComboBox>::TryMake(allocator, allocator, text);
        auto presets = SharedPtr<EditableComboBox>::TryMake(allocator, allocator, text, Platform{});
        if (status.Take(quality) && status.Take(presets)) {
            auto ready = quality.Value()->Initialize({.options = QualityOptions, .selected = 2});
            EditableComboBox* raw = presets.Value().Get();
            const SharedPtr<uint32> counter = samples.renames;
            const SharedPtr<uint32> added = samples.adds;
            if (ready) {
                ready = presets.Value()->Initialize(
                    {.options = PresetOptions,
                     .selected = 0,
                     .onAdd = Delegate<void()>::CreateLambda([added]() noexcept { ++*added; }),
                     .onGetEditableText = EditableComboBox::EditableTextFactory::CreateLambda(
                         [raw](String& out) noexcept {
                             return static_cast<bool>(out.TryAssign(raw->Combo()->SelectedText()));
                         }),
                     .onRenamed = EditableComboBox::RenameHandler::CreateLambda(
                         [counter](StringView, TextCommitReason) noexcept { ++*counter; }),
                     .addToolTip = "Add preset",
                     .removeToolTip = "Remove preset",
                     .renameToolTip = "Rename preset"});
            }

            if (status.Take(ready, "combo boxes")) {
                samples.textCombo = quality.Value();
                samples.editableCombo = presets.Value();
                const SharedPtr<Element> parts[] = {quality.Value(), presets.Value()};
                rows.AddRow("Text Combo / Editable Combo", "TextComboBox / EditableComboBox",
                            parts);
            }
        }
    }

    // 제안 상자다(콘솔 명령 흉내 — 이력은 ↑·↓).
    {
        auto box = SharedPtr<SuggestionTextBox>::TryMake(allocator, allocator, text, Platform{});
        if (status.Take(box)) {
            Allocator* memory = &allocator;
            auto ready = box.Value()->Initialize(
                {.onShowingSuggestions = SuggestionTextBox::SuggestionFactory::CreateLambda(
                     [memory](StringView typed, Array<String>& out) noexcept {
                         for (StringView word : SuggestionWords) {
                             if (word.StartsWith(typed, StringComparison::IgnoreAsciiCase)) {
                                 String copy(*memory);
                                 if (copy.TryAssign(word)) {
                                     (void)out.TryPushBack(Move(copy));
                                 }
                             }
                         }
                     }),
                 .onShowingHistory = SuggestionTextBox::HistoryFactory::CreateLambda(
                     [memory](Array<String>& out) noexcept {
                         for (StringView word : HistoryWords) {
                             String copy(*memory);
                             if (copy.TryAssign(word)) {
                                 (void)out.TryPushBack(Move(copy));
                             }
                         }
                     })});
            auto sized = ready ? Sized(context, box.Value(), SuggestionBoxSize)
                               : Result<SharedPtr<Element>>::Failure(ready.Error());
            if (status.Take(sized, "suggestion text box")) {
                samples.suggestion = box.Value();
                rows.AddRow("Suggestion Text Box", "type 'S'; Up/Down, Tab, Escape", sized.Value());
            }
        }
    }

    // 오류 글자·오류 아이콘·알림 상자다.
    {
        auto error = SharedPtr<InlineErrorText>::TryMake(allocator, allocator, text);
        auto hint = SharedPtr<ErrorHint>::TryMake(allocator, allocator, text);
        auto notice = SharedPtr<NoticeBox>::TryMake(allocator, allocator, text);
        if (status.Take(error) && status.Take(hint) && status.Take(notice)) {
            auto ready = error.Value()->Initialize();
            if (ready) {
                ready = error.Value()->SetError(
                    Loc("Gallery.EditorBasics.NameIsRequired", "Name is required"));
            }

            if (ready) {
                ready = hint.Value()->Initialize();
            }

            if (ready) {
                ready = hint.Value()->SetError(
                    Loc("Gallery.EditorBasics.InvalidCharacter", "Invalid character"));
            }

            if (ready) {
                ready = notice.Value()->Initialize(
                    {.kind = NoticeKind::Warning, .message = Text(NoticeText), .autoWrap = false});
            }

            if (status.Take(ready, "error display")) {
                samples.errorText = error.Value();
                samples.errorHint = hint.Value();
                samples.notice = notice.Value();
                const SharedPtr<Element> parts[] = {error.Value(), hint.Value(), notice.Value()};
                rows.AddRow("Error Text / Error Hint / Notice Box",
                            "InlineErrorText / ErrorHint / NoticeBox", parts);
            }
        }
    }

    // 펼침 영역이다.
    {
        auto area = SharedPtr<ExpandableArea>::TryMake(allocator, allocator, text);
        auto body = SharedPtr<SizeBox>::TryMake(allocator, allocator);
        if (status.Take(area) && status.Take(body)) {
            auto ready = body.Value()->SetWidthOverride(ExpandableBodySize.x);
            if (ready) {
                ready = body.Value()->SetHeightOverride(ExpandableBodySize.y);
            }

            if (ready) {
                ready = area.Value()->Initialize(
                    {.title = Loc("Gallery.EditorBasics.Transform", "Transform"),
                     .body = body.Value()});
            }

            if (status.Take(ready, "expandable area")) {
                samples.expandable = area.Value();
                rows.AddRow("Expandable Area", "ExpandableArea (0.1 s roll out)", area.Value());
            }
        }
    }
}

} // namespace rocks::ui::gallery
