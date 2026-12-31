#include "TextInputSession.h"

#include <Core/Diagnostics/Log.h>
#include <Input/TextInputMarker.h>

namespace rocks::platform {

TextInputClient* TextInputSession::Active() const noexcept {
    LockGuard guard(mutex_);
    return active_;
}

bool TextInputSession::AcceptsInputMethod() const noexcept {
    LockGuard guard(mutex_);
    return accepts_;
}

bool TextInputSession::IsComposing() const noexcept {
    return composing_;
}

usize TextInputSession::PendingCount() const noexcept {
    LockGuard guard(mutex_);
    return count_ - head_;
}

void TextInputSession::Activate(TextInputClient& client) noexcept {
    const bool accepts = client.AllowsInputMethod();
    composing_ = false;
    offset_ = 0;
    ++activations_;
    LockGuard guard(mutex_);
    Clear();
    active_ = &client;
    accepts_ = accepts;
}

void TextInputSession::UpdateInputMethodAllowed() noexcept {
    const TextInputClient* client = Active();
    const bool accepts = client != nullptr && client->AllowsInputMethod();
    LockGuard guard(mutex_);
    accepts_ = accepts;
}

bool TextInputSession::Deactivate(TextInputClient& client) noexcept {
    uint32 last = 0;
    {
        LockGuard guard(mutex_);
        if (active_ != &client) {
            return false;
        }

        last = nextSerial_ - 1;
    }

    // 확정의 처리기가 초점을 옮겨 이 세션을 끄거나 다시 켤 수 있다.
    const uint32 activation = activations_;
    (void)Process(last);
    if (composing_ && activations_ == activation) {
        composing_ = false;
        client.EndComposition();
    }

    LockGuard guard(mutex_);
    if (active_ == nullptr || activations_ != activation) {
        return false;
    }

    active_ = nullptr;
    accepts_ = false;
    Clear();
    return true;
}

bool TextInputSession::Cancel(TextInputClient& client) noexcept {
    LockGuard guard(mutex_);
    if (active_ != &client) {
        return false;
    }

    Clear();
    composing_ = false;
    return true;
}

bool TextInputSession::Fits(usize length) const noexcept {
    return count_ < MaxTextInputRecords && length <= MaxTextInputCodeUnits - textUsed_;
}

uint32 TextInputSession::Append(TextInputRecordKind kind, Span<const char16_t> text,
                                uint32 cursor) noexcept {
    const uint32 serial = nextSerial_++;
    for (usize i = 0; i < text.Size(); ++i) {
        text_[textUsed_ + i] = text[i];
    }

    entries_[count_++] = {
        serial, kind, static_cast<uint32>(textUsed_), static_cast<uint32>(text.Size()), cursor,
        0,      0};
    textUsed_ += text.Size();
    return serial;
}

void TextInputSession::DropCompositions() noexcept {
    // 남은 기록을 앞으로 당겨 모은다. 쓰는 자리는 읽는 자리보다 앞이라 덮어쓰지 않는다.
    usize kept = 0;
    usize used = 0;
    for (usize i = head_; i < count_; ++i) {
        Entry entry = entries_[i];
        if (entry.kind == TextInputRecordKind::Composition) {
            continue;
        }

        for (usize unit = 0; unit < entry.length && entry.offset != used; ++unit) {
            text_[used + unit] = text_[entry.offset + unit];
        }

        entry.offset = static_cast<uint32>(used);
        used += entry.length;
        entries_[kept++] = entry;
    }

    head_ = 0;
    count_ = kept;
    textUsed_ = used;
}

void TextInputSession::Clear() noexcept {
    head_ = 0;
    count_ = 0;
    textUsed_ = 0;
}

TextInputRecordResult TextInputSession::Overflow() noexcept {
    Clear();
    return {Append(TextInputRecordKind::End, {}, 0), true};
}

TextInputRecordResult TextInputSession::AppendOrOverflow(TextInputRecordKind kind,
                                                         Span<const char16_t> text,
                                                         uint32 cursor) noexcept {
    if (!accepts_) {
        return {};
    }

    if (!Fits(text.Size())) {
        DropCompositions();
        if (!Fits(text.Size())) {
            return Overflow();
        }
    }

    return {Append(kind, text, cursor), false};
}

TextInputRecordResult TextInputSession::Record(TextInputRecordKind kind, Span<const char16_t> text,
                                               uint32 cursor) noexcept {
    LockGuard guard(mutex_);
    return AppendOrOverflow(kind, text, cursor);
}

TextInputRecordResult TextInputSession::RecordEdit(TextInputRecordKind kind, uint32 begin,
                                                   uint32 length,
                                                   Span<const char16_t> text) noexcept {
    LockGuard guard(mutex_);
    auto result = AppendOrOverflow(kind, text, 0);
    if (result.serial && !result.overflowed) {
        entries_[count_ - 1].rangeBegin = begin;
        entries_[count_ - 1].rangeLength = length;
    }

    return result;
}

TextInputRecordResult TextInputSession::RecordOverflow() noexcept {
    LockGuard guard(mutex_);
    return accepts_ ? Overflow() : TextInputRecordResult{};
}

bool TextInputSession::Process(uint32 serial) noexcept {
    bool applied = false;
    while (true) {
        TextInputClient* client = nullptr;
        Entry entry{};
        // 처리기가 기록을 지우거나 더할 수 있으므로 글자까지 복사해 꺼낸다.
        char16_t text[MaxTextInputCodeUnits];
        {
            LockGuard guard(mutex_);
            if (active_ == nullptr || head_ == count_ ||
                !input::IsTextInputRecordAtOrBefore(entries_[head_].serial, serial)) {
                break;
            }

            client = active_;
            entry = entries_[head_++];
            for (uint32 unit = 0; unit < entry.length; ++unit) {
                text[unit] = text_[entry.offset + unit];
            }

            if (head_ == count_) {
                Clear();
            }
        }

        Apply(*client, entry, {text, entry.length});
        applied = true;
    }

    return applied;
}

void TextInputSession::BeginIfNeeded(TextInputClient& client) noexcept {
    if (composing_) {
        return;
    }

    uint32 begin = 0;
    uint32 length = 0;
    client.GetSelection(begin, length);
    compositionBegin_ = begin;
    compositionLength_ = length;
    composing_ = true;
    client.BeginComposition();
}

uint32 TextInputSession::Shift(const TextInputClient& client, uint32 position) const noexcept {
    const int64 shifted = static_cast<int64>(position) + offset_;
    const int64 length = static_cast<int64>(client.GetTextLength());
    return static_cast<uint32>(shifted < 0 ? 0 : (shifted > length ? length : shifted));
}

namespace {

inline constexpr LogCategory LogTextInputSession{"Platform.TextInput"};

} // namespace

void TextInputSession::Apply(TextInputClient& client, const Entry& entry,
                             Span<const char16_t> text) noexcept {
    // 진단(Trace — 호출마다라 Debug보다 아래): 문맥에 적용하는 기록이다(종류 번호는
    // TextInputRecordKind 순서).
    Log::Trace(LogTextInputSession,
               "Apply record kind {Kind} range [{Begin}, +{Length}) text {Units} units, shift "
               "{Shift}",
               static_cast<uint32>(entry.kind), entry.rangeBegin, entry.rangeLength, entry.length,
               offset_);
    switch (entry.kind) {
    case TextInputRecordKind::Composition:
        if (!composing_ && entry.length == 0) {
            // 조합 밖의 빈 조합은 아무 일도 아니다(선택 영역을 조합으로 잡아 지우지 않는다).
            break;
        }

        BeginIfNeeded(client);
        client.SetText(compositionBegin_, compositionLength_, text);
        compositionLength_ = entry.length;
        client.UpdateCompositionRange(compositionBegin_, compositionLength_);
        client.SetSelection(
            compositionBegin_ + (entry.cursor < entry.length ? entry.cursor : entry.length), 0);
        break;
    case TextInputRecordKind::Commit:
        BeginIfNeeded(client);
        client.SetText(compositionBegin_, compositionLength_, text);
        client.SetSelection(compositionBegin_ + entry.length, 0);
        composing_ = false;
        client.EndComposition();
        break;
    case TextInputRecordKind::End:
        if (composing_) {
            client.SetText(compositionBegin_, compositionLength_, {});
            client.SetSelection(compositionBegin_, 0);
            composing_ = false;
            client.EndComposition();
        }
        break;
    case TextInputRecordKind::Rebase: {
        // 조합 중이면 키는 IME가 먹으므로 어긋남이 없다(22.13절 위치 기준).
        offset_ = 0;
        if (!composing_) {
            uint32 begin = 0;
            uint32 length = 0;
            client.GetSelection(begin, length);
            offset_ = static_cast<int64>(begin) - static_cast<int64>(entry.rangeBegin);
        }
        break;
    }
    case TextInputRecordKind::CompositionBegin:
        BeginIfNeeded(client);
        break;
    case TextInputRecordKind::TextReplace: {
        const uint32 begin = Shift(client, entry.rangeBegin);
        const uint32 end = Shift(client, entry.rangeBegin + entry.rangeLength);
        if (composing_) {
            client.SetText(begin, end - begin, text);
        } else {
            // 조합 밖 편집은 확정 하나다(이력·변경 알림 한 번 — 자동 고침·이모지 패널).
            client.BeginComposition();
            client.SetText(begin, end - begin, text);
            client.EndComposition();
        }
        break;
    }
    case TextInputRecordKind::CompositionRange: {
        BeginIfNeeded(client);
        // 세션도 범위를 따라간다 — 넘침 '끝'이 이 범위를 지운다.
        compositionBegin_ = Shift(client, entry.rangeBegin);
        compositionLength_ =
            Shift(client, entry.rangeBegin + entry.rangeLength) - compositionBegin_;
        client.UpdateCompositionRange(compositionBegin_, compositionLength_);
        break;
    }
    case TextInputRecordKind::CompositionCommit:
        if (composing_) {
            composing_ = false;
            client.EndComposition();
        }
        break;
    case TextInputRecordKind::Selection: {
        const uint32 begin = Shift(client, entry.rangeBegin);
        client.SetSelection(begin, Shift(client, entry.rangeBegin + entry.rangeLength) - begin);
        break;
    }
    }
}

} // namespace rocks::platform
