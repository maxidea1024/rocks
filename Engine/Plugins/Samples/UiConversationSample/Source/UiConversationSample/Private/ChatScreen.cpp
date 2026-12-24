#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <TextLayout/Utf8.h>
#include <TextLayout/Whitespace.h>
#include <UiConversationSample/ChatLineViewModel.generated.h>
#include <UiConversationSample/ChatScreen.generated.h>
#include <UiConversationSample/ChatScreen.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiFramework/Application/Application.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>

namespace rocks::conversation_sample {

namespace {

constexpr LogCategory LogChat{"ConversationSample"};
// 남은 거리가 이 값(px) 이하면 맨 아래를 보고 있는 것이다.
constexpr double ChatFollowDistance = 1.0;

// message의 앞뒤 공백을 뗀 구간이다(Unicode 공백 — UE FText::TrimPrecedingAndTrailing). 줄을 묶는
// 공백은 남긴다. 모두 공백이면 빈 구간이다.
StringView TrimMessage(StringView message) noexcept {
    usize first = message.ByteCount();
    usize last = 0;
    usize offset = 0;
    while (offset < message.ByteCount()) {
        char32_t codePoint = 0;
        const usize length = text::DecodeUtf8(message, offset, codePoint);
        if (length == 0) {
            break;
        }

        if (!text::IsWhitespace(codePoint)) {
            first = first < offset ? first : offset;
            last = offset + length;
        }

        offset += length;
    }

    return first < last ? StringView(message.Data() + first, last - first) : StringView();
}

} // namespace

ChatScreen::ChatScreen(Allocator& allocator) noexcept : ui::Screen(allocator) {
}

Result<void> ChatScreen::OnInitializeTree(ObjectRegistry& objects) noexcept {
    objects_ = &objects;
    SetDisplayBackInActionBar(true);
    if (auto target = SetFocusTarget(objects, FindNamed(ChatInputName)); !target) {
        return target;
    }

    return ui::Screen::OnInitializeTree(objects);
}

void ChatScreen::OnInitialized() noexcept {
    ui::Screen::OnInitialized();
    if (objects_ == nullptr) {
        return;
    }

    const ObjectAccessContext access = objects_->OwnerAccess();
    if (auto input =
            objects_->ResolveForWrite<ui::EditableTextWidget>(access, FindNamed(ChatInputName))) {
        auto added = input.Value().Get().Value()->OnCommitted().TryAddLambda(
            [this](const String&, ui::WidgetTextCommitReason reason) noexcept {
                if (reason == ui::WidgetTextCommitReason::Enter) {
                    (void)Send();
                }
            });
        if (!added) {
            Log::Error(LogChat, "Could not listen to the chat input ({Error})", added.Error());
        }
    } else {
        Log::Error(LogChat, "The chat screen has no input '{Name}' ({Error})", ChatInputName,
                   input.Error());
    }

    if (auto button =
            objects_->ResolveForWrite<ui::ButtonWidget>(access, FindNamed(ChatSendName))) {
        auto added = button.Value().Get().Value()->OnClicked().TryAddLambda(
            [this]() noexcept { (void)Send(); });
        if (!added) {
            Log::Error(LogChat, "Could not listen to the send button ({Error})", added.Error());
        }
    } else {
        Log::Error(LogChat, "The chat screen has no send button '{Name}' ({Error})", ChatSendName,
                   button.Error());
    }
}

void ChatScreen::OnActivated() noexcept {
    ui::Screen::OnActivated();
    Log::Info(LogChat, "Chat opened with {Lines} messages", LineCount());
}

void ChatScreen::OnDeactivated() noexcept {
    ui::Screen::OnDeactivated();
    Log::Info(LogChat, "Chat closed with {Lines} messages", LineCount());
}

void ChatScreen::OnHostAttached() noexcept {
    ui::Screen::OnHostAttached();
    // 목록 Element가 새로 생겼으므로 마지막 줄부터 보인다.
    ScrollHistoryToEnd();
}

Result<void> ChatScreen::AddMessage(Text speaker, StringView body) noexcept {
    if (objects_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const ObjectAccessContext access = objects_->OwnerAccess();
    ObjectAccessScope scope(access);
    // 목록이 참조를 가질 때까지 GC에서 지킨다.
    auto made = objects_->NewObject<Object>(access, GeneratedType<ChatLineViewModel>::Id());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    {
        auto line = objects_->ResolveForWrite<ChatLineViewModel>(access, made.Value().Handle());
        auto written =
            line ? line.Value().Get().Value()->SetLine(Move(speaker), Text::FromValue(body))
                 : Result<void>::Failure(line.Error());
        if (!written) {
            return written;
        }
    }

    bool follow = false;
    {
        auto history = objects_->Resolve<ui::ListViewWidget>(access, FindNamed(ChatHistoryName));
        if (!history) {
            return Result<void>::Failure(history.Error());
        }

        follow = history.Value().Get().Value()->ScrollDistanceRemaining() <= ChatFollowDistance;
    }

    if (auto trimmed = TrimLines(maxLines_ - 1); !trimmed) {
        return trimmed;
    }

    {
        auto history =
            objects_->ResolveForWrite<ui::ListViewWidget>(access, FindNamed(ChatHistoryName));
        auto added = history
                         ? history.Value().Get().Value()->AddItem(*objects_, made.Value().Handle())
                         : Result<void>::Failure(history.Error());
        if (!added) {
            return added;
        }
    }

    if (follow) {
        ScrollHistoryToEnd();
    }

    return Result<void>::Success();
}

bool ChatScreen::Send() noexcept {
    if (objects_ == nullptr) {
        return false;
    }

    const ObjectAccessContext access = objects_->OwnerAccess();
    ObjectAccessScope scope(access);
    {
        auto input =
            objects_->ResolveForWrite<ui::EditableTextWidget>(access, FindNamed(ChatInputName));
        if (!input) {
            return false;
        }

        // 확정 전 글자를 빼고 보내면 말이 잘린다.
        ui::EditableTextWidget& value = *input.Value().Get().Value();
        if (value.IsComposing()) {
            return false;
        }

        const StringView message = TrimMessage(value.GetText());
        if (message.IsEmpty()) {
            Log::Info(LogChat, "Nothing to send, the message is empty");
            return false;
        }

        // 줄이 글자의 사본을 가지므로 이 뒤에 입력란을 비운다.
        if (auto added = AddMessage(Loc("UiConversationSample.Chat.You", "You"), message); !added) {
            Log::Error(LogChat, "The message could not be added ({Error})", added.Error());
            return false;
        }

        if (auto cleared = value.SetText({}); !cleared) {
            Log::Warning(LogChat, "The chat input was not cleared ({Error})", cleared.Error());
        }
    }

    Log::Info(LogChat, "Message sent, {Lines} messages", LineCount());
    FocusInput();
    return true;
}

Result<void> ChatScreen::SetMaxLines(uint32 count) noexcept {
    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    maxLines_ = count;
    if (objects_ == nullptr) {
        return Result<void>::Success();
    }

    ObjectAccessScope scope(objects_->OwnerAccess());
    return TrimLines(count);
}

uint32 ChatScreen::MaxLines() const noexcept {
    return maxLines_;
}

usize ChatScreen::LineCount() const noexcept {
    if (objects_ == nullptr) {
        return 0;
    }

    auto history =
        objects_->Resolve<ui::ListViewWidget>(objects_->OwnerAccess(), FindNamed(ChatHistoryName));
    return history ? history.Value().Get().Value()->Items().Size() : 0;
}

ObjectHandle ChatScreen::FindNamed(StringView name) const noexcept {
    if (objects_ == nullptr) {
        return {};
    }

    auto tree = objects_->Resolve<ui::WidgetTree>(objects_->OwnerAccess(), Tree());
    if (!tree) {
        return {};
    }

    auto found = tree.Value().Get().Value()->FindWidget(*objects_, name);
    return found ? found.Value() : ObjectHandle{};
}

Result<void> ChatScreen::TrimLines(usize keep) noexcept {
    auto history = objects_->ResolveForWrite<ui::ListViewWidget>(objects_->OwnerAccess(),
                                                                 FindNamed(ChatHistoryName));
    if (!history) {
        return Result<void>::Failure(history.Error());
    }

    ui::ListViewWidget& list = *history.Value().Get().Value();
    const usize count = list.Items().Size();
    if (count <= keep) {
        return Result<void>::Success();
    }

    // SetListItems가 자기 배열을 받지 않게 사본을 넘긴다.
    Array<ObjectHandle> rest(objects_->ObjectAllocator());
    for (usize index = count - keep; index < count; ++index) {
        if (auto kept = rest.TryPushBack(list.Items()[index]); !kept) {
            return kept;
        }
    }

    return list.SetListItems(*objects_, rest.View());
}

void ChatScreen::ScrollHistoryToEnd() noexcept {
    auto history = objects_ != nullptr
                       ? objects_->ResolveForWrite<ui::ListViewWidget>(objects_->OwnerAccess(),
                                                                       FindNamed(ChatHistoryName))
                       : Result<Borrow<ui::ListViewWidget>>::Failure(ErrorCode::NotReady);
    if (!history) {
        return;
    }

    ui::ListViewWidget& list = *history.Value().Get().Value();
    if (!list.CachedElement()) {
        return;
    }

    if (auto moved = list.ScrollToEnd(); !moved) {
        Log::Warning(LogChat, "The chat history was not scrolled to the end ({Error})",
                     moved.Error());
    }
}

void ChatScreen::FocusInput() noexcept {
    ui::ScreenContainer* const container = Container();
    if (container == nullptr || !IsActive()) {
        return;
    }

    // 컨테이너의 초점 규칙은 남겨 둔 초점(보내기 버튼일 수 있다)이 먼저라 입력란에 직접 준다.
    SharedPtr<ui::Element> target;
    {
        auto input = objects_->Resolve<ui::EditableTextWidget>(objects_->OwnerAccess(),
                                                               FindNamed(ChatInputName));
        if (input) {
            target = input.Value().Get().Value()->CachedElement();
        }
    }

    ui::Application* const app = target ? ui::Application::Find(*target) : nullptr;
    if (app == nullptr) {
        return;
    }

    if (auto focused = app->SetFocus(container->UserId(), target); !focused) {
        Log::Warning(LogChat, "The chat input did not take the focus ({Error})", focused.Error());
    }
}

} // namespace rocks::conversation_sample
