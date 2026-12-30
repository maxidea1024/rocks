#pragma once

#include <Base/Types.h>

namespace rocks::shader {

// 라이브러리에서 뺀 머티리얼 묶음의 이유다.
enum class ShaderBundleDropReason : uint8 {
    // 그 묶음의 job이 실패했다.
    JobFailed,
    // 묶음 정규화 문제다(ShaderLibraryBundleProblemKind와 같은 뜻).
    Collision,
    Inconsistent,
    UnknownVertexInput,
    // 컴파일은 됐지만 그 묶음의 셰이더가 하나도 없다(예: 정점 입력을 하나도 켜지 않은 머티리얼).
    // 렌더러가 찾을 항목이 영영 생기지 않으므로 받아들인 묶음으로 치지 않는다. 오류는 아니다.
    NoShaders
};

ROCKS_SHADERCOMPILER_API const char*
ShaderBundleDropReasonName(ShaderBundleDropReason reason) noexcept;

} // namespace rocks::shader
