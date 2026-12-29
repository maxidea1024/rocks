#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 업스케일러가 싣는 라이브러리의 버전이다(Docs/Design/Renderer 50.8a절 — 옵션창이
// 보인다). 모두 0이면 모른다.
struct UpscalerVersion {
    uint32 major = 0;
    uint32 minor = 0;
    uint32 patch = 0;

    bool IsKnown() const noexcept {
        return major != 0 || minor != 0 || patch != 0;
    }

    bool operator==(const UpscalerVersion&) const noexcept = default;
};

} // namespace rocks::render
