#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Terrain/Query/TerrainHeightQueryComponent.h>
#include <Terrain/Query/TerrainQueryLocation.h>
#include <Terrain/Query/TerrainRayHit.h>
#include <Terrain/Query/TerrainRayHoles.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainComponentGrid.h>

namespace rocks {

// World 없는 지형 높이 질의다(Docs/Design/Terrain 4.4절 TN1f 세부). TerrainInfo(TN2)가 component
// 높이 배열과 transform을 넣어 부르고, 에디터 붓 trace(7.4절)가 RayCast를 쓴다.
//
// 좌표는 지형 로컬 공간이다: x·y는 지형 정점 좌표(quad 단위, Actor transform 전), z는 로컬 높이
// (cm, Actor scale 전 — TerrainHeightCodec::ToLocalHeight). world 변환은 부르는 쪽이 한다.
//
// - 점 (x, y)의 component는 칸 키 (floor(x / CSQ), floor(y / CSQ))가 먼저이고, 그 칸이 비었을 때
//   점이 칸의 왼쪽 열·위쪽 행 선 위면 그 선을 가진 왼쪽·위·왼쪽 위 component다(지형 오른쪽·아래
//   끝 선도 답한다 — UE GetHeightAtLocation은 비운다).
// - 보간은 UE Chaos heightfield와 같은 삼각형(대각선 (x, y)–(x + 1, y + 1))이다.
//
// 사용 예:
//   const TerrainHeightQueryComponent components[] = {{IntVec2(0, 0), heights.View(), {}}};
//   auto query = TerrainHeightQuery::Create(63, components);
//   const Optional<double> z = query.Value().SampleHeightAt(10.25, 3.5);   // 로컬 cm
//   auto hit = query.Value().RayCast(Vec3d(10, 10, 500), Vec3d(0, 0, -1), 1000.0,
//                                    Vec3d(100, 100, 100));
//
// 수명: component 배열은 이 객체가 사는 동안 빌린다. 높이가 바뀌면 RefreshBounds로 그 component의
// 높이 범위를 다시 구한다(안 하면 RayCast가 범위 밖으로 올라간 부분을 놓칠 수 있다). component가
// 더해지거나 빠지면 다시 만든다. 이동만 되고 복사는 안 된다. 질의는 const라 높이를 바꾸지 않는
// 동안 여러 스레드에서 부를 수 있다.
class ROCKS_TERRAIN_API TerrainHeightQuery {
public:
    TerrainHeightQuery(TerrainHeightQuery&&) noexcept = default;
    TerrainHeightQuery& operator=(TerrainHeightQuery&&) noexcept = default;
    TerrainHeightQuery(const TerrainHeightQuery&) = delete;
    TerrainHeightQuery& operator=(const TerrainHeightQuery&) = delete;

    // 질의를 만들고 component·4×4 칸 블록의 높이 범위를 구한다. 실패(InvalidArgument): 허용 밖
    // componentSizeQuads, heights 길이가 (CSQ + 1)²이 아님, holes 길이가 0도 CSQ²도 아님,
    // sectionBase가 CSQ 배수가 아님·sectionBase + CSQ가 int32를 넘침·같은 sectionBase 두 번.
    // 할당 실패는 OutOfMemory.
    static Result<TerrainHeightQuery>
    Create(int32 componentSizeQuads, Span<const TerrainHeightQueryComponent> components) noexcept;

    // component 하나의 높이 범위를 다시 구한다(높이를 바꾼 뒤). componentIndex는 입력 번호이며
    // 범위 밖이면 계약 위반(assert)이다.
    void RefreshBounds(int32 componentIndex) noexcept;

    // 점 (x, y)를 가진 component와 그 안 칸·분수다(위 component 찾기 규칙 — 질의 함수들과 같다).
    // 지형 밖이면 비움. x·y가 유한하지 않으면 계약 위반(assert)이다.
    Optional<TerrainQueryLocation> Locate(double x, double y) const noexcept;

    // 정수 정점의 로컬 높이(cm)다. 그 정점을 가진 component가 없으면 비움.
    Optional<float> SampleHeight(int32 vertexX, int32 vertexY) const noexcept;

    // 칸 삼각형 보간 로컬 높이(cm)다(UE Chaos GetHeightAt). 구멍 칸도 값을 준다. 지형 밖이면 비움.
    // x·y가 유한하지 않으면 계약 위반(assert)이다.
    Optional<double> SampleHeightAt(double x, double y) const noexcept;

    // 같은 삼각형의 단위 법선이다(점을 scale로 늘린 공간 — UE Chaos GetNormalAt). scale은 Actor
    // scale이며 성분이 0이거나 유한하지 않으면 계약 위반(assert)이다. 지형 밖이면 비움.
    Optional<Vec3d> SampleNormalAt(double x, double y, const Vec3d& scale) const noexcept;

    // 로컬 공간 ray origin + t · direction(t ∈ [0, maxDistance])과 가장 가까운 삼각형의 교차다.
    // 양면이고 구멍 칸은 holes대로 지나가거나 막힌다. 시험은 UE Chaos처럼 scale을 적용한 공간에서
    // 한다(법선도 그 공간). maxDistance는 +Inf일 수 있다. 계약 위반(assert): direction이 0이거나
    // 유한하지 않음, origin이 유한하지 않음, maxDistance가 음수·NaN, scale 성분이 0이거나 유한하지
    // 않음. 맞지 않으면 비움.
    Optional<TerrainRayHit>
    RayCast(const Vec3d& origin, const Vec3d& direction, double maxDistance, const Vec3d& scale,
            TerrainRayHoles holes = TerrainRayHoles::PassThrough) const noexcept;

private:
    // 높이 범위 블록 한 변의 칸 수다(7.4절 거르기 계층).
    static constexpr int32 BlockQuads = 4;

    TerrainHeightQuery() noexcept = default;

    // component 칸 (quadX, quadY)의 네 점 P0 = (x, y)·P1 = (x + 1, y)·P2 = (x, y + 1)·
    // P3 = (x + 1, y + 1)을 scale을 적용해 만든다(x·y는 지형 정점 좌표).
    void CellPoints(int32 component, int32 quadX, int32 quadY, const Vec3d& scale,
                    Vec3d points[4]) const noexcept;
    double VertexHeight(int32 component, int32 vertexX, int32 vertexY) const noexcept;
    bool IsHole(int32 component, int32 quadX, int32 quadY) const noexcept;

    int32 componentSizeQuads_ = 0;
    int32 blocksPerSide_ = 0;
    Array<TerrainHeightQueryComponent> components_{TerrainAllocator()};
    TerrainComponentGrid grid_;
    // component마다 최소·최대 16 bit 높이와, 4×4 칸 블록마다(component × blocksPerSide²) 같은 값.
    Array<uint16> componentMin_{TerrainAllocator()};
    Array<uint16> componentMax_{TerrainAllocator()};
    Array<uint16> blockMin_{TerrainAllocator()};
    Array<uint16> blockMax_{TerrainAllocator()};
};

} // namespace rocks
