#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

// 화면 판독기가 읽을 문구를 받는 창 서비스다(Docs/Design/UiToolkit 53.14.5절 — UE
// FGenericAccessibleMessageHandler::MakeAccessibleAnnouncement). 창 호스트(UiWindowHost
// WindowAccessibility)가 Application::SetAnnouncementService로 단다. 앱은 이 서비스를 직접 부르지
// 않고 Application::Announce를 쓴다.
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(시험용 구현):
//   class LastAnnouncement final : public AnnouncementService {
//       void Announce(StringView text) noexcept override { (void)last.TryAssign(text); }
//   };
class AnnouncementService {
public:
    virtual ~AnnouncementService() noexcept = default;
    // 그 창의 언어로 푼 문구다. 듣는 도구가 없으면 버린다.
    virtual void Announce(StringView text) noexcept = 0;
};

} // namespace rocks::ui
