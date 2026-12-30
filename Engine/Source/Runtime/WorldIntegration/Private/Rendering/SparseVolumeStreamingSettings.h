#pragma once

#include <Config/CVar.h>

// 이종 볼륨이 SVT 스트리밍을 요청할 때 읽는 CVar다(Docs/Design/Renderer 47.5g절 6). 정의와 등록은
// WorldIntegrationSettings.cpp다. 스트리밍 관리자의 CVar는 Renderer에 있다.
namespace rocks::sparse_volume_streaming_settings {

// UE r.SparseVolumeTexture.Streaming.RequestMipBias 기본값이다.
inline constexpr float DefaultRequestMipBias = 1.0f;

extern CVar<float> RequestMipBiasVar;

} // namespace rocks::sparse_volume_streaming_settings
