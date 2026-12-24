#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// GPU 시뮬레이션의 반투명 머티리얼이 읽는 프레임이다(UE ENiagaraRendererGpuTranslucentLatency
// — Docs/Design/Plume 10.3절).
ROCKS_ENUM()
enum class PlumeGpuTranslucentLatency : uint8 {
    // 프로젝트 렌더 기본값(PlumeRenderDefaults::gpuTranslucentLatency)을 따른다.
    ProjectDefault = 0,
    // 이번 프레임 데이터를 읽는다.
    Immediate = 1,
    // 시뮬레이션이 불투명 뒤에 돌면 지난 프레임 데이터를 읽는다.
    Latent = 2,
};

} // namespace rocks
