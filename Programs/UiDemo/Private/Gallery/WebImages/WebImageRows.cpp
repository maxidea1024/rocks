#include "WebImageRows.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Popups/ToolTip.h>

namespace rocks::ui::gallery {

namespace {

// 카드 모양이다: 행 바깥 여백, 그림 상자·카드 둥근 모서리, 카드 안 여백, 제목 위아래 간격.
constexpr Vec4 WebImageRowPadding{5, 5, 5, 5};
constexpr float WebImagePictureRadius = 5;
constexpr float WebImageCardRadius = 7;
constexpr Vec4 WebImageCardPadding{8, 8, 8, 8};
constexpr float WebImageTitleBefore = 8;
constexpr float WebImageTitleAfter = 2;
// 상태 글 불투명도다(진행·실패는 진하게, 대기·완료는 흐리게).
constexpr float WebImageStatusStrongOpacity = 0.85f;
constexpr float WebImageStatusWeakOpacity = 0.42f;

StringView ItemCaption(const WebImageItem& item) noexcept {
    switch (item.state) {
    case WebImageItemState::Queued:
        return "Queued";
    case WebImageItemState::Loading:
        return item.image && item.image != item.request ? "Refreshing" : "Loading";
    case WebImageItemState::Ready:
        return "Ready";
    case WebImageItemState::Failed:
        return ErrorCodeName(item.error);
    }

    return {};
}

} // namespace

WebImageRows::WebImageRows(GalleryContext& context, Span<const WebImageSample> catalog) noexcept
    : context(context), catalog(catalog), items(context.allocator) {
}

uint32 WebImageRows::RootCount() const noexcept {
    return static_cast<uint32>(items.Size());
}

uint64 WebImageRows::RootKey(uint32 index) const noexcept {
    return static_cast<uint64>(index) + 1;
}

Result<SharedPtr<Element>> WebImageRows::CreateRow(Allocator& allocator) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    auto padded = frame.Value()->SetBrush(Brush{.mode = BrushMode::None});
    if (padded) {
        padded = frame.Value()->SetPadding(WebImageRowPadding);
    }

    return padded ? Result<SharedPtr<Element>>::Success(frame.Value())
                  : Result<SharedPtr<Element>>::Failure(padded.Error());
}

Result<void> WebImageRows::BuildCard(usize index) noexcept {
    auto& item = items[index];
    auto& allocator = context.allocator;
    auto placeholder = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    auto title = MakeText(context, catalog[index].title, SmallBoldFont);
    auto status = MakeText(context, ItemCaption(item), SmallFont, ColorRef::Specified(LabelColor));
    auto picture = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto card = SharedPtr<Frame>::TryMake(allocator, allocator);
    const auto error = FirstError(placeholder, title, status, picture, stack, card);
    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    title.Value()->SetOverflow(TextOverflow::End);
    // 테마를 바꿔도 따라가게 테마 자리 brush를 쓴다.
    auto built = picture.Value()->SetStyleBrush(
        StyleBrush::RoundedBox(ThemeSlot::Recessed, WebImagePictureRadius));
    if (built) {
        built = picture.Value()->TryAddChild(item.image ? item.image : placeholder.Value());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(picture.Value(), {.rule = StackSizeRule::Fill});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(
            title.Value(), {.before = WebImageTitleBefore, .after = WebImageTitleAfter});
    }

    if (built) {
        built = stack.Value()->TryAddChild(status.Value());
    }

    if (built) {
        built = card.Value()->Construct({.content = stack.Value(), .padding = WebImageCardPadding});
    }

    if (built) {
        built = card.Value()->SetStyleBrush(
            StyleBrush::RoundedBox(ThemeSlot::Panel, WebImageCardRadius));
    }

    if (built) {
        built = card.Value()->SetToolTipFactory(
            Element::ToolTipFactory::CreateLambda(
                [owner = &context,
                 sample = &catalog[index]]() noexcept -> Result<SharedPtr<Element>> {
                    auto title = MakeText(*owner, sample->title, NormalBoldFont);
                    auto credit = MakeText(*owner, sample->credit, SmallFont);
                    auto tip = SharedPtr<ToolTip>::TryMake(owner->allocator, owner->allocator);
                    const auto error = FirstError(title, credit, tip);
                    if (error != ErrorCode::None) {
                        return Result<SharedPtr<Element>>::Failure(error);
                    }

                    auto made = tip.Value()->Construct(
                        {.title = title.Value(), .description = credit.Value()});
                    return made ? Result<SharedPtr<Element>>::Success(tip.Value())
                                : Result<SharedPtr<Element>>::Failure(made.Error());
                }),
            Text::FromValue(catalog[index].title));
    }

    if (built) {
        item.card = card.Value();
        item.placeholder = placeholder.Value();
        item.pictureFrame = picture.Value();
        item.statusLabel = status.Value();
    }

    return built;
}

