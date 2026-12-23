#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderMeshParticleBatch.h>
#include <RenderData/RenderParticles.h>
#include <RenderData/RenderRibbonBatch.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <stdio.h>

// 입자 장면(PT sprite, PB ribbon, PX mesh — Docs/Design/Renderer 53.13절)이 함께 쓰는 화면
// 배치·입력 프레임·판정이다. 원점 카메라가 +X를 보고(수평 화각 90°), 화면을 32화소 칸 8 × 4로 나눠
// 칸마다 한 가지를 CPU 식과 대조한다. 첫 프레임은 마스크 입자가 그림자를 드리우지 않고 둘째
// 프레임은 드리운다.
namespace sandbox {

inline constexpr rocks::IntVec2 ParticleSceneSize(256, 128);
inline constexpr rocks::uint32 ParticleSceneFrames = 2;

// 장면에 있는 메시다. 둘 다 한 변 100 cm cube이고, 뒤의 것은 index를 반으로 나눈 섹션이 둘이다.
inline constexpr rocks::render::RenderMeshId ParticleSceneCubeMesh{rocks::SlotHandle{0, 1}};
inline constexpr rocks::render::RenderMeshId ParticleSceneSplitMesh{rocks::SlotHandle{1, 1}};

struct ParticleSceneMaterials {
    rocks::render::RenderMaterialId values;
    rocks::render::RenderMaterialId translucent;
    rocks::render::RenderMaterialId masked;
    // values의 Tint 매개변수 번호다.
    rocks::uint32 tintParameter = 0;
};

// ribbon 묶음 하나가 가리키는 배열이다.
struct RibbonSceneBatch {
    static constexpr rocks::uint32 MaxPoints = 4;

    rocks::render::RenderRibbonBatch ribbon;
    rocks::uint32 order[MaxPoints] = {};
    rocks::Vec4 tangents[MaxPoints] = {};
    rocks::uint32 ribbonIndices[MaxPoints] = {};
    rocks::uint32 segments[MaxPoints] = {};
    rocks::render::RenderRibbonInfo infos[MaxPoints / 2];
    rocks::render::RenderRibbonSliceVertex slice[4];
    rocks::render::RenderRibbonSlicePair pairs[2];
};

// mesh 묶음 하나가 가리키는 배열이다.
struct MeshSceneBatch {
    rocks::render::RenderMeshParticleBatch mesh;
    rocks::render::RenderMeshParticleLod lods[2];
    // LOD마다의 섹션이다.
    rocks::render::RenderMeshParticleSection sections[2][2];
};

// 한 프레임의 입자 값과 묶음이다.
struct ParticleSceneFrame {
    static constexpr rocks::usize MaxRibbonBatches = 32;
    static constexpr rocks::usize MaxMeshBatches = 32;

    explicit ParticleSceneFrame(rocks::Allocator& allocator) noexcept
        : values(allocator), halfValues(allocator), intValues(allocator), overrides(allocator),
          batches(allocator), ribbons(allocator), meshes(allocator) {
    }

    rocks::render::RenderParticleFrame Packet() const noexcept;

    // 새 ribbon·mesh 묶음이다. 자리가 없으면 nullptr다. 묶음이 이 주소를 가리키므로 배열은 자라지
    // 않는다.
    RibbonSceneBatch* AddRibbon() noexcept;
    MeshSceneBatch* AddMesh() noexcept;

