// 원본 텍스처의 mip을 상주한 장치 텍스처의 mip으로 바꾸는
// 식이다(Docs/Design/TextureStreaming 5.8.1절). 스트리밍은 텍스처를 큰 mip 없이 올리므로, 장치의
// mip 0이 원본의 mip 0이 아닐 수 있다.
//
// HLSL(Material/MaterialTexture.rsh)이 쓰고, C++ 시험이 같은 식을 CPU에서 확인한다. C++에서는
// rocks::shader::hlsl 이름공간에 있다.
//
// 사용 예(원본 1024 × 16, 장치 256 × 4이면 원본의 mip 3은 장치의 mip 1이다):
//   const float mip = TextureResidentMip2D(1024.0, 16.0, 256u, 4u, 3.0);
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)

#define ROCKS_TEXTURE_RESIDENT_FUNCTION
#define ROCKS_TEXTURE_RESIDENT_HIGHEST_BIT(value) firstbithigh(value)
#define ROCKS_TEXTURE_RESIDENT_LARGER(left, right) max(left, right)

#else

#include <Base/Types.h>
#include <Platform/PlatformMath.h>

#define ROCKS_TEXTURE_RESIDENT_FUNCTION constexpr
#define ROCKS_TEXTURE_RESIDENT_HIGHEST_BIT(value)                                                  \
    (31u - rocks::platform::PlatformMath::CountLeadingZeros32(value))
#define ROCKS_TEXTURE_RESIDENT_LARGER(left, right) ((left) > (right) ? (left) : (right))

namespace rocks::shader::hlsl {

using uint = rocks::uint32;

#endif

// 원본의 mip 0에서 장치의 mip 0까지의 단계 수다. 둘 다 가장 긴 변이다. mip의 변은 내림이라 정수
// 몫의 최상위 bit가 늘 정확하다(실수 log2를 반올림하면 3 → 1에서 틀린다). 텍스처가 없어 크기가
// 0이거나 장치가 원본보다 크면 0이다.
ROCKS_TEXTURE_RESIDENT_FUNCTION uint TextureResidentBaseMip(float sourceSize, uint deviceSize) {
    const uint quotient = uint(sourceSize) / (deviceSize == 0u ? 1u : deviceSize);
    return ROCKS_TEXTURE_RESIDENT_HIGHEST_BIT(quotient == 0u ? 1u : quotient);
}

// 원본의 mip을 장치의 mip으로 바꾼다. 상주하지 않은 큰 mip은 장치의 mip 0이다. 크기는 가장 긴
// 변이다: 짧은 변은 먼저 1 texel에 닿아 그 뒤의 단계를 알려 주지 못한다.
ROCKS_TEXTURE_RESIDENT_FUNCTION float TextureResidentMip(float sourceSize, uint deviceSize,
                                                         float mip) {
    const float resident = mip - float(TextureResidentBaseMip(sourceSize, deviceSize));
    return resident > 0.0f ? resident : 0.0f;
}

// 2D와 2D 배열이다. 배열의 slice 수는 mip이 올라가도 줄지 않으므로 받지 않는다.
ROCKS_TEXTURE_RESIDENT_FUNCTION float TextureResidentMip2D(float sourceWidth, float sourceHeight,
                                                           uint deviceWidth, uint deviceHeight,
                                                           float mip) {
    return TextureResidentMip(ROCKS_TEXTURE_RESIDENT_LARGER(sourceWidth, sourceHeight),
                              ROCKS_TEXTURE_RESIDENT_LARGER(deviceWidth, deviceHeight), mip);
}

// 3D다. 깊이도 mip마다 줄어든다.
ROCKS_TEXTURE_RESIDENT_FUNCTION float TextureResidentMip3D(float sourceWidth, float sourceHeight,
                                                           float sourceDepth, uint deviceWidth,
                                                           uint deviceHeight, uint deviceDepth,
                                                           float mip) {
    const float source = ROCKS_TEXTURE_RESIDENT_LARGER(sourceWidth, sourceHeight);
    const uint device = ROCKS_TEXTURE_RESIDENT_LARGER(deviceWidth, deviceHeight);
    return TextureResidentMip(ROCKS_TEXTURE_RESIDENT_LARGER(source, sourceDepth),
                              ROCKS_TEXTURE_RESIDENT_LARGER(device, deviceDepth), mip);
}

#if !defined(ROCKS_SHADER_MODEL_MAJOR)

} // namespace rocks::shader::hlsl

#endif

#undef ROCKS_TEXTURE_RESIDENT_FUNCTION
#undef ROCKS_TEXTURE_RESIDENT_LARGER
#undef ROCKS_TEXTURE_RESIDENT_HIGHEST_BIT
