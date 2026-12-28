#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 광선 추적 장면 GPU self-test(Docs/Design/RayScene 6장, Sandbox --renderer-self-test)다. 메시 셋을
// 여러 변환과 머티리얼로 놓고 광선을 쏜 결과(거리, GPU Scene 행, 삼각형, 구획, 무게, 법선,
// 앞뒷면)를 CPU가 다시 계산한 값(RaySceneReference)과 견준다.
// - 한 프레임의 빌드 상한, 거울상과 크기가 다른 변환, 이동, 추가와 삭제, 머티리얼 바꾸기, 끄고
// 켜기를
//   차례로 한다.
// - 화면 시각화의 법선을 픽셀마다 견준다.
// 장치에 ray query가 없으면 광선 추적 장면이 만들어지지 않는지만 본다. 실패 수를 돌려준다.
rocks::uint32 RunRaySceneChecks(const char* name, rocks::graphics::Device& device,
                                rocks::Allocator& allocator) noexcept;

} // namespace sandbox
