#pragma once

#include <Base/Types.h>

// ShaderCompileWorker 실행 파일 찾기다(Docs/Design/ShaderSystem 11.1절 SC14,
// BuildTargets 3.1·3.11절). 워커는 실행 파일 옆(동반 타깃 — Monolithic 프로그램)이거나, 같은 출력
// 뿌리의 ShaderCompileWorker 타깃 출력(선행 타깃 — Game·Modular 타깃)이다: 실행 파일 폴더가
// <out>/<도구>-<플랫폼>-<타깃>-<구성>/bin 이면
// <out>/<도구>-<플랫폼>-shadercompileworker-<구성>/bin이다. 셰이더 명령·쿠킹 단계·Development
// 공급자·시험이 함께 쓴다.
//
// 사용 예:
//   char worker[1024];
//   if (!shader::FindShaderCompileWorker(worker, sizeof(worker))) {
//       // 워커 타깃을 먼저 빌드하라고 알린다.
//   }
namespace rocks::shader {

// 워커 경로(NUL 종료)를 out에 둔다. 두 자리 모두 없거나 경로가 capacity를 넘으면 false다.
ROCKS_SHADERCOMPILER_API bool FindShaderCompileWorker(char* out, usize capacity) noexcept;

} // namespace rocks::shader
