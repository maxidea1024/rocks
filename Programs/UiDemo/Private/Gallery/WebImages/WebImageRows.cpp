#include "WebImageRows.h"

#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Popups/ToolTip.h>

namespace rocks::ui::gallery {

namespace {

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
        padded = frame.Value()->SetPadding({5, 5, 5, 5});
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
    const auto& colors = DefaultThemeColors();
    auto built = picture.Value()->SetBrush(Brush::RoundedBox(colors.Get(ThemeSlot::Recessed), 5));
    if (built) {
        built = picture.Value()->TryAddChild(item.image ? item.image : placeholder.Value());
    }

    if (built) {
        built = stack.Value()->TryAddSlot(picture.Value(), {.rule = StackSizeRule::Fill});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(title.Value(), {.before = 8, .after = 2});
    }

    if (built) {
        built = stack.Value()->TryAddChild(status.Value());
    }

    if (built) {
        built =
            card.Value()->Construct({.content = stack.Value(),
                                     .brush = Brush::RoundedBox(colors.Get(ThemeSlot::Panel), 7),
                                     .padding = {8, 8, 8, 8}});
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
            catalog[index].title);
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
            (void)item.pictureFrame->TryAddChild(previous);
            return added;
        }
    }

    item.image = image;
    return Result<void>::Success();
}

void WebImageRows::UpdateVisibleRange() noexcept {
    visibleFirst = visibleEnd = 0;
    const auto view = viewport.Lock();
    if (!view || !view->ChildCount()) {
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
    visibleEnd = view->ItemAtRow(view->ChildCount() - 1).listIndex + 1;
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
        (void)context.text.SetText(*item.statusLabel, ItemCaption(item), SmallFont);
        auto color =
            DefaultThemeColors().Get(state == WebImageItemState::Loading  ? ThemeSlot::Primary
                                     : state == WebImageItemState::Failed ? ThemeSlot::Error
                                                                          : ThemeSlot::Foreground);
        color.a = state == WebImageItemState::Loading || state == WebImageItemState::Failed ? 0.85f
                                                                                            : 0.42f;
        item.statusLabel->SetColor(color);
    }
}

} // namespace rocks::ui::gallery
