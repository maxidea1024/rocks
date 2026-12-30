#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 셰이더 컴파일 결과(bucket `shader`)를 한 PC의 여러 worktree와 프로젝트가 함께 쓰는 폴더의
// 경로다(Docs/Design/AssetSystem 9.2절). 프로세스에 하나이고, 비어 있으면 공유하지 않는다.
//
// 제품 프로그램의 시작 코드가 환경 변수를 읽어 한 번 정하고, ReadNuggetCacheSettings가
// NuggetCacheSettings::sharedShaderPath로 넘긴다. 캐시를 여는 쪽은 아무것도 하지 않아도 된다.
//
// 사용 예(실행 파일의 시작 — 다른 스레드가 캐시를 열기 전):
//   String problem(allocator);
//   if (auto applied = ApplySharedShaderNuggetVariable(problem); !applied) {
//       // problem을 보인다: "ROCKS_SHADER_NUGGET_PATH: 'Shaders' must be an absolute folder path
//       // (InvalidArgument)"
//   }
namespace rocks {

// 공유 폴더의 절대 경로를 적는 환경 변수다.
inline constexpr const char* SharedShaderNuggetVariable = "ROCKS_SHADER_NUGGET_PATH";
// 경로의 byte 상한이다.
inline constexpr usize SharedShaderNuggetPathMaxBytes = 4095;

// 경로를 정한다(빈 값은 지운다 — 공유하지 않음). 폴더는 만들지 않는다. 오류(정한 값은 그대로):
// 절대 경로가 아니거나 쓸 수 없는 경로 InvalidArgument, SharedShaderNuggetPathMaxBytes를 넘으면
// CapacityExceeded.
// 스레드: 캐시 설정을 읽는 다른 스레드가 없을 때(시작) 부른다.
ROCKS_ASSETNUGGET_API Result<void> SetSharedShaderNuggetPath(StringView path) noexcept;

// 정한 경로다(없으면 빈 값). 다음 Set까지 유효하다.
ROCKS_ASSETNUGGET_API StringView SharedShaderNuggetPath() noexcept;

// 환경 변수 SharedShaderNuggetVariable을 읽어 경로로 정한다. 변수가 없거나 비면 아무것도 바꾸지
// 않고 성공이다. 실패하면 problem에 변수 이름, 값, 까닭을 적은 한 줄을 둔다(성공하면 빈 값). 오류:
// SetSharedShaderNuggetPath의 오류, 변수를 읽지 못한 오류, 할당 실패.
ROCKS_ASSETNUGGET_API Result<void> ApplySharedShaderNuggetVariable(String& problem) noexcept;

} // namespace rocks
