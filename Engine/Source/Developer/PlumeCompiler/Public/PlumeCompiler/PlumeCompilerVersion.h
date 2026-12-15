#pragma once

#include <Base/Types.h>

// Plume 컴파일러 의미 버전이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e4). 번역·최적화·백엔드가 같은 입력에 다른 결과를 내게 바뀌면
// 올린다. 컴파일 키
// (ComputePlumeSystemCompileKey)에 들어가 캐시·쿠킹 저장소의 옛 결과를 쓰지 않게 한다.
//
// 사용 예:
//   if (cachedVersion != PlumeCompilerVersion) { /* 다시 컴파일 */ }
namespace rocks {

inline constexpr uint32 PlumeCompilerVersion = 1;

} // namespace rocks
