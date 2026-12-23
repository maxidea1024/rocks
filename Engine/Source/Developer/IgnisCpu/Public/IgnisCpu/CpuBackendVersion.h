#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// CPU 백엔드가 만드는 누적 값의 판이다(Docs/Design/Ignis 14.10.12절). 같은 입력의 결과가 달라지면
// 올린다. 단위 파일의 조건과 게시한 자료의 판 문자열에 든다.
inline constexpr uint32 CpuBackendVersion = 6;

} // namespace rocks::ignis
