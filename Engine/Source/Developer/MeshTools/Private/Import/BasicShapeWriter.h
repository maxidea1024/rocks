#pragma once

#include <Core/Containers/HashSet.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <MeshSource/MeshSource.h>

namespace rocks {

// 둘레 각 index의 (cos, sin)이다(조각 수 sides — index = sides는 0과 같은 자리).
Vec2 ShapeRingDirection(uint32 index, uint32 sides) noexcept;

// UV는 면을 바깥에서 Z 위로 볼 때 오른쪽이 +u, 아래가 +v다(UE 화면 UV — 그림이 뒤집히지 않는다).
// 바깥에서 볼 때 오른쪽은 각이 줄어드는 쪽이라 둘레 u는 1 − 각 ÷ 2π다(이음매 끝 index = sides가 0).
float ShapeRingU(uint32 index, uint32 sides) noexcept;

// 기본 도형의 메시를 짓는 도우미다(Docs/Design/RocksStrata 36.3절 24 STD228): 법선·UV 속성과
// 머티리얼 슬롯 하나를 만들고, 다각형을 바깥 앞면으로 더하며 변은 한 번만 만든다.
//
// 사용 예:
//   BasicShapeWriter writer(mesh);
//   if (auto begun = writer.Begin(); !begun) { return begun; }
//   auto vertex = writer.Vertex(Vec3(0.0f, 0.0f, 50.0f));
class BasicShapeWriter {
public:
    // 코너 하나의 재료다.
    struct Corner {
        uint32 vertex = 0;
        Vec3 normal{};
        Vec2 uv{};
    };

    explicit BasicShapeWriter(MeshSource& mesh) noexcept;

    // 속성과 다각형 묶음을 만든다(처음 한 번). 오류: 할당 실패.
    Result<void> Begin() noexcept;
    Result<uint32> Vertex(const Vec3& position) noexcept;
    // 다각형 하나를 더한다. outward는 바깥 방향이다 — 첫 세 코너의 감김이 바깥에서 앞면이 아니면
    // (RenderBase 11.3절: cross(b − a, c − a)·n < 0이 앞면) 둘레를 거꾸로 돈다. 오류: 코너 수가
    // 3–BasicShapeSides 밖이면 InvalidArgument, 할당 실패.
    Result<void> Polygon(Span<const Corner> corners, const Vec3& outward) noexcept;

private:
    Result<void> Edge(uint32 a, uint32 b) noexcept;

    MeshSource& mesh_;
    HashSet<uint64> edges_;
    uint32 normal_ = MeshNoAttribute;
    uint32 uv_ = MeshNoAttribute;
};

} // namespace rocks
