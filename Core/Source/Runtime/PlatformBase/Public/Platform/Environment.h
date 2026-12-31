#pragma once

#include <Platform/File.h>

// 프로세스의 환경 변수를 읽는다(UE FPlatformMisc::GetEnvironmentVariable 대응).
namespace rocks::platform {

// 환경 변수 name(UTF-8, NUL 종료)의 값을 UTF-8로 buffer에 쓰고 길이를 bytes에 둔다(NUL은 세지
// 않지만 buffer에는 쓴다). 빈 값은 성공이고 0이다.
//
// PC마다 다른 값(다른 프로젝트와 함께 쓰는 폴더 같은 것)을 프로그램이 시작할 때 읽는 데 쓴다.
// 프로젝트 안에서 정할 수 있는 값은 설정 파일에 둔다. 모듈 깊은 곳에서 읽으면 시험이 PC의 값에
// 따라 달라지므로 실행 파일의 시작 코드가 읽어 넘긴다.
//
// 실패(bytes는 Overflow만 0이 아니다): 없는 변수 NotFound, buffer가 모자라면 Overflow이고 bytes는
// 필요한 길이(NUL 제외), name이나 buffer가 null이거나 name이 비면 InvalidArgument, 값을 UTF-8로
// 바꿀 수 없으면 InvalidArgument(Windows — 짝 없는 surrogate).
//
// 스레드: 다른 스레드가 환경 변수를 바꾸지 않는 동안 부른다.
//
// 사용 예:
//   char folder[1024];
//   usize bytes = 0;
//   const FileStatus read =
//       ReadEnvironmentVariable("ROCKS_SHADER_NUGGET_PATH", folder, sizeof(folder), bytes);
//   if (read) { Use(folder, bytes); }
//   else if (read.code != FileCode::NotFound) { Report(read); }
ROCKS_PLATFORMBASE_API FileStatus ReadEnvironmentVariable(const char* name, char* buffer,
                                                          usize capacity, usize& bytes) noexcept;

} // namespace rocks::platform
