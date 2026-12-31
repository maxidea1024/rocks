#pragma once

#include "MaterialSceneInstanceGroups.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/SceneChangeList.h>

// 장면 SM(스플라인 메시 — Docs/Design/Renderer 56.11절 시험 9)이다. 같은 조각들을 정점 셰이더가 휜
// 그림과, CPU 식(SplineMeshCurve)으로 휘어 구운 정적 메시의 그림을 프레임마다 대조한다: 화면, 깊이,
// velocity, 그림자 atlas. view, 조명, 벽, 읽은 값은 장면 IG와 같다.
//
// 조각은 진행 축 셋, roll과 배율, offset, 거울상 단면, 뒤집힌 메시 구간, 뒤집힌 컴포넌트, 메시의
// 일부만 곡선에 놓는 구간을 하나씩 본다. 머티리얼은 조명, 마스크, 정점 변위 셋이다.
//
// 프레임: (1) 추가, (2) 변경 없음, (3) 몇 조각의 곡선을 평행 이동, (4) 몇 조각의 곡선을 다른
// 모양으로 바꿈, (5) 한 조각의 컴포넌트와 카메라를 이동. 프레임 3의 평행 이동은 정적 메시의
// 변환으로도 나타낼 수 있어 휘는 움직임의 velocity까지 대조한다. 프레임 4는 구운 메시를 새로
// 추가하므로 velocity는 대조하지 않는다.
//
// Deferred는 휘지 않은 메시에 Polyte를 붙인 run도 그린다. 가장 자세한 cluster가 원래 삼각형이라
// 구운 그림과 같아야 한다. 덜 자세한 cluster로 한 번 더 그려, 휜 LOD 구와 오차로 고른 cluster가
// 틈 없이 같은 자리를 덮는지 본다.
namespace sandbox {

inline constexpr rocks::uint32 SplineMeshSceneFrames = 5;
inline constexpr rocks::uint32 SplineMeshScenePieces = 7;
// 휘지 않은 메시(진행 축마다 하나)다. 메시 번호의 앞이다.
inline constexpr rocks::uint32 SplineMeshSceneSourceMeshes = 3;
// 휘지 않은 메시와, 조각마다 구운 메시 둘(처음 모양과 프레임 4의 모양)이다.
inline constexpr rocks::uint32 SplineMeshSceneMeshCount =
    SplineMeshSceneSourceMeshes + SplineMeshScenePieces * 2;
inline constexpr rocks::render::RenderSceneId SplineMeshSceneId{77, 1, 0};
// 덜 자세한 run이 고르는 cluster의 모서리 길이(픽셀)다.
inline constexpr float SplineMeshSceneCoarseEdge = 4.0f;
// 휘지 않은 메시의 PolyteDagInput::maxEdgeLengthFactor다. 접은 모서리 길이의 1/16을 오차로 치므로,
// 가장 자세한 run은 접지 않은 cluster를, 덜 자세한 run은 접은 cluster를 고른다.
inline constexpr float SplineMeshSceneEdgeFactor = 16.0f;

// 장면을 그리는 방법이다.
enum class SplineMeshSceneMode : rocks::uint8 {
    // 휘어 구운 정적 메시다(기준 그림).
    Baked,
    // 정점 셰이더가 휜다.
    Bent,
    // Polyte의 래스터와 셰이딩이 휜다.
    BentPolyte
};

struct SplineMeshSceneMaterials {
    rocks::render::RenderMaterialId lit;
    rocks::render::RenderMaterialId masked;
    rocks::render::RenderMaterialId offset;
};

// 메시 정점 하나다. 구운 법선이 휜 법선과 같도록 기저가 16 bit다.
struct SplineMeshSceneVertex {
    float position[3];
    float uv[2];
    // w는 1이다.
    rocks::int16 tangent[4];
    // w는 쌍법선의 부호다.
    rocks::int16 normal[4];
};

static_assert(sizeof(SplineMeshSceneVertex) == 36);

struct SplineMeshSceneGeometry {
    explicit SplineMeshSceneGeometry(rocks::Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator) {
    }

    rocks::Array<SplineMeshSceneVertex> vertices;
    rocks::Array<rocks::uint16> indices;
    rocks::render::RenderLocalBounds bounds;
};

// 메시 mesh(SplineMeshSceneMeshCount 미만)를 만든다. frontSign은 앞면의 부호다(삼각형의 기하 법선에
// 곱하면 바깥을 향한다). 실패: 할당하지 못함.
bool MakeSplineMeshSceneMesh(rocks::uint32 mesh, double frontSign,
                             SplineMeshSceneGeometry& out) noexcept;

// 장면 SM의 첫 조각(메시 0을 휜 S자 관)을 location에 놓은 물체다. 그림자가 두껍게 단면을 키웠다.
// mesh, sectionMaterials, flags는 부르는 쪽이 채운다.
rocks::render::RenderInstanceDesc SplineMeshSceneTube(const rocks::Vec3d& location) noexcept;

// 한 프레임의 변경이다. 배열을 갖고 있으므로 렌더러가 packet을 적용할 때까지 살아 있어야 한다.
// meshes는 MakeSplineMeshSceneMesh의 번호 순이다.
class SplineMeshSceneChanges {
public:
    explicit SplineMeshSceneChanges(rocks::Allocator& allocator) noexcept;

    bool Build(SplineMeshSceneMode mode, rocks::uint32 step,
               const SplineMeshSceneMaterials& materials,
               rocks::Span<const rocks::render::RenderMeshId> meshes,
               rocks::render::RenderMeshId plane) noexcept;

    // 인스턴스 배열만 채운다. 나머지 칸은 건드리지 않는다.
    void AppendTo(rocks::render::SceneChangeList& changes) const noexcept;

private:
    bool AddPiece(SplineMeshSceneMode mode, rocks::uint32 piece, rocks::uint32 step,
                  const SplineMeshSceneMaterials& materials,
                  rocks::Span<const rocks::render::RenderMeshId> meshes) noexcept;
    bool ChangePiece(SplineMeshSceneMode mode, rocks::uint32 piece, rocks::uint32 step,
                     const SplineMeshSceneMaterials& materials,
                     rocks::Span<const rocks::render::RenderMeshId> meshes) noexcept;

    rocks::Array<rocks::render::RenderInstanceId> removes_;
    rocks::Array<rocks::render::RenderInstanceAdd> adds_;
    rocks::Array<rocks::render::RenderInstanceTransform> transforms_;
    rocks::Array<rocks::render::RenderSplineMeshUpdate> updates_;
};

// 휜 run(mode는 Bent나 BentPolyte)을 구운 run과 대조하고, 조각이 보이는지와 곡선이 바뀐 프레임이
// velocity를 썼는지 본다.
void CheckSplineMeshScene(const InstanceGroupSceneReadback& baked,
                          const InstanceGroupSceneReadback& bent, SplineMeshSceneMode mode,
                          InstanceGroupSceneCheck check) noexcept;

// 가장 자세한 cluster로 그린 run과 덜 자세한 cluster로 그린 run이 같은 픽셀을 덮는지 본다. 물체의
// 경계는 오차만큼 다를 수 있다.
void CheckSplineMeshSceneLods(const InstanceGroupSceneReadback& finest,
                              const InstanceGroupSceneReadback& coarse,
                              InstanceGroupSceneCheck check) noexcept;

} // namespace sandbox
