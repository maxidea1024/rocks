#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>

namespace sandbox {

// Polyte 시험이 쓰는 반지름 100 cm 구다. 정점 값은 모두 자리의 매끄러운 함수다.
struct PolyteTestShape {
    explicit PolyteTestShape(rocks::Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), tangents(allocator), binormalSigns(allocator),
          texCoords(allocator), colors(allocator), indices(allocator), sections(allocator) {
    }

    // 위도 rings칸, 경도 slices칸이다. 섹션 0은 위 반구, 1은 아래 반구다. 거짓이면 할당 실패다.
    bool MakeSphere(rocks::uint32 rings, rocks::uint32 slices) noexcept;

    rocks::uint32 VertexCount() const noexcept {
        return static_cast<rocks::uint32>(positions.Size());
    }

    // tangent는 UV 0의 x가 느는 쪽이고, 쌍법선은 y가 느는 쪽의 반대다(부호 −1).
    rocks::Array<rocks::Vec3> positions;
    rocks::Array<rocks::Vec3> normals;
    rocks::Array<rocks::Vec3> tangents;
    rocks::Array<float> binormalSigns;
    // 채널 c의 정점 v는 texCoords[c × 정점 수 + v]다.
    static constexpr rocks::uint32 TexCoordChannels = 2;
    rocks::Array<rocks::Vec2> texCoords;
    // 8 bit로 정확한 값이다.
    rocks::Array<rocks::Vec4> colors;
    rocks::Array<rocks::uint32> indices;
    // 삼각형마다의 섹션이다. 섹션 순서로 놓여 있다.
    static constexpr rocks::uint32 SectionCount = 2;
    rocks::Array<rocks::uint16> sections;
};

} // namespace sandbox
