#pragma once

#include <SparksCompiler/Compilation.h>

namespace rocks::sparks::tools::detail {

// module의 최상위 클래스 name의 심볼이다(없으면 NoSymbol). Names 단계의 결과를 본다.
uint32 FindModuleClass(const Compilation& compilation, uint32 module, StringView name) noexcept;

// symbol의 기반 체인에 엔진 타입 LevelScript가 있는지다. NoSymbol이면 거짓이다.
bool DerivesFromLevelScript(const Compilation& compilation, uint32 symbol) noexcept;

// 멤버 이름을 바꾸면 없어질 수 있는 진단인지다. import가 겹치는 진단(S0311)은 멤버 이름과 상관없다.
bool IsMemberNameDiagnostic(DiagnosticCode code) noexcept;

// symbol이 확장 이벤트(`event Actor.X`)인지다. 선언한 모듈을 import해야 보인다(S0815).
bool IsExtensionEventSymbol(const Compilation& compilation, uint32 symbol) noexcept;

// package의 모듈이 target 패키지의 모듈을 import할 수 있는지다(같은 패키지나 manifest의 의존
// 패키지). 어느 쪽이든 NoPackage면 거짓이다.
bool CanImportPackage(const Compilation& compilation, uint32 package, uint32 target) noexcept;

} // namespace rocks::sparks::tools::detail
