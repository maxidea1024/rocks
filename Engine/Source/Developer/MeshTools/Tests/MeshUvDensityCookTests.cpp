#include "../Private/MeshUvDensityCook.h"
#include "SkeletalMeshCookScene.h"
#include "StaticMeshCookScene.h"

#include <Core/Math/MathUtility.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <MeshTools/SkeletalMeshCook.h>
#include <MeshTools/StaticMeshCook.h>
#include <TestSupport/Test.h>

// 슬롯의 UV 밀도 쿠킹 시험이다(Docs/Design/TextureStreaming 5.7.1절): 손으로 푼 기준값, 양 끝 10%
// 버리기, LOD 합치기, 덮어쓴 슬롯, 쓰지 않는 슬롯, UV 없는 채널, 장치 없는 프로파일, 스킨 메시,
// 에디터 객체 되돌리기.
using namespace rocks;

namespace mesh_uv_density_cook_tests_file {

using StaticScene = rocks::test::static_mesh_cook_test::CookScene;
using StaticOut = rocks::test::static_mesh_cook_test::CookOut;
using StaticLoaded = rocks::test::static_mesh_cook_test::Loaded;
using rocks::mesh_cook::MeasureSlotUvDensities;
using rocks::mesh_cook::SwapSlotUvDensities;

namespace {

bool Near(float value, double expected, double tolerance = 1.0e-3) noexcept {
    return math::Abs(static_cast<double>(value) - expected) <= tolerance * expected;
}

// quad(100 × 100 cm 사각형)에 UV 채널 하나를 더한다. UV는 위치 ÷ sizes[채널]이라 밀도가 그 값이다.
bool AddUvs(MeshSource& quad, Span<const float> sizes) noexcept {
    auto added = quad.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                   MeshValueType::Vec2, static_cast<uint32>(sizes.Size()));
    if (!added) {
        return false;
    }

    for (uint32 channel = 0; channel < sizes.Size(); ++channel) {
        const Span<const Vec3> positions = quad.Positions();
        const Span<const uint32> corners = quad.CornerVertices();
        Span<float> values = quad.FloatValues(added.Value(), channel);
        for (usize corner = 0; corner < corners.Size(); ++corner) {
            const Vec3 position = positions[corners[corner]];
            values[corner * 2] = position.x / sizes[channel];
            values[corner * 2 + 1] = position.y / sizes[channel];
        }
    }

    return true;
}

bool StoreUvQuad(StaticScene& scene, StaticMesh& mesh, usize lod,
                 Span<const float> sizes) noexcept {
    MeshSource quad(scene.allocator);
    return mesh_source_test::BuildQuad(quad) && AddUvs(quad, sizes) &&
           quad.Store(scene.sourceBulk, scene.names, mesh.sourceLods[lod].source).IsOk();
}

} // namespace

// UV 1이 200 cm인 채널 0과 50 cm인 채널 1의 밀도다. 원본이 없는 채널은 0이다. 라이트맵 UV를 만들지
// 않게 해서 채널이 둘뿐이다.
TEST(MeshUvDensityCook_StaticMeshSlots) {
    StaticScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(40));
    const float sizes[2] = {200.0f, 50.0f};
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        value.sourceLods[0].build.generateLightmapUVs = false;
        value.sourceLods[0].build.useFullPrecisionUVs = true;
        // 섹션이 쓰지 않는 슬롯이다.
        return StoreUvQuad(scene, value, 0, Span<const float>(sizes)) &&
               scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)
                   .IsOk();
    }));
    StaticMeshCookProcessor processor;
    StaticOut out(scene.allocator);
    StaticLoaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->materialSlots.Size() == 2);
    const MeshUvDensity& used = mesh->materialSlots[0].uvDensity;
    CHECK(used.initialized && !used.overrideDensities);
    CHECK(Near(used.localUvDensities[0], 200.0) && Near(used.localUvDensities[1], 50.0));
    CHECK(used.localUvDensities[2] == 0.0f && used.localUvDensities[3] == 0.0f);
    const MeshUvDensity& unused = mesh->materialSlots[1].uvDensity;
    CHECK(unused.initialized && unused.localUvDensities[0] == 0.0f);

    // 에디터 객체의 값은 그대로다.
    CHECK(scene.EditorUntouched());
    CHECK(scene.Edit([](StaticMesh& value) noexcept {
        return !value.materialSlots[0].uvDensity.initialized &&
               value.materialSlots[0].uvDensity.localUvDensities[0] == 0.0f;
    }));
}

