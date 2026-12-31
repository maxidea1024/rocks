#pragma once

#include "TextInputRecord.h"

#include <Core/Containers/Span.h>
#include <Platform/Sync.h>
#include <PlatformWindow/TextInputClient.h>

// 창의 IME 기록 버퍼와 적용 규칙이다(Docs/Design/UiToolkit 19.2절 — 플랫폼 공용). OS 메시지 처리가
// 문자열을 메시지 시점에 Record하고 그 번호를 입력 큐 표지(TextInputMethod)에 싣는다. 게임 lane이
// 표지 자리에서 Process해 문맥에 적용한다. OS 호출이 없어 EngineTests로 시험한다.
//
// 적용 규칙(UE FTextInputMethodSystem IMM 경로와 같다):
//   - 첫 조합·확정이 조합을 시작한다. 그때의 선택 영역이 조합 범위가 된다(입력이 선택을 바꾼다).
//   - 조합: 조합 범위를 새 문자열로 바꾸고, 범위와 caret(문자열 안 커서)을 알린다.
//   - 확정: 조합 범위를 확정 문자열로 바꾸고 caret을 그 뒤에 둔 다음 EndComposition한다.
//   - 끝: 확정 없이 끝났으면(취소) 조합 범위를 지우고 EndComposition한다.
//   - TSF 기록(22.13절 — 거울 문서의 편집을 그대로 옮긴다): 위치 기준(Rebase — 어긋남), 조합
//     시작, 글자 바꿈(조합 중이면 미리보기, 아니면 Begin·SetText·End 확정 하나), 조합 범위(세션도
//     따라가 넘침 '끝'이 그 범위를 지운다), 조합 확정, 선택.
//
// 번호는 다시 쓰지 않는다. Activate·Deactivate·Cancel이 남은 기록을 지우므로 큐에 남은 옛 표지는
// 새 문맥의 기록을 처리하지 않는다.
//
// 스레드: 기록(Record·RecordEdit·RecordOverflow)과 AcceptsInputMethod는 어느 스레드에서나 부른다
// (macOS는 메인 스레드가 기록하고 게임 lane이 적용한다). 나머지는 창 소유 스레드에서만 부른다.
// 문맥의 함수는 창 소유 스레드에서, 잠금을 쥐지 않고 부른다. 그래서 문맥의 처리기가 초점을 옮기며
// 이 세션을 다시 불러도 되고, 그동안 다른 스레드가 기록해도 된다.
//
// 사용 예(Win64 창):
//   auto result = session.Record(TextInputRecordKind::Commit, text, 0);   // WM_IME_COMPOSITION
//   if (result.serial) { queue.Push(InputEvent::TextInputMethod(*result.serial)); }
//   session.Process(event.textInputRecord);                               // 게임 lane, 표지 자리
namespace rocks::platform {

// 시험(TextInputSessionTests)이 부르므로 export한다(Modular 링크).
class ROCKS_PLATFORMWINDOW_API TextInputSession {
public:
    TextInputClient* Active() const noexcept;
    // IME 기록을 받는지다(활성 문맥이 있고, 켤 때나 마지막 UpdateInputMethodAllowed 때 IME를
    // 허용했다). 문맥에 묻지 않으므로 어느 스레드에서나 부른다.
    bool AcceptsInputMethod() const noexcept;
    bool IsComposing() const noexcept;
    usize PendingCount() const noexcept;

    // 활성 문맥을 client로 바꾼다. 앞 문맥은 끝내지 않는다(호출자가 Deactivate를 먼저 한다).
    void Activate(TextInputClient& client) noexcept;
    // 활성 문맥이 IME를 허용하는지 다시 묻는다(같은 문맥이 비밀번호·읽기 전용이 됐거나 풀렸다).
    void UpdateInputMethodAllowed() noexcept;
    // client가 활성이면 남은 기록을 처리하고, 그래도 조합 중이면 미리보기를 그대로 확정한 뒤 끈다.
    // 껐으면 true다. 활성이 아니었거나, 확정의 처리기가 그사이 껐거나 다시 켰으면 false다(그때의
    // 활성 문맥은 그대로 둔다).
    bool Deactivate(TextInputClient& client) noexcept;
    // client가 활성이면 남은 기록을 버리고 조합 추적을 끝낸다(문맥은 미리보기를 이미 버렸다).
    bool Cancel(TextInputClient& client) noexcept;

