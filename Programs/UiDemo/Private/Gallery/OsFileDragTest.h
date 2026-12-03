#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui::gallery {

// 플랫폼 드롭 대상의 형식 판정, 좌표, 파일 경로 및 수명 계약을 검증한다.
bool VerifyOsFileDrag(Allocator& allocator) noexcept;

} // namespace rocks::ui::gallery
