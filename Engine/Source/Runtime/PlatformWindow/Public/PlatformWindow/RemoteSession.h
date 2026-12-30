#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 원격 데스크톱 세션에서 도는지다(UE FPlatformMisc::IsRemoteSession — Docs/Design/RocksStrata
// 37장 37.12절 7). Win64는 GetSystemMetrics(SM_REMOTESESSION)이 0이 아니면 참이고, 그 밖 플랫폼은
// 거짓이다(UE Generic과 같다). 원격 세션에서는 화면 갱신이 비싸 편집 viewport가 Realtime을 끈 채
// 시작한다(UE EditorViewportLayout — bRealtime = !IsRemoteSession()). 어느 스레드에서나 부른다.
//
// 사용 예:
//   const bool realtime = perspective && !platform::IsRemoteSession();
ROCKS_PLATFORMWINDOW_API bool IsRemoteSession() noexcept;

} // namespace rocks::platform
