#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>

namespace sandbox {

// Polyte 시험이 쓰는 반지름 100 cm 구나, 같은 크기 안의 잎 다발이다. 구의 정점 값은 모두 자리의
// 매끄러운 함수다.
struct PolyteTestShape {
    explicit PolyteTestShape(rocks::Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), tangents(allocator), binormalSigns(allocator),
          texCoords(allocator), colors(allocator), heights(allocator), bones(allocator),
          boneWeights(allocator), indices(allocator), sections(allocator) {
    }

    // 위도 rings칸, 경도 slices칸이다. 섹션 0은 위 반구, 1은 아래 반구다. 거짓이면 할당 실패다.
    bool MakeSphere(rocks::uint32 rings, rocks::uint32 slices) noexcept;

    // 반지름 100 cm 공 안에 흩어진, 한 변이 size cm인 사각형 count개다. 이어지지 않은 면이라
    // 삼각형으로는 잘 줄지 않는다(10.1절). 앞쪽 절반이 섹션 0, 나머지가 1이다. 같은 인자는 늘 같은
    // 모양이다. 거짓이면 할당 실패다.
    bool MakeLeaves(rocks::uint32 count, float size) noexcept;

    // leaves의 삼각형마다 뒤에서 보이는 삼각형을 더한 모양이다. 법선은 저마다의 앞쪽이다. 본의
    // 영향도 담는다. 거짓이면 할당 실패다.
    bool MakeTwoSided(const PolyteTestShape& leaves) noexcept;

    // 가운데를 두고 크기만 factor배로 바꾼다.
    void Shrink(float factor) noexcept;

    // 채널 0의 UV에 scale을 곱한다. DisplacementHeight의 물결이 그만큼 길어진다.
    void ScaleFirstTexCoords(const rocks::Vec2& scale) noexcept;

    // 만든 구나 잎 다발에 z축을 따라 선 본 BoneCount개의 영향을 담는다. 가중치는 heights의
    // 매끄러운 함수고, 보통 메시와 Polyte가 같은 값을 읽도록 정점마다 합이 꼭 255인 8 bit 정수다.
    // 거짓이면 할당 실패다.
    bool AddBones() noexcept;

    // coarse의 삼각형마다 변을 parts토막 내고, 섹션 0의 정점을 변위
    // 식(Docs/Design/Polyte 9.2절)대로 민다: 세 꼭짓점의 위치와 법선을 섞은 자리에서, 섞은
    // 법선(길이 1로 고치지 않음)을 따라 DisplacementOf만큼 간다. 다른 정점 값은 섞기만 한다. 본의
    // 영향은 담지 않는다. 변위 머티리얼로 그린 coarse가 이 메시를 보통 머티리얼로 그린 것과 같아야
    // 한다. 거짓이면 할당 실패다.
    bool MakeDisplaced(const PolyteTestShape& coarse, rocks::uint32 parts) noexcept;

    // 섹션마다 UV 채널 render::RenderMeshPolyteUvChannels개의 밀도(UV 1이 덮는 cm)를 잰다. 없는
    // 채널은 0(모름)이다. 거짓이면 할당 실패다.
    bool MeasureUvDensities(rocks::Array<float>& densities) const noexcept;

    // M_PolyteDisplaced와 M_PolyteDisplacedTexture의 Displacement 값, 크기(cm), 밀지 않는 높이다.
    // 극, 적도, UV의 이음매에서는 밀지 않는다.
    static float DisplacementHeight(const rocks::Vec2& uv) noexcept;
    static constexpr float DisplacementMagnitude = 20.0f;
    static constexpr float DisplacementCenter = 0.5f;
    // 가장 멀리 미는 거리(cm)다.
    static constexpr double DisplacementReach = 10.0;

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
    // 본의 가중치를 정하는 높이(-1–1)다. 잎은 네 정점이 가운데의 높이를 함께 써서 휘지 않고 한
    // 변환으로 움직인다. MakeDisplaced는 담지 않는다.
    rocks::Array<float> heights;
    // AddBones를 부른 모양에만 있다. 정점 v의 영향 k는 [v × InfluencesPerVertex + k]다.
    static constexpr rocks::uint32 BoneCount = 8;
    static constexpr rocks::uint32 InfluencesPerVertex = 4;
    rocks::Array<rocks::uint16> bones;
    rocks::Array<rocks::uint16> boneWeights;
    rocks::Array<rocks::uint32> indices;
    // 삼각형마다의 섹션이다. 섹션 순서로 놓여 있다.
    static constexpr rocks::uint32 SectionCount = 2;
    rocks::Array<rocks::uint16> sections;
};

} // namespace sandbox
