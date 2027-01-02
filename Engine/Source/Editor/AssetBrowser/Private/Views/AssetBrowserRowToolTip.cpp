#include "AssetBrowserRowToolTip.h"

#include "../Model/AssetBrowserIcons.h"
#include "../Model/AssetBrowserModel.h"
#include "AssetBrowserRowHost.h"
#include "AssetBrowserTexts.h"

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 줄 사이와 그림 뒤의 간격이다(UE SAssetThumbnail 툴팁).
constexpr float LineGap = 6.0f;
constexpr float IconGap = 4.0f;
constexpr Vec2 IconSize{16, 16};
constexpr float SeparatorThickness = 1.0f;
// 구분선 색 #484848의 선형 값이다.
constexpr LinearColor SeparatorColor{0.064803f, 0.064803f, 0.064803f, 1.0f};
// 값이 이 폭을 넘으면 줄을 바꾼다.
constexpr float ValueWrapWidth = 700.0f;
// 안내 글의 키 상자다(UE AssetThumbnail.ToolTip.CommandBorder). 좌우 5는 상자 바깥이다.
constexpr float KeyBoxGap = 5.0f;
constexpr Vec4 KeyBoxPadding{4.0f, 2.0f, 4.0f, 2.0f};
constexpr float KeyBoxRadius = 4.0f;
constexpr float PromptTop = 2.0f;

constexpr TextLiteral UnsavedText =
    Loc("AssetBrowser.ToolTip.Unsaved", "Asset has unsaved changes");
constexpr TextLiteral PathText = Loc("AssetBrowser.ToolTip.Path", "Path:");
constexpr TextLiteral HoldText = Loc("AssetBrowser.ToolTip.Hold", "Hold");
constexpr TextLiteral HoldKeysText = Loc("AssetBrowser.ToolTip.HoldKeys", "Ctrl + Alt");
constexpr TextLiteral ForMoreText = Loc("AssetBrowser.ToolTip.ForMore", "for more");

// 툴팁의 줄을 위에서 아래로 더한다. 처음 오류를 기억하고 그 뒤의 더하기는 하지 않는다.
class ToolTipLines {
public:
    ToolTipLines(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                 float fontSize) noexcept
        : allocator_(allocator), shaper_(shaper), fontSize_(fontSize) {
        auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
        if (column) {
            column_ = Move(column.Value());
        } else {
            result_ = Result<void>::Failure(column.Error());
        }
    }

    void Text(const rocks::Text& text, bool isWhite, float after) noexcept {
        Add(*column_, Label(text, fontSize_, isWhite), {.after = after});
    }

    void IconLine(const ui::StyleBrush& brush, const rocks::Text& text) noexcept {
        SharedPtr<ui::HorizontalStack> line = Row();
        SharedPtr<ui::Frame> icon = Make<ui::Frame>();
        if (!result_) {
            return;
        }

        icon->SetDesiredSize(IconSize);
        result_ = icon->SetStyleBrush(brush);
        Add(*line, icon, {.after = IconGap, .alignment = ui::StackAlignment::Center});
        Add(*line, Label(text, fontSize_, false), {.alignment = ui::StackAlignment::Center});
        Add(*column_, line, {.after = LineGap});
    }

    void Line(float before, float after) noexcept {
        SharedPtr<ui::Separator> line = Make<ui::Separator>();
        if (!result_) {
            return;
        }

        line->SetColor(ui::ColorRef::Specified(SeparatorColor));
        result_ = line->SetThickness(SeparatorThickness);
        Add(*column_, line, {.before = before, .after = after});
    }

    // "Path: 값" 줄이다. 더한 줄을 돌려준다(실패면 null).
    SharedPtr<ui::Element> Value(const rocks::Text& name, const rocks::Text& value) noexcept {
        SharedPtr<ui::HorizontalStack> line = Row();
        SharedPtr<ui::TextLabel> shown = Label(value, fontSize_, true);
        if (result_) {
            result_ = shown->SetWrapping(ValueWrapWidth, text::TextAlignment::Left);
        }

        if (!result_) {
            return {};
        }

        Add(*line, Label(name, fontSize_, false), {.after = IconGap});
        Add(*line, shown, {});
        Add(*column_, line, {});
        return line;
    }

    // "Hold [Ctrl + Alt] for more" 줄이다.
    SharedPtr<ui::Element> Prompt() noexcept {
        SharedPtr<ui::HorizontalStack> line = Row();
        SharedPtr<ui::Frame> box = Make<ui::Frame>();
        if (!result_) {
            return {};
        }

        ui::StyleBrush outline = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Foreground, KeyBoxRadius,
                                                            ui::ThemeSlot::Foreground, 1.0f);
        outline.fill = ui::ColorRef::Specified({0, 0, 0, 0});
        result_ = box->SetStyleBrush(outline);
        if (result_) {
            result_ = box->SetPadding(KeyBoxPadding);
        }

        SharedPtr<ui::TextLabel> keys = Label(HoldKeysText, ui::SmallFontSize, false);
        if (result_) {
            result_ = box->TryAddChild(keys);
        }

        constexpr ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
        Add(*line, Label(HoldText, ui::SmallFontSize, false), middle);
        Add(*line, box,
            {.before = KeyBoxGap, .after = KeyBoxGap, .alignment = ui::StackAlignment::Center});
        Add(*line, Label(ForMoreText, ui::SmallFontSize, false), middle);
        Add(*column_, line, {.before = PromptTop, .alignment = ui::StackAlignment::Center});
        return line;
    }

    const Result<void>& Outcome() const noexcept {
        return result_;
    }

    void Fail(Result<void>&& failure) noexcept {
        if (result_) {
            result_ = Move(failure);
        }
    }

    const SharedPtr<ui::VerticalStack>& Column() const noexcept {
        return column_;
    }

