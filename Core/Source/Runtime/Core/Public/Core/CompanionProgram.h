#pragma once

#include <Core/Text/StringView.h>

// 함께 빌드한 보조 프로그램(worker)의 실행 파일을 찾는다. 셰이더 컴파일 worker와 굽기 worker가
// 쓴다(Docs/Design/BuildTargets 3.11절의 출력 규칙).
//
// 찾는 순서:
// 1. 이 실행 파일과 같은 폴더(CompanionTargets).
// 2. 형제 출력 폴더(PrerequisiteTargets). 이 실행 파일의 자리가
//    "<out>/<도구>-<플랫폼>-<타깃>-<구성>/bin/"이면 <타깃>을 보조 프로그램 이름(소문자)으로 바꾼
//    폴더를 본다.
// 3. 이 실행 파일이 "<out>/X/bin/"에 있으면 "<out>/X-<이름 소문자>/bin/"을 본다. 빌드에
//    --output을 준 때의 자리다.
// 2와 3이 모두 있으면 나중에 쓴 파일이다. 두 가지로 번갈아 빌드하면 한쪽에 옛 프로그램이 남는다.
namespace rocks {

// name은 확장자 없는 프로그램 이름이다(ASCII). 찾으면 NUL로 끝나는 경로를 out에 두고 true다.
//
// 예:
//   char path[1024];
//   if (!FindCompanionProgram("IgnisWorker", path, sizeof(path))) { /* 빌드하지 않았다 */ }
ROCKS_CORE_API bool FindCompanionProgram(StringView name, char* out, usize capacity) noexcept;

// 위와 같지만 이 실행 파일의 폴더 대신 executableDirectory(구분자로 끝나야 한다)에서 찾는다.
ROCKS_CORE_API bool FindCompanionProgramFrom(StringView name, StringView executableDirectory,
                                             char* out, usize capacity) noexcept;

} // namespace rocks
