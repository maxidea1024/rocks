#pragma once

#include <Base/Types.h>

// cluster 정점이 가진 속성과 그 자리다(Docs/Design/Polyte 2.2절). 속성은 정점마다 이어진 float
// 배열이고 차례는 법선, tangent, 색, UV, 본의 영향(8.2절)이다.
namespace rocks {

// UV 채널 수의 상한이다.
inline constexpr uint32 PolyteMaxTexCoords = 8;
// 정점 하나에 영향을 주는 본의 수의 상한이다.
inline constexpr uint32 PolyteMaxInfluences = 8;
// 메시 하나의 본 수의 상한이다(본 번호는 uint16이다).
inline constexpr uint32 PolyteMaxBones = 65536;

struct PolyteVertexFormat {
    static constexpr uint32 NormalAt = 0;
    static constexpr uint32 NormalValues = 3;
    static constexpr uint32 TangentAt = NormalAt + NormalValues;
    // tangent 셋과 쌍법선 부호 하나다.
    static constexpr uint32 TangentValues = 4;
    static constexpr uint32 ColorValues = 4;
    static constexpr uint32 UvValues = 2;
    // 본 번호와 가중치다(정수 값).
    static constexpr uint32 InfluenceValues = 2;

    // tangent를 정점에 두는지다. 거짓이면 셰이딩이 UV 기울기로 만든다.
    bool tangents = false;
    bool colors = false;
    uint32 texCoordChannels = 0;
    // 정점마다의 영향 칸 수다. 0이면 본이 움직이지 않는 메시다.
    uint32 influences = 0;

    constexpr uint32 ColorAt() const noexcept {
        return tangents ? TangentAt + TangentValues : TangentAt;
    }

    constexpr uint32 UvAt(uint32 channel) const noexcept {
        return ColorAt() + (colors ? ColorValues : 0) + channel * UvValues;
    }

    // 축소가 비용으로 보고 섞는 값의 수다. 영향은 들지 않는다.
    constexpr uint32 AttributeCount() const noexcept {
        return UvAt(texCoordChannels);
    }

    constexpr uint32 InfluenceAt(uint32 influence) const noexcept {
        return AttributeCount() + influence * InfluenceValues;
    }

    // 정점 하나의 float 수다.
    constexpr uint32 Stride() const noexcept {
        return InfluenceAt(influences);
    }

    constexpr bool operator==(const PolyteVertexFormat& other) const noexcept = default;
};

} // namespace rocks
