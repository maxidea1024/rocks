#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostSettings.h>

// SMAA 1x의 품질 값과 넓이 테이블이다(Docs/Design/Renderer 53.8절 FU8, UE r.SMAA.*). pass는
// Renderer/PostSmaaGpu.h가 넣는다.
//
// 사용 예:
//   const render::SmaaPreset preset = render::MakeSmaaPreset(settings.smaa.quality);
//   uint8 texels[render::SmaaAreaBytes];
//   render::BuildSmaaAreaTexels(Span<uint8>(texels, sizeof(texels)));
namespace rocks::render {

struct SmaaPreset {
    // 이웃과의 차가 이 값 이상이면 가장자리다.
    float threshold = 0.0f;
    // 선의 끝을 찾는 걸음 수다. 직선은 한 걸음에 두 texel, 대각선은 한 texel을 간다.
    int32 searchSteps = 0;
    // 0이면 대각선 무늬를 찾지 않는다.
    int32 diagonalSteps = 0;
    // 모서리에서 섞는 양을 이 비율까지 줄인다. 1이면 줄이지 않는다.
    float cornerRounding = 1.0f;
};

// quality는 [0, LastSmaaQuality]로 자른다.
ROCKS_RENDERER_API SmaaPreset MakeSmaaPreset(uint32 quality) noexcept;

// 넓이 테이블의 크기다. texel은 (한쪽, 반대쪽) 화소가 덮이는 넓이 두 byte다. 왼쪽 절반은 직선
// 무늬 16 × 16 texel 칸, 오른쪽 절반은 대각선 무늬 20 × 20 texel 칸이다.
inline constexpr int32 SmaaAreaWidth = 160;
inline constexpr int32 SmaaAreaHeight = 80;
inline constexpr usize SmaaAreaBytes = static_cast<usize>(SmaaAreaWidth) * SmaaAreaHeight * 2;

// 원본 SMAA AreaTex의 표본 어긋남 0 부분과 byte까지 같은 테이블을 out에 쓴다. 대각선 칸을 30 ×
// 30 표본으로 세므로 싸지 않다. 한 번 만들어 다시 쓴다. out이 SmaaAreaBytes보다 작으면
// 거짓이고 아무것도 쓰지 않는다.
ROCKS_RENDERER_API bool BuildSmaaAreaTexels(Span<uint8> out) noexcept;

} // namespace rocks::render