// LOD마다 밀도가 다르면 가중 평균이다. 두 LOD의 넓이가 같으므로 (100 + 300) ÷ 2다. 반정밀 UV와
// 덮어쓴 슬롯도 본다.
TEST(MeshUvDensityCook_LodsAndOverride) {
    StaticScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(41, 2));
    const float near[1] = {100.0f};
    const float distant[1] = {300.0f};
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        for (StaticMeshSourceLod& lod : value.sourceLods) {
            lod.build.generateLightmapUVs = false;
        }

        return StoreUvQuad(scene, value, 0, Span<const float>(near)) &&
               StoreUvQuad(scene, value, 1, Span<const float>(distant));
    }));
    StaticMeshCookProcessor processor;
    StaticOut out(scene.allocator);
    StaticLoaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(Near(mesh->materialSlots[0].uvDensity.localUvDensities[0], 200.0, 5.0e-3));

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        MeshUvDensity& density = value.materialSlots[0].uvDensity;
        density.overrideDensities = true;
        density.localUvDensities[0] = 7.0f;
        return true;
    }));
    StaticOut fixedOut(scene.allocator);
    StaticLoaded fixedLoaded;
    const StaticMesh* fixed = CookAndLoad(scene, processor, fixedOut, fixedLoaded);
    REQUIRE(fixed != nullptr);
    const MeshUvDensity& kept = fixed->materialSlots[0].uvDensity;
    CHECK(kept.initialized && kept.overrideDensities && kept.localUvDensities[0] == 7.0f);
}

// 장치 없는 프로파일은 정점이 없으므로 저장한 값을 그대로 둔다.
TEST(MeshUvDensityCook_ServerProfileKeepsTheStoredValue) {
    StaticScene scene("");
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(42));
    StaticMeshCookProcessor processor;
    StaticOut out(scene.allocator);
    StaticLoaded loaded;
    const StaticMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    CHECK(!mesh->materialSlots[0].uvDensity.initialized);
}

// 삼각형 열 개 가운데 가장 작은 것과 가장 큰 것을 버린다. 넓이는 모두 같다.
TEST(MeshUvDensityCook_DiscardsTheExtremes) {
    StaticScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(43));

    // 떨어진 삼각형마다 다리 길이 10 cm, UV 다리 길이 10 ÷ 밀도다.
    constexpr uint32 Count = 10;
    const float densities[Count] = {9000.0f, 20.0f, 30.0f, 20.0f, 30.0f,
                                    20.0f,   30.0f, 20.0f, 30.0f, 0.5f};
    Array<uint8> bytes(scene.allocator);
    REQUIRE(bytes.TryResize(Count * 3 * (3 + 2) * sizeof(float) + Count * 3 * sizeof(uint16)));
    float* const positions = reinterpret_cast<float*>(bytes.Data());
    float* const uvs = positions + Count * 9;
    uint16* const indices = reinterpret_cast<uint16*>(uvs + Count * 6);
    for (uint32 triangle = 0; triangle < Count; ++triangle) {
        const float leg = 10.0f / densities[triangle];
        const float corners[9] = {0.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 10.0f, 0.0f};
        const float texCoords[6] = {0.0f, 0.0f, leg, 0.0f, 0.0f, leg};
        for (uint32 at = 0; at < 9; ++at) {
            positions[triangle * 9 + at] = corners[at];
        }

        for (uint32 at = 0; at < 6; ++at) {
            uvs[triangle * 6 + at] = texCoords[at];
        }

        for (uint32 at = 0; at < 3; ++at) {
            indices[triangle * 3 + at] = static_cast<uint16>(triangle * 3 + at);
        }
    }

    MeshRenderStream texCoord;
    texCoord.vertexFormat = graphics::VertexFormatNumber(graphics::VertexFormat::Float2);
    texCoord.offset = Count * 9 * sizeof(float);
    MeshRenderSection section;
    section.triangleCount = Count;
    mesh_cook::UvDensityLod lod;
    lod.texCoords = Span<const MeshRenderStream>(&texCoord, 1);
    lod.indices.offset = texCoord.offset + Count * 6 * sizeof(float);
    lod.indexFormat = graphics::IndexFormatNumber(graphics::IndexFormat::UInt16);
    lod.sections = Span<const MeshRenderSection>(&section, 1);
    lod.bytes = bytes.View();
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        Array<MeshUvDensity> measured(scene.allocator);
        if (!MeasureSlotUvDensities(Span<const mesh_cook::UvDensityLod>(&lod, 1),
                                    value.materialSlots, measured) ||
            measured.Size() != 1) {
            return false;
        }

        CHECK(Near(measured[0].localUvDensities[0], 25.0));

        // 맞바꾸기는 두 번 하면 처음 값이다. 빈 값은 무동작이다.
        SwapSlotUvDensities(value.materialSlots, measured.View());
        CHECK(value.materialSlots[0].uvDensity.initialized && !measured[0].initialized);
        SwapSlotUvDensities(value.materialSlots, measured.View());
        SwapSlotUvDensities(value.materialSlots, {});
        return !value.materialSlots[0].uvDensity.initialized;
    }));
}

// 스킨 메시도 같은 식이다.
TEST(MeshUvDensityCook_SkeletalMeshSlots) {
    using namespace rocks::test::skeletal_mesh_cook_test;
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(44));
    const float sizes[1] = {250.0f};
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        MeshSource quad(scene.allocator);
        return BuildSkinnedQuad(quad) && AddUvs(quad, Span<const float>(sizes)) &&
               quad.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    const MeshUvDensity& density = mesh->materialSlots[0].uvDensity;
    CHECK(density.initialized && Near(density.localUvDensities[0], 250.0, 5.0e-3));
    CHECK(scene.Edit([](SkeletalMesh& value) noexcept {
        return !value.materialSlots[0].uvDensity.initialized;
    }));
}

} // namespace mesh_uv_density_cook_tests_file
