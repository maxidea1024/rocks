#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// temporal super resolution의 그림 self-test다(Docs/Design/Renderer 54.2절 11항 — Sandbox
// --renderer-self-test). 식으로 정한 장면을 jitter마다 표본해 색·깊이·velocity를 올리고
// render::SuperResolutionUpscaler를 프레임마다 돌린 뒤 readback을 본다. CPU 이식과 대조하지 않고
// 결과의 성질을 잰다(부호화·kernel 식은 probe SuperResolution.*가 본다).
// - 정지: 비율 50%·67%·100%·이력 200%에서 초표본 기준과의 PSNR과 내장 TAA와의 비교.
// - 카메라 이동, 움직이는 물체의 잔상과 새로 드러난 화소(원근·직교).
// - 가는 격자의 깜박임, 비율 바뀜, cut 뒤 첫 프레임, 알파 전파.
// 장치가 super resolution을 받지 못하면(OpenGL ES) 건너뛴다. 활성 엔진 셰이더 집합
// (shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunTemporalSuperResolutionChecks(const char* name, rocks::graphics::Device& device,
                                               rocks::Allocator& allocator) noexcept;

} // namespace sandbox