    rocks::Array<float> values;
    rocks::Array<rocks::uint16> halfValues;
    rocks::Array<rocks::int32> intValues;
    rocks::Array<rocks::render::RenderParticleMaterialOverride> overrides;
    rocks::Array<rocks::render::RenderParticleBatch> batches;
    rocks::Array<RibbonSceneBatch> ribbons;
    rocks::Array<MeshSceneBatch> meshes;
};

using ParticleSceneCheck = void (*)(bool, const char*) noexcept;

// 입자 장면 하나다. RunParticleScene이 두 프레임을 그리고 check에 넘긴다.
struct ParticleSceneCase {
    // 시험 출력에 쓰는 이름이다.
    const char* name = "";
    rocks::render::RenderSceneId id;
    rocks::uint32 objectCount = 0;
    // 물체의 설명이다. 메시 물체의 mesh와 sectionMaterials는 호출자가 채운다.
    rocks::render::RenderInstanceDesc (*object)(rocks::uint32 index) noexcept = nullptr;
    // 그림자를 받는 벽의 물체 번호다. 다른 메시 물체는 투명 머티리얼을 쓴다.
    rocks::uint32 wall = 0;
    // step번째 프레임의 입자를 만든다. 할당하지 못하면 거짓이다.
    bool (*build)(rocks::uint32 step, const ParticleSceneMaterials& materials,
                  ParticleSceneFrame& frame) noexcept = nullptr;
    // colors는 프레임마다의 scene color(RGBA16F), velocity는 둘째 프레임의 SceneVelocity(RG16F)다.
    void (*check)(const rocks::Array<rocks::uint8> (&colors)[ParticleSceneFrames],
                  const rocks::Array<rocks::uint8>& velocity,
                  ParticleSceneCheck check) noexcept = nullptr;
};

rocks::render::ViewDesc MakeParticleSceneView(rocks::render::RenderPath path) noexcept;
rocks::render::RenderLightDesc ParticleSceneSun() noexcept;

namespace particle_scene {

// 칸 하나는 32화소이고 이 거리에서 64 cm다.
inline constexpr double PlaneDistance = 256.0;
inline constexpr double CellCm = 64.0;
inline constexpr rocks::int32 CellPixels = 32;
inline constexpr rocks::uint32 Columns = 8;
// world 공간 묶음의 기준점이다. 입자 값은 이 점에서 잰다.
inline constexpr rocks::Vec3d WorldOrigin(200.0, 16.0, -8.0);
// 가장자리에서 이만큼(화소) 안은 비교하지 않는다.
inline constexpr double EdgePixels = 1.5;
inline constexpr double ColorTolerance = 0.01;
inline constexpr double VelocityTolerance = 2.0e-3;
inline constexpr float DeltaSeconds = 0.1f;

// 마스크 입자와 벽이다. 빛이 45°로 내려가 그림자는 입자보다 벽까지 거리만큼 아래에 진다.
inline constexpr double MaskedDistance = 300.0;
inline constexpr double WallDistance = 400.0;
inline constexpr rocks::Vec3d MaskedPosition(MaskedDistance, -120.0, -90.0);
inline constexpr double MaskedWidth = 120.0;
inline constexpr double MaskedHeight = 30.0;
inline constexpr rocks::Vec4 MaskedColor(0.4f, 0.2f, 0.7f, 1.0f);

rocks::Vec3 ToFloat(const rocks::Vec3d& value) noexcept;
rocks::Vec3d ToDouble(const rocks::Vec3& value) noexcept;
rocks::Vec3d Rgb(const rocks::Vec4& color) noexcept;
rocks::Vec3d SafeNormal(const rocks::Vec3d& value) noexcept;
rocks::Vec3d Blend(const rocks::Vec3d& below, const rocks::Vec3d& color, double opacity) noexcept;

// 칸 가운데의 평면 위 world 위치와 화소다.
rocks::Vec3d CellCenter(rocks::uint32 column, rocks::uint32 row) noexcept;
rocks::IntVec2 CellMiddle(rocks::uint32 column, rocks::uint32 row) noexcept;

// world 위치의 화소 좌표다.
rocks::Vec2d PixelOf(const rocks::Vec3d& position) noexcept;

// local 공간 묶음을 그리는 물체의 변환이다.
rocks::Mat4d LocalTransform() noexcept;

// 입자 물체와 벽의 설명이다.
rocks::render::RenderInstanceDesc ParticleObject(const rocks::Vec3d& center,
                                                 double extent) noexcept;
rocks::render::RenderInstanceDesc WallObject() noexcept;

rocks::Vec3d ColorAt(const rocks::Array<rocks::uint8>& image, const rocks::IntVec2& pixel) noexcept;
double ColorError(const rocks::Vec3d& got, const rocks::Vec3d& expected) noexcept;

// 그 화소에 velocity를 썼는지다.
bool VelocityWritten(const rocks::Array<rocks::uint8>& image, rocks::uint32 column,
                     rocks::uint32 row) noexcept;
// 칸 가운데의 velocity가 previous에서 current로 온 이동과 다른 만큼(UV)이다. 쓰지 않았으면 1이다.
double VelocityError(const rocks::Array<rocks::uint8>& image, rocks::uint32 column,
                     rocks::uint32 row, const rocks::Vec3d& current,
                     const rocks::Vec3d& previous) noexcept;

// world 사각형 하나다. 모서리는 둘레 순서다.
struct WorldQuad {
    rocks::Vec3d corners[4];
};

enum class QuadCoverage : rocks::uint8 {
    Outside,
    Inside,
    // 가장자리에 가까워 비교하지 않는다.
    Edge
};

// 사각형들을 합친 모양 안에 화소 위치가 있는지다.
QuadCoverage CoverageOf(rocks::Span<const WorldQuad> quads, const rocks::Vec2d& pixel) noexcept;

// 칸들을 사각형들과 대조한 결과다.
struct QuadMeasure {
    rocks::uint32 covered = 0;
    rocks::uint32 wrong = 0;
};

// column부터 columnCount칸의 화소마다, 사각형 안이면 colorOf(화소 위치), 밖이면 검정이어야 한다.
template <typename ColorOf>
QuadMeasure MeasureQuads(const rocks::Array<rocks::uint8>& image, rocks::uint32 column,
                         rocks::uint32 row, rocks::uint32 columnCount,
                         rocks::Span<const WorldQuad> quads, const ColorOf& colorOf) noexcept {
    QuadMeasure result;
    const rocks::IntVec2 first(static_cast<rocks::int32>(column) * CellPixels,
                               static_cast<rocks::int32>(row) * CellPixels);
    const rocks::int32 width = static_cast<rocks::int32>(columnCount) * CellPixels;
    for (rocks::int32 y = first.y; y < first.y + CellPixels; ++y) {
        for (rocks::int32 x = first.x; x < first.x + width; ++x) {
            const rocks::Vec2d center(x + 0.5, y + 0.5);
            const QuadCoverage coverage = CoverageOf(quads, center);
            if (coverage == QuadCoverage::Edge) {
                continue;
            }

            const bool inside = coverage == QuadCoverage::Inside;
            const rocks::Vec3d expected = inside ? colorOf(center) : rocks::Vec3d(0.0, 0.0, 0.0);
            const rocks::Vec3d got = ColorAt(image, rocks::IntVec2(x, y));
            result.covered += inside ? 1u : 0u;
            if (ColorError(got, expected) > ColorTolerance && result.wrong++ == 0) {
                printf("    cell (%u, %u) pixel (%d, %d): (%.3f, %.3f, %.3f), expected "
                       "(%.3f, %.3f, %.3f)\n",
                       column, row, x, y, got.x, got.y, got.z, expected.x, expected.y, expected.z);
            }
        }
    }

    printf("    cell (%u, %u): covered %u, wrong %u\n", column, row, result.covered, result.wrong);
    return result;
}

// MaskedPosition에 놓은 마스크 입자(+Y 절반이 남는다)와 벽에 진 그림자를 본다.
void CheckMaskedParticle(const rocks::Array<rocks::uint8> (&colors)[ParticleSceneFrames],
                         ParticleSceneCheck check) noexcept;

// 두 그림과 velocity의 크기가 화면과 같은지다.
bool CheckImageSizes(const rocks::Array<rocks::uint8> (&colors)[ParticleSceneFrames],
                     const rocks::Array<rocks::uint8>& velocity, ParticleSceneCheck check) noexcept;

} // namespace particle_scene

} // namespace sandbox
