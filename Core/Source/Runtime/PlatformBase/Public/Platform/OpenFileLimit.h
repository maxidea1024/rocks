#pragma once

#include <Platform/File.h>

// 이 프로세스가 한꺼번에 열 수 있는 파일과 소켓의 수다. 소켓을 수백 개 여는 도구가 시작할 때 한 번
// 부른다(Docs/Design/GameNetworking 7.58절).
//
// - Posix: RLIMIT_NOFILE의 지금 값(soft limit)이 모자라면 허락된 데까지 올린다. 보통 256이나
//   1,024로 시작한다. 낮추지는 않는다.
// - Windows: 프로세스마다 정한 수가 없으므로 언제나 성공이다.
//
// 실패: 허락된 값(hard limit)이 count보다 작으면 Overflow, 그 밖은 OS 오류다. 실패하면 지금 값을
// 그대로 둔다.
//
// 사용 예:
//   if (!platform::RaiseOpenFileLimit(botCount * 3 + 64)) { /* 수를 줄이라고 알린다 */ }
namespace rocks::platform {

ROCKS_PLATFORMBASE_API FileStatus RaiseOpenFileLimit(uint64 count) noexcept;

} // namespace rocks::platform
