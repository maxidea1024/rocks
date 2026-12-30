#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

class MessageLogListing;

// Message Log listing 등록부다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D2 — UE
// FMessageLogModule::RegisterLogListing·OpenMessageLog 대응). 패널은 등록 순서대로 범주 목록을
// 보이고, Show는 패널을 열어 그 listing을 고르게 한다.
//
// 사용 예:
//   MessageLogRegistry logs(allocator);
//   (void)logs.Register("Sparks", Text(SparksLogNameText), sparksListing);
//   logs.SetShowAction(MessageLogRegistry::ShowAction::CreateLambda([&panels]() noexcept {
//       (void)panels.Open(ShellMessageLogPanelId);
//   }));
//   (void)logs.Show("Sparks");
//
// 수명: 셸 실행이 패널 등록부보다 먼저 만들고 나중에 부순다. listing은 등록된 동안 산다. UI
// 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API MessageLogRegistry {
public:
    // Show가 부르는 셸 동작이다(Message Log 패널 열기).
    using ShowAction = Delegate<void()>;

    explicit MessageLogRegistry(Allocator& allocator) noexcept;

    MessageLogRegistry(const MessageLogRegistry&) = delete;
    MessageLogRegistry& operator=(const MessageLogRegistry&) = delete;

    // listing을 id(복사해 둔다)와 표시 이름으로 뒤에 더한다. 오류: 빈 id InvalidArgument, 같은 id
    // AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> Register(StringView id, Text displayName, MessageLogListing& listing) noexcept;
    // id listing을 뺀다. 오류: 없는 id NotFound.
    Result<void> Unregister(StringView id) noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    StringView IdAt(usize index) const noexcept;
    const Text& NameAt(usize index) const noexcept;
    MessageLogListing& ListingAt(usize index) const noexcept;
    // 등록 일련번호다(1부터, 해제 뒤 같은 id를 다시 등록해도 새 번호 — 알림 링크가 가리킨다).
    uint32 SerialAt(usize index) const noexcept;

    // id의 index다. 없으면 거짓이다.
    bool Find(StringView id, usize& index) const noexcept;

    // 등록·해제·보이기 요청마다 오른다(패널이 다시 지을지 본다).
    uint64 Version() const noexcept {
        return version_;
    }

    // Show가 부를 동작을 단다(다시 부르면 바꾼다). 빈 동작은 뗀다.
    void SetShowAction(ShowAction&& action) noexcept;

    // 보이기 요청을 남기고 Version을 올린 뒤 셸 동작으로 패널을 연다. 동작이 없거나 모르는 id면
    // Warning과 거짓이다.
    bool Show(StringView id) noexcept;
    // 등록 번호로 Show다(알림 링크). 해제된 번호면 Warning과 거짓이다.
    bool ShowSerial(uint32 serial) noexcept;

    // 남은 보이기 요청의 listing index를 한 번 돌려준다(패널 갱신). 요청이 없거나 그 listing이
    // 해제됐으면 거짓이다.
    bool TakeShowRequest(usize& index) noexcept;

private:
    struct Entry {
        String id;
        Text displayName;
        MessageLogListing* listing = nullptr;
        uint32 serial = 0;
    };

    bool ShowEntry(usize index) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
    ShowAction show_;
    uint64 version_ = 0;
    uint32 nextSerial_ = 1;
    // 남은 보이기 요청의 등록 번호다(0은 없음).
    uint32 requestedSerial_ = 0;
};

} // namespace rocks::editor
