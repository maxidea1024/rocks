#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 창 호스트가 주는 링크 열기 서비스다(Docs/Design/UiToolkit 27.10절 — UE
// FPlatformProcess::LaunchURL· ShouldLaunchUrl·LaunchURLOverrideDelegate). 리치 텍스트
// 링크·Hyperlink·마크다운 링크가 클릭 콜백이 처리하지 않은 href를 여기로 연다. 창 호스트가 Core
// OpenUrl(UrlPolicy 판정 → OS 열기 → 원인 로그)로 구현해 Application에 단다. 앱 전체의
// 정책·가로채기를 한 곳에서 바꾼다(UI 밖 코드는 OpenUrl을 직접 쓴다). 서비스가 없으면 링크는 열리지
// 않는다(헤드리스·시험 — 경고 로그).
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(창 호스트):
//   class HostLinks final : public LinkService {
//       Result<void> OpenLink(StringView url) noexcept override { return OpenUrl(policy_, url); }
//       UrlPolicy policy_;
//   };
//   (void)app.SetLinkService(service);
class LinkService {
public:
    virtual ~LinkService() noexcept = default;
    // url을 연다. 정책 거부는 InvalidArgument, 그 밖의 실패는 플랫폼 오류다. 구현이 원인을 경고
    // 로그로 남긴다.
    virtual Result<void> OpenLink(StringView url) noexcept = 0;
};

} // namespace rocks::ui
