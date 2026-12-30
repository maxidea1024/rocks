#pragma once

#include <Base/Types.h>

namespace sandbox {

// 텍스처 스트리밍의 화면 시험이다(Docs/Design/TextureStreaming 5.9.2절). 시험 장면을 자식 엔진으로
// 여러 설정에서 그려, 스트리밍하지 않는 짝 텍스처로 그린 같은 장면과 그림을 견주고 텍스처마다의 mip
// 수를 본다. D3D12, Vulkan, D3D11에서 돈다. mip이 바뀌는 동안의 모든 프레임도 본다.
//
// 통과 0, 실패 1이다. TestContent 쿠킹이 없으면 NOT RUN(2)이다. 결과는 stdout에 쓴다. 창을 띄우는
// 다른 화면 시험과 같은 스레드에서 부른다.
rocks::uint32 CheckTextureStreamingScreen() noexcept;

} // namespace sandbox