    // 기록 하나를 넣는다. 자리가 없으면 남은 조합 기록을 지우고(뒤 기록이 미리보기를 덮는다),
    // 그래도 없으면 넘침이다(남은 기록을 모두 버리고 '끝' 하나).
    TextInputRecordResult Record(TextInputRecordKind kind, Span<const char16_t> text,
                                 uint32 cursor) noexcept;
    // TSF 기록이다(kind는 Rebase·CompositionBegin·TextReplace·CompositionRange·
    // CompositionCommit·Selection, 범위는 UTF-16 — Rebase는 begin만). 글자는 TextReplace만 쓴다.
    // 자리가 없으면 Record와 같다.
    TextInputRecordResult RecordEdit(TextInputRecordKind kind, uint32 begin, uint32 length,
                                     Span<const char16_t> text = {}) noexcept;
    // 문자열을 읽을 수 없을 만큼 길다(창 버퍼를 넘음) — Record의 넘침과 같다.
    TextInputRecordResult RecordOverflow() noexcept;
    // serial 이하의 남은 기록을 순서대로 적용한다. 적용한 것이 있으면 true다.
    bool Process(uint32 serial) noexcept;

private:
    struct Entry {
        uint32 serial;
        TextInputRecordKind kind;
        uint32 offset;
        uint32 length;
        uint32 cursor;
        // TSF 기록의 범위다.
        uint32 rangeBegin;
        uint32 rangeLength;
    };

    bool Fits(usize length) const noexcept ROCKS_REQUIRES(mutex_);
    uint32 Append(TextInputRecordKind kind, Span<const char16_t> text, uint32 cursor) noexcept
        ROCKS_REQUIRES(mutex_);
    TextInputRecordResult AppendOrOverflow(TextInputRecordKind kind, Span<const char16_t> text,
                                           uint32 cursor) noexcept ROCKS_REQUIRES(mutex_);
    TextInputRecordResult Overflow() noexcept ROCKS_REQUIRES(mutex_);
    void DropCompositions() noexcept ROCKS_REQUIRES(mutex_);
    void Clear() noexcept ROCKS_REQUIRES(mutex_);
    void BeginIfNeeded(TextInputClient& client) noexcept;
    // 기록 하나를 문맥에 적용한다. text는 기록에서 복사한 글자다.
    void Apply(TextInputClient& client, const Entry& entry, Span<const char16_t> text) noexcept;
    // TSF 기록 위치에 Rebase 어긋남을 더하고 문맥 글자 안으로 자른다.
    uint32 Shift(const TextInputClient& client, uint32 position) const noexcept;

    // 두 스레드가 만지는 기록이다. 쥔 채 문맥이나 다른 모듈을 부르지 않는다(다른 잠금을 잡지
    // 않는다).
    mutable Mutex mutex_;
    TextInputClient* active_ ROCKS_GUARDED_BY(mutex_) = nullptr;
    bool accepts_ ROCKS_GUARDED_BY(mutex_) = false;
    Entry entries_[MaxTextInputRecords] ROCKS_GUARDED_BY(mutex_){};
    char16_t text_[MaxTextInputCodeUnits] ROCKS_GUARDED_BY(mutex_){};
    usize head_ ROCKS_GUARDED_BY(mutex_) = 0;
    usize count_ ROCKS_GUARDED_BY(mutex_) = 0;
    usize textUsed_ ROCKS_GUARDED_BY(mutex_) = 0;
    uint32 nextSerial_ ROCKS_GUARDED_BY(mutex_) = 1;
    // 아래는 창 소유 스레드만 만진다.
    // Activate를 부른 횟수다. 처리기 안에서 다시 켰는지 가린다.
    uint32 activations_ = 0;
    bool composing_ = false;
    uint32 compositionBegin_ = 0;
    uint32 compositionLength_ = 0;
    // 마지막 Rebase의 어긋남이다(UTF-16).
    int64 offset_ = 0;
};

} // namespace rocks::platform
