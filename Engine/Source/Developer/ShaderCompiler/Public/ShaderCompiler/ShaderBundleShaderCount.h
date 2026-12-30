#pragma once

#include <Base/Types.h>

namespace rocks::shader {

// 라이브러리에 든 머티리얼 묶음 하나의 셰이더 수다(정점 입력과 순열마다 하나씩 센다).
struct ShaderBundleShaderCount {
    uint64 bundleId = 0;
    uint32 shaders = 0;
};

} // namespace rocks::shader
