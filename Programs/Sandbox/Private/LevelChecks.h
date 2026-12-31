#pragma once

#include "LevelCheck.h"
#include "SandboxLevelCheck.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

namespace sandbox {

// check의 레벨 검사를 만든다(두 호스트가 함께 쓴다 — LevelCheck.h).
//
// - capturePath: 화면을 남기는 실행의 PNG 경로다(`--capture`, null이면 파일을 쓰지 않고 판정만
//   한다). slot 0은 호스트가 이 경로에 쓰고, 검사는 나머지 단계 화면을 이 이름 뒤에 말을 붙여
//   쓴다. 돌려준 객체보다 오래 산다.
//
// 오류: None은 InvalidArgument, 할당 실패는 OutOfMemory다.
rocks::Result<rocks::UniquePtr<LevelCheck>> CreateLevelCheck(rocks::Allocator& allocator,
                                                             SandboxLevelCheck check,
                                                             const char* capturePath) noexcept;

} // namespace sandbox
