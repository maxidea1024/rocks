#pragma once

#include <ShaderCompilerCommon/ShaderFormatDefinition.h>

namespace rocks::shader {

// 이 프로세스가 셰이더를 만드는 호스트다(HostConfig의 플랫폼 이름 — macOS 개발 호스트는 arm64).
//
// 사용 예:
//   if (!format.definition.CanProduceOn(CurrentShaderHost())) { ... 이 컴퓨터에서 만들 수 없다 ...
//   }
ROCKS_SHADERCOMPILER_API ShaderHost CurrentShaderHost() noexcept;

} // namespace rocks::shader