private:
    template <class T>
    SharedPtr<T> Make() noexcept {
        auto made = SharedPtr<T>::TryMake(allocator_, allocator_);
        if (!made) {
            Fail(Result<void>::Failure(made.Error()));
            return {};
        }

        return Move(made.Value());
    }

    SharedPtr<ui::HorizontalStack> Row() noexcept {
        return Make<ui::HorizontalStack>();
    }

    SharedPtr<ui::TextLabel> Label(const rocks::Text& text, float size, bool isWhite) noexcept {
        auto label = ui::MakePlainLabel(allocator_, shaper_, text, size);
        if (!label) {
            Fail(Result<void>::Failure(label.Error()));
            return {};
        }

        label.Value()->SetColor(isWhite ? ui::ColorRef::FromTheme(ui::ThemeSlot::White)
                                        : ui::ColorRef{ui::ColorSource::Foreground});
        return Move(label.Value());
    }

    void Add(ui::StackPanel& panel, const SharedPtr<ui::Element>& child,
             const ui::StackSlot& slot) noexcept {
        if (result_) {
            result_ = panel.TryAddSlot(child, slot);
        }
    }

    Allocator& allocator_;
    const SharedPtr<ui::TextShaper>& shaper_;
    float fontSize_;
    SharedPtr<ui::VerticalStack> column_;
    Result<void> result_ = Result<void>::Success();
};

bool IsHoldingForMore(const ui::Element& tip) noexcept {
    const ui::Application* app = ui::Application::Find(tip);
    const auto isDown = [app](input::Key left, input::Key right) noexcept {
        return app->IsModifierKeyDown(0, left) || app->IsModifierKeyDown(0, right);
    };
    return app != nullptr && isDown(input::Key::LeftControl, input::Key::RightControl) &&
           isDown(input::Key::LeftAlt, input::Key::RightAlt);
}

// Ctrl + Alt를 누르는 동안(isHeld면) 보이고 그 밖에는 접는다. tip은 part의 조상이라 더 오래 산다.
Result<void> ShowWhileHeld(ui::Element& part, const ui::Element& tip, bool isHeld) noexcept {
    return part.BindVisibility(Delegate<ui::Visibility()>::CreateLambda([&tip, isHeld]() noexcept {
        return IsHoldingForMore(tip) == isHeld ? ui::Visibility::HitTestInvisible
                                               : ui::Visibility::Collapsed;
    }));
}

} // namespace

Result<SharedPtr<ui::Element>> MakeAssetRowToolTip(const ui::Element& owner, Allocator& allocator,
                                                   const AssetBrowserRowHost& host,
                                                   uint64 key) noexcept {
    using MadeToolTip = Result<SharedPtr<ui::Element>>;
    const AssetBrowserModel& model = host.Model();
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
    if (!entry.IsValid()) {
        return MadeToolTip::Failure(ErrorCode::NotFound);
    }

    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator, allocator);
    if (!tip) {
        return MadeToolTip::Failure(tip.Error());
    }

    ToolTipLines lines(allocator, host.Shaper(), ui::ToolTipTextSize(owner));
    if (const Result<void>& ready = lines.Outcome(); !ready) {
        return MadeToolTip::Failure(ready.Error());
    }

    if (entry.folder) {
        lines.Text(Text::FromValue(host.FolderLabel(entry.index)), true, LineGap);
        lines.IconLine(ui::StyleBrush::Svg(AssetFolderIcon, IconSize, AssetFolderTint),
                       AssetBrowserFolderTypeText);
        lines.Line(0.0f, LineGap);
        (void)lines.Value(PathText, Text::FromValue(model.Folder(entry.index)->path.View()));
    } else {
        const AssetBrowserItem& item = model.ItemAt(entry.index);
        const AssetBrowserType& type = model.Type(item.type);
        lines.Text(Text::FromValue(item.Name()), true, LineGap);
        lines.IconLine(ui::StyleBrush::Svg(type.icon, IconSize, type.tint), host.TypeText(type));
        if (!type.unknownReason.IsEmpty()) {
            lines.Text(type.unknownReason, false, LineGap);
        }

        if (host.IsUnsaved(item.id)) {
            lines.IconLine(
                ui::StyleBrush::Svg(ui::icons::UnsavedBadge, IconSize, ui::ThemeSlot::White),
                UnsavedText);
        }

        lines.Line(0.0f, LineGap);
        const SharedPtr<ui::Element> prompt = lines.Prompt();
        const SharedPtr<ui::Element> details =
            lines.Value(PathText, Text::FromValue(model.Folder(item.folder)->path.View()));
        if (lines.Outcome()) {
            lines.Fail(ShowWhileHeld(*prompt, *tip.Value(), false));
            lines.Fail(ShowWhileHeld(*details, *tip.Value(), true));
        }
    }

    if (const Result<void>& filled = lines.Outcome(); !filled) {
        return MadeToolTip::Failure(filled.Error());
    }

    auto ready = tip.Value()->Construct({.content = lines.Column()});
    return ready ? MadeToolTip::Success(Move(tip.Value())) : MadeToolTip::Failure(ready.Error());
}

} // namespace rocks::editor
