#pragma once

#include <SparksCompiler/Compilation.h>

namespace rocks::sparks::tools::detail {

// module의 최상위 클래스 name의 심볼이다(없으면 NoSymbol). Names 단계의 결과를 본다.
uint32 FindModuleClass(const Compilation& compilation, uint32 module, StringView name) noexcept;

// symbol의 기반 체인에 엔진 타입 LevelScript가 있는지다. NoSymbol이면 거짓이다.
bool DerivesFromLevelScript(const Compilation& compilation, uint32 symbol) noexcept;

} // namespace rocks::sparks::tools::detail
