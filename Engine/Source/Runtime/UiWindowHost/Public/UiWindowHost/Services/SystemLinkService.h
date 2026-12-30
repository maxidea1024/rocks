#pragma once

#include <Core/Text/UrlPolicy.h>
#include <UiCore/LinkService.h>

namespace rocks::ui {

// 링크 열기 서비스다(Docs/Design/UiToolkit 27.10절). 리치 텍스트 링크의 href를 기본 정책(http·
// https·mailto)으로 판정해 OS 기본 처리기로 연다(Core OpenUrl — 거부·실패·셸 대체는 그쪽이 경고
// 로그로 남긴다).
//
// 사용 예:
//   auto links = SharedPtr<SystemLinkService>::TryMake(allocator, allocator);
//   (void)app.SetLinkService(links.Value());
class ROCKS_UIWINDOWHOST_API SystemLinkService final : public LinkService {
public:
    explicit SystemLinkService(Allocator& allocator) noexcept;

    Result<void> OpenLink(StringView url) noexcept override;

private:
    UrlPolicy policy_;
};

} // namespace rocks::ui
