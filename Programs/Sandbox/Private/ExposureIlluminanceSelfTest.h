#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// illuminance 노출 self-test(Docs/Design/Renderer 51.4.6절 PP1f4, Sandbox --renderer-self-test)다.
// 렌더러 없이 그래프에 세 pass(emissive 휘도, Deferred 계산, Forward+ 휘도)를 넣고 결과를
// readback해 CPU 참조(Renderer/ExposureIlluminance.h)와 대조한다. 입력은 알려진 장면 색(preExposure
// 2), GBuffer(하늘·Unlit·DefaultLit·검은 확산·Subsurface·TwoSidedFoliage·Cloth·Eye·
// SubsurfaceProfile·ClearCoat), PreintegratedGF 상수, 축마다 선형인 반투명 조명 볼륨 넷이다. 판은
// 재구성 켬·끔(볼륨 표본), 축소 배율 1·2(view 사각형 min (1, 1)), 산란 켬 view다. histogram이 이
// 텍스처를 세는 것은 PostChainSelfTest, 렌더러 연결은 MaterialSceneSelfTest 장면 IL이 본다. 활성
// 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunExposureIlluminanceChecks(const char* name, rocks::graphics::Device& device,
                                           rocks::Allocator& allocator) noexcept;

} // namespace sandbox
