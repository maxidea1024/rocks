#pragma once

#include "ShellFileNotices.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks {

class TextService;
struct TextCatalogDiagnostic;

} // namespace rocks

namespace rocks::editor {

class EditorNotifications;

// 번역 파일 거부 알림이 떠 있는 시간(초)이다(사용자 파일 실패 알림과 같다).
inline constexpr float TranslationNoticeExpire = UserFileFailureExpire;

// 번역 파일 거부를 셸 알림으로 보인다(Docs/Design/Localization 8.3절 "화면 알림", LZ3f2). 번역자가
// 파일을 깨뜨려 저장하면(크기·JSON5 문법·파일 머리) TextService가 이전 내용을 계속 쓰며
// OnFileRejected를 부르고, 이 객체가 Fail 알림(부제 `<파일>:<행>:<열>`, Show Log 링크)을 낸다.
// 붙일 때는 이미 난 거부(FileRejections — 처음 언어 고르기)도 알린다.
//
// 사용 예:
//   ShellTranslationNotices notices(allocator, notifications);
//   if (auto attached = notices.Attach(service); !attached) {
//       // Warning을 남기고 알림 없이 계속한다.
//   }
//
// 수명: service·notifications는 이 객체보다 오래 산다. 소멸자가 구독을 뗀다. 게임 스레드(셸 UI)
// 전용이다.
class ShellTranslationNotices final {
public:
    ShellTranslationNotices(Allocator& allocator, EditorNotifications& notifications) noexcept;
    ~ShellTranslationNotices() noexcept;

    ShellTranslationNotices(const ShellTranslationNotices&) = delete;
    ShellTranslationNotices& operator=(const ShellTranslationNotices&) = delete;

    // service의 OnFileRejected를 구독하고 지금 게시의 거부(FileRejections)를 알린다. 오류: 이미
    // 붙었으면 AlreadyExists, 구독 할당 실패.
    Result<void> Attach(TextService& service) noexcept;

    // diagnostic의 알림 내용이다(Show Log 링크는 빼고 — 그것은 셸에 붙은 notifications가 단다).
    // Fail 상태이고 문구는 usedPreviousContent로 고른다(이전 내용을 씀 / 원문이 보임). 부제는
    // `<파일>:<행>:<열>`(행·열이 0이면 파일만)이다. 오류: 부제 할당 실패.
    static Result<ui::NotificationInfo> MakeInfo(Allocator& allocator,
                                                 const TextCatalogDiagnostic& diagnostic) noexcept;

private:
    void Notify(const TextCatalogDiagnostic& diagnostic) noexcept;

    Allocator& allocator_;
    EditorNotifications& notifications_;
    TextService* service_ = nullptr;
    DelegateHandle handle_{};
};

} // namespace rocks::editor
