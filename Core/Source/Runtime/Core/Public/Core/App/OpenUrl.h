#pragma once

#include <Core/Result.h>
#include <Core/Text/UrlPolicy.h>

namespace rocks {

// URL을 OS 기본 처리기(브라우저·메일 앱)로 연다(UE FPlatformProcess::LaunchURL —
// Docs/Design/UiToolkit 27.10절). UI·게임·에디터 어디서나 쓰는 진입점이다: policy 판정 →
// platform::LaunchUrl → 원인 로그.
//
// - 정책 거부: 판정 이름과 함께 경고 로그, InvalidArgument.
// - 브라우저 직접 실행이 안 돼 셸로 연 경우: 성공이지만 멈춘 단계와 OS 원인을 경고 로그로 남긴다
//   (조용한 대체가 아니다).
// - 실패: 플랫폼 상태를 FileErrorCode로 바꾼 오류(연결된 앱 없음 NotFound, 미지원 플랫폼
//   Unsupported, 셸 실패 DependencyFailed)와 경고 로그.
//
// 게임 lane(COM STA 스레드)에서 부른다. 동기 호출이라 짧게 막힐 수 있다.
//
// 사용 예:
//   UrlPolicy policy(allocator);
//   if (auto opened = OpenUrl(policy, "https://example.com/help"); !opened) { ... }
ROCKS_CORE_API Result<void> OpenUrl(const UrlPolicy& policy, StringView url) noexcept;

} // namespace rocks