Result<void> WebImageRows::BindRow(Element& row, TableItem item) noexcept {
    auto& entry = items[item.listIndex];
    if (!entry.card) {
        if (auto built = BuildCard(item.listIndex); !built) {
            return built;
        }
    }

    return row.TryAddChild(entry.card);
}

void WebImageRows::ReleaseRow(Element& row, TableItem) noexcept {
    if (auto* child = row.ChildAt(0)) {
        row.RemoveChild(*child);
    }
}

Result<void> WebImageRows::Show(usize index, const SharedPtr<RemoteImageView>& image) noexcept {
    auto& item = items[index];
    if (item.image == image) {
        return Result<void>::Success();
    }

    if (item.pictureFrame) {
        const auto previous = item.image ? item.image : item.placeholder;
        const auto next = image ? image : item.placeholder;
        item.pictureFrame->RemoveChild(*previous);
        if (auto added = item.pictureFrame->TryAddChild(next); !added) {
            if (auto restored = item.pictureFrame->TryAddChild(previous); !restored) {
                Log::Warning(LogUiDemo, "A web image could not be restored ({Error})",
                             ErrorCodeName(restored.Error()));
            }

            return added;
        }
    }

    item.image = image;
    return Result<void>::Success();
}

void WebImageRows::UpdateVisibleRange() noexcept {
    visibleFirst = visibleEnd = 0;
    const auto view = viewport.Lock();
    if (!view || !view->RowCount()) {
        return;
    }

    for (const Element* element = view.Get(); element; element = element->Parent()) {
        if (element->GetVisibility() == Visibility::Hidden ||
            element->GetVisibility() == Visibility::Collapsed) {
            return;
        }

        if (const auto* parent = element->Parent()) {
            bool active = false;
            for (const auto& child : parent->ActiveChildren()) {
                active |= child.Get() == element;
            }

            if (!active) {
                return;
            }
        }
    }

    visibleFirst = view->ItemAtRow(0).listIndex;
    visibleEnd = view->ItemAtRow(view->RowCount() - 1).listIndex + 1;
}

bool WebImageRows::IsVisible(usize index) const noexcept {
    return index >= visibleFirst && index < visibleEnd;
}

void WebImageRows::SetState(usize index, WebImageItemState state, ErrorCode error) noexcept {
    auto& item = items[index];
    if (item.state == state && item.error == error) {
        return;
    }

    item.state = state;
    item.error = error;
    if (item.statusLabel) {
        if (auto set = context.text.SetText(*item.statusLabel, ItemCaption(item), SmallFont);
            !set) {
            Log::Warning(LogUiDemo, "A web image status could not be shown ({Error})",
                         ErrorCodeName(set.Error()));
        }

        const bool strong =
            state == WebImageItemState::Loading || state == WebImageItemState::Failed;
        item.statusLabel->SetColor(
            ColorRef::FromTheme(state == WebImageItemState::Loading  ? ThemeSlot::Primary
                                : state == WebImageItemState::Failed ? ThemeSlot::Error
                                                                     : ThemeSlot::Foreground));
        if (auto faded = item.statusLabel->SetRenderOpacity(strong ? WebImageStatusStrongOpacity
                                                                   : WebImageStatusWeakOpacity);
            !faded) {
            Log::Warning(LogUiDemo, "A web image status could not be faded ({Error})",
                         ErrorCodeName(faded.Error()));
        }
    }
}

} // namespace rocks::ui::gallery
