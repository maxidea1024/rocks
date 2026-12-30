#include <Platform/Memory.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderClothData.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Rendering/RenderClothUpdateBuild.h>

// 천 렌더 갱신 만들기 시험이다(Docs/Design/ClothSimulation 14.3절 CX8c): LOD·섹션 dataIndex·빈
// 위치 거르기, clothToLocal 열 셋(점 변환으로 대조), 섞기 무게·world scale, 사본, 빈 결과.
using namespace rocks;

namespace render_cloth_update_build_tests_file {

constexpr uint32 ClothBuildLod = 1;
constexpr uint32 ClothBuildNanBits = 0x7FC0'0000u;

// 천 결과 하나를 채운다(위치 x = base + 번호, 법선 +Z).
bool FillClothBuildResult(ClothSimResult& result, int32 lod, usize count, float base) noexcept {
    result.lod = lod;
    for (usize index = 0; index < count; ++index) {
        if (!result.positions.TryPushBack(Vec3(base + static_cast<float>(index), 0.0f, 0.0f)) ||
            !result.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f))) {
            return false;
        }
    }

    return true;
}

// 열 셋으로 점을 옮긴다(셰이더 dot(float4(p, 1), columns[i])와 같음).
Vec3d ClothBuildApply(const render::RenderSkinBone& bone, const Vec3d& point) noexcept {
    double out[3] = {};
    for (int column = 0; column < 3; ++column) {
        out[column] = point.x * bone.columns[column][0] + point.y * bone.columns[column][1] +
                      point.z * bone.columns[column][2] + bone.columns[column][3];
    }

    return Vec3d(out[0], out[1], out[2]);
}

bool ClothBuildNear(const Vec3d& a, const Vec3d& b) noexcept {
    constexpr double Tolerance = 1.0e-4;
    return (a - b).Length() < Tolerance;
}

TEST(WorldIntegration_RenderClothUpdateBuild) {
    SystemAllocator allocator;
    FrameArena arena(allocator);

    // 섹션은 dataIndex 0·2·3이다. 결과 1은 섹션이 없고, 결과 2는 처음에 LOD가 다르고, 결과 3은
    // 위치가 비었다.
    render::RenderMeshClothSection sections[3];
    sections[0].dataIndex = 0;
    sections[1].dataIndex = 2;
    sections[2].dataIndex = 3;
    ClothSimulationUpdate cloth(allocator);
    for (int index = 0; index < 4; ++index) {
        REQUIRE(cloth.results.TryEmplaceBack(allocator));
    }

    REQUIRE(FillClothBuildResult(cloth.results[0], ClothBuildLod, 3, 10.0f));
    REQUIRE(FillClothBuildResult(cloth.results[1], ClothBuildLod, 2, 20.0f));
    REQUIRE(FillClothBuildResult(cloth.results[2], 0, 4, 30.0f));
    cloth.results[3].lod = static_cast<int32>(ClothBuildLod);
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>);
    cloth.results[0].componentRelativeTransform =
        Transform(turn, Vec3d(1.0, 2.0, 3.0), Vec3d(2.0, 1.0, 0.5));
    cloth.blendWeight = 0.75f;
    cloth.componentToWorld = Transform(Quatd::Identity(), Vec3d(), Vec3d(-2.0, 1.0, 3.0));

    render::RenderClothUpdate update;
    update.teleport = true;
    sections[0].requiredSimVertices = 3;
    auto built = BuildRenderClothUpdate(arena, cloth, sections, ClothBuildLod, update);
    REQUIRE(built);
    CHECK(built.Value() == 0);
    REQUIRE(update.data.Size() == 1);
    const render::RenderClothData& first = update.data[0];
    CHECK(first.dataIndex == 0);
    REQUIRE(first.positions.Size() == 3 && first.normals.Size() == 3);
    CHECK(first.positions.Data() != cloth.results[0].positions.Data());
    CHECK(first.positions[2].x == 12.0f && first.normals[1].z == 1.0f);
    CHECK(update.blendWeight == 0.75f);
    CHECK(update.worldScale.x == -2.0f && update.worldScale.y == 1.0f &&
          update.worldScale.z == 3.0f);
    CHECK(update.teleport);

    // clothToLocal 열 셋은 Transform 점 변환과 같다(회전·이동·scale).
    const Vec3d points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                            Vec3d(3.0, -2.0, 5.0)};
    for (const Vec3d& point : points) {
        CHECK(ClothBuildNear(ClothBuildApply(first.clothToLocal, point),
                             cloth.results[0].componentRelativeTransform.TransformPoint(point)));
    }

    // 결과 2의 LOD가 맞으면 dataIndex 0·2 둘이다(번호 순).
    cloth.results[2].lod = static_cast<int32>(ClothBuildLod);
    REQUIRE(BuildRenderClothUpdate(arena, cloth, sections, ClothBuildLod, update));
    REQUIRE(update.data.Size() == 2);
    CHECK(update.data[0].dataIndex == 0 && update.data[1].dataIndex == 2);
    CHECK(update.data[1].positions.Size() == 4 && update.data[1].positions[0].x == 30.0f);

    // 렌더러가 거부할 결과(정점 부족·법선 길이 다름·비유한 값)는 빼고 수를 센다(그 섹션은 skin).
    sections[1].requiredSimVertices = 5;
    built = BuildRenderClothUpdate(arena, cloth, sections, ClothBuildLod, update);
    REQUIRE(built);
    CHECK(built.Value() == 1 && update.data.Size() == 1 && update.data[0].dataIndex == 0);
    sections[1].requiredSimVertices = 0;
    REQUIRE(cloth.results[2].normals.TryPopBack());
    built = BuildRenderClothUpdate(arena, cloth, sections, ClothBuildLod, update);
    REQUIRE(built);
    CHECK(built.Value() == 1 && update.data.Size() == 1);
    REQUIRE(cloth.results[2].normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)));
    const float savedY = cloth.results[0].positions[1].y;
    cloth.results[0].positions[1].y = platform::BitCast<float>(ClothBuildNanBits);
    built = BuildRenderClothUpdate(arena, cloth, sections, ClothBuildLod, update);
    REQUIRE(built);
    CHECK(built.Value() == 1 && update.data.Size() == 1 && update.data[0].dataIndex == 2);
    cloth.results[0].positions[1].y = savedY;

    // 다른 LOD로 부르면 자료가 없다(빈 data — 렌더러가 천을 끈다).
    REQUIRE(BuildRenderClothUpdate(arena, cloth, sections, ClothBuildLod + 1, update));
    CHECK(update.data.IsEmpty());

    // 결과가 없으면 빈 data와 그 값의 섞기 무게다.
    ClothSimulationUpdate empty(allocator);
    REQUIRE(BuildRenderClothUpdate(arena, empty, sections, ClothBuildLod, update));
    CHECK(update.data.IsEmpty() && update.blendWeight == 0.0f);
    CHECK(update.worldScale.x == 1.0f);
}

} // namespace render_cloth_update_build_tests_file
