#pragma once

#include <Core/Commandlet/Commandlet.h>

namespace rocks::commandlet_host {

// "script-module" 명령이다(Docs/Design/SparksRelease.ko.md 7.1절). 하위 명령:
//   script-module pack <program list> <out.sparkmod> --module <package>
//   script-module info <in.sparkmod>
// pack은 `sparks build --program`이 쓴 목록에서 패키지 하나를 외부 모듈 꾸러미로 만든다. 서명은
// `content-sign sign-module`이 한다. 사용법 오류 2, 파일·내용 오류 1, 성공 0이다. context는 작업
// 메모리에 쓰는 Allocator*다.
Result<int32> RunScriptModuleCommand(void* context, Span<const StringView> args,
                                     CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
