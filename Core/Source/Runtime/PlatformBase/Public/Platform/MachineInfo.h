#pragma once

#include <Base/Types.h>

// 재거나 진단한 결과에 함께 적는 기계의 정보다. 사람이 읽는 글이므로 갈라 쓰지 않는다.
namespace rocks::platform {

// 프로세서의 상품 이름(x64의 brand string)을 UTF-8로 buffer에 쓰고 byte 수를 돌려준다. NUL은 쓰지
// 않는다. 길면 자르고, 알 수 없으면(ARM) 0이다. 어느 스레드에서나 부를 수 있다.
//
// 사용 예:
//   char name[64];
//   const StringView cpu(name, platform::ReadCpuName(name, sizeof(name)));
ROCKS_PLATFORMBASE_API usize ReadCpuName(char* buffer, usize capacity) noexcept;

// 운영체제의 이름과 버전("Windows 10.0.26300", "Linux 6.8.0")을 쓴다. 규칙은 ReadCpuName과 같다.
ROCKS_PLATFORMBASE_API usize ReadOsName(char* buffer, usize capacity) noexcept;

} // namespace rocks::platform
