#pragma once

#include <Core/Memory/UniquePtr.h>
#include <WebBrowser/BrowserEngine.h>

namespace rocks::web {

// CEF 엔진을 만든다. CEF는 첫 페이지를 만들 때 시작한다. CEF 배포판이 없는 플랫폼에서는
// NotFound이고, 그때 호스트에는 웹 페이지 엔진이 없다.
ROCKS_WEBBROWSERCHROMIUM_API Result<UniquePtr<BrowserEngine>>
MakeChromiumEngine(Allocator& allocator) noexcept;

} // namespace rocks::web
