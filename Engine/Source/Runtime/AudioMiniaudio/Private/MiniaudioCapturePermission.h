#pragma once

#include "MiniaudioSupport.h"

#include <Core/Diagnostics/Log.h>

// 플랫폼별 마이크 권한 구현의 내부 접점이다(Docs/Design/AudioSystem 3.57.45.7절). 구현은
// Private/Win64(Windows), Private/Android, Private/Apple(macOS·iOS)에 하나씩 있고 Build.cs가 플랫폼
// 폴더만 빌드한다. 권한 함수 선언(PlatformCapturePermission·NoteCaptureOpenResult)은 시험이
// 부르므로 내보내기 허용 헤더인 MiniaudioSupport.h에 있다.
namespace rocks::audio::miniaudio_support {

// capture backend·권한 구현의 로그 카테고리다.
inline constexpr LogCategory LogMiniaudioCapture{"AudioMiniaudio"};

} // namespace rocks::audio::miniaudio_support
