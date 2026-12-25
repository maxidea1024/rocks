#pragma once

#include <Base/Types.h>

// cluster 정점이 가진 속성과 그 자리다(Docs/Design/Polyte 2.2절). 속성은 정점마다 이어진 float
// 배열이고 차례는 법선, tangent, 색, UV다.
namespace rocks {

// UV 채널 수의 상한이다.
inline constexpr uint32 PolyteMaxTexCoords = 8;

struct PolyteVertexFormat {
    static constexpr uint32 NormalAt = 0;
    static constexpr uint32 NormalValues = 3;
    static constexpr uint32 TangentAt = NormalAt + NormalValues;
    // tangent 셋과 쌍법선 부호 하나다.
    static constexpr uint32 TangentValues = 4;
    static constexpr uint32 ColorValues = 4;
    static constexpr uint32 UvValues = 2;

    // tangent를 정점에 두는지다. 거짓이면 셰이딩이 UV 기울기로 만든다.
    bool tangents = false;
    bool colors = false;
    uint32 texCoordChannels = 0;

    constexpr uint32 ColorAt() const noexcept {
        return tangents ? TangentAt + TangentValues : TangentAt;
    }

    constexpr uint32 UvAt(uint32 channel) const noexcept {
        return ColorAt() + (colors ? ColorValues : 0) + channel * UvValues;
    }

    // 정점 하나의 float 수다.
    constexpr uint32 AttributeCount() const noexcept {
        return UvAt(texCoordChannels);
    }

    constexpr bool operator==(const PolyteVertexFormat& other) const noexcept = default;
};

} // namespace rocks
