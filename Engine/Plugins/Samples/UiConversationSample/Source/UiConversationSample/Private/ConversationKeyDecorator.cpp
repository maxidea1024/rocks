#include <Object/ObjectRegistry.h>
#include <UiConversationSample/ConversationKeyDecorator.generated.h>
#include <UiConversationSample/ConversationKeyDecorator.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiFramework/Text/RichText/RichTextTagView.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::conversation_sample {

namespace {

// 키 그림의 바탕 색, 안쪽 여백, 글자 크기다.
constexpr LinearColor KeyCapTint{0.20f, 0.20f, 0.23f, 1.0f};
constexpr Vec4 KeyCapPadding{8, 1, 8, 1};
constexpr float KeyCapFontSize = 18;

} // namespace

ConversationKeyDecorator::ConversationKeyDecorator(Allocator& allocator) noexcept
    : ui::RichTextWidgetDecorator(allocator) {
}

bool ConversationKeyDecorator::Supports(const ui::RichTextTagView& tag) const noexcept {
    return tag.Name() == ConversationKeyTag;
}

Result<RootRef<ui::Widget>>
ConversationKeyDecorator::CreateWidget(ObjectRegistry& objects, ObjectHandle owner,
                                       const ui::RichTextTagView& tag) noexcept {
    using Made = Result<RootRef<ui::Widget>>;
    const Optional<StringView> key = tag.Attribute(ConversationKeyAttribute);
    if (!key || key->IsEmpty()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto cap = ConstructInlineWidget(objects, owner, GeneratedType<ui::BorderWidget>::Id());
    auto label =
        cap ? ConstructInlineWidget(objects, owner, GeneratedType<ui::TextLabelWidget>::Id())
            : Made::Failure(cap.Error());
    if (!label) {
        return label;
    }

    const ObjectAccessContext access = objects.OwnerAccess();
    {
        auto borrow = objects.ResolveForWrite<ui::TextLabelWidget>(access, label.Value().Handle());
        if (!borrow) {
            return Made::Failure(borrow.Error());
        }

        ui::TextLabelWidget& value = *borrow.Value().Get().Value();
        auto sized = value.SetFontSize(KeyCapFontSize);
        auto written = sized ? value.SetText(Text::FromValue(*key)) : Move(sized);
        if (!written) {
            return Made::Failure(written.Error());
        }
    }

    auto borrow = objects.ResolveForWrite<ui::BorderWidget>(access, cap.Value().Handle());
    if (!borrow) {
        return Made::Failure(borrow.Error());
    }

    ui::BorderWidget& value = *borrow.Value().Get().Value();
    auto tinted = value.SetTint(KeyCapTint);
    auto padded = tinted ? value.SetPadding(KeyCapPadding) : Move(tinted);
    if (!padded) {
        return Made::Failure(padded.Error());
    }

    auto slot = value.AddChild(objects, label.Value().Handle());
    return slot ? Move(cap) : Made::Failure(slot.Error());
}

} // namespace rocks::conversation_sample
