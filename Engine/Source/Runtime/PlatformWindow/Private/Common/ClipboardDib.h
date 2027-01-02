#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::platform {

// Windows 클립보드의 DIB(CF_DIB)를 BMP 파일로 만든다. DIB는 파일 머리가 없는 BMP라, 화소가 시작하는
// 자리를 구해 머리만 붙인다. 화소는 보지 않는다. 오류: 머리나 팔레트가 dib보다 길면 CorruptData,
// 파일 크기가 4 GB를 넘으면 Overflow, 할당 실패. 실패하면 file은 정해지지 않는다.
ROCKS_PLATFORMWINDOW_API Result<void> MakeBmpFromDib(Span<const uint8> dib,
                                                     Array<uint8>& file) noexcept;

} // namespace rocks::platform
