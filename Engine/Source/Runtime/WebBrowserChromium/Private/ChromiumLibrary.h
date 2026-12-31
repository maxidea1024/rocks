#pragma once

#include "ChromiumApi.h"

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Platform/DynamicLibrary.h>

namespace rocks::web {

// libcef 공유 라이브러리와 함수 표다. 실행 파일 폴더의 Cef 폴더에서 절대 경로로 연다. 처음 페이지를
// 만들 때 열고 다시 내리지 않는다(libcef는 내린 뒤에도 도는 스레드를 남긴다).
class ChromiumLibrary {
public:
    explicit ChromiumLibrary(Allocator& allocator) noexcept;
    ~ChromiumLibrary() noexcept;

    ChromiumLibrary(const ChromiumLibrary&) = delete;
    ChromiumLibrary& operator=(const ChromiumLibrary&) = delete;

    // directory는 CEF 파일을 둔 폴더의 절대 경로다. 라이브러리·함수가 없으면 NotFound, API 판이
    // 다르면 Unsupported다.
    Result<void> Open(StringView directory) noexcept;

    const ChromiumFunctions& Functions() const noexcept {
        return functions_;
    }

    StringView Directory() const noexcept {
        return directory_.View();
    }

    // 폴더 기준 경로 relative의 절대 경로다.
    Result<String> PathOf(StringView relative) const noexcept;

private:
    Allocator& allocator_;
    String directory_;
    ChromiumFunctions functions_;
    // 정적 저장소의 라이브러리다(Open이 만든다).
    platform::DynamicLibraryLease lease_;
};

} // namespace rocks::web
