#pragma once

#include <Texture/TextureBlockDecode.h>

namespace sandbox {

using namespace rocks;

// 색 블록(BC1·BC3)의 끝점 사이 색을 푸는 식이다. D3D 명세는 사이 색에 구현 오차를 허용하고, NVIDIA
// GPU는 다른 정수식을 쓴다(초록이 끝점 차이의 2%쯤 다르다 — Troubleshooting 7.116).
enum class ColorBlockRule : uint8 {
    Direct3D,
    Nvidia,
    Count
};

// block을 NVIDIA GPU가 푸는 색으로 푼다. 색 블록이 없는 형식은 DecodeTextureBlock과 같다. 화면을
// CPU 기준과 견주는 시험이 쓴다: 한 그림이 두 식 가운데 하나와 모두 맞으면 바르게 그린 것이다.
//
// 예:
//   uint8 texels[TextureBlockRgbaBytes];
//   DecodeTextureBlockNvidia(TextureBlockFormat::Bc3, block, texels);
//
// block은 TextureBlockBytes(format) byte 이상이어야 한다.
void DecodeTextureBlockNvidia(TextureBlockFormat format, const uint8* block,
                              uint8 (&texels)[TextureBlockRgbaBytes]) noexcept;

} // namespace sandbox
