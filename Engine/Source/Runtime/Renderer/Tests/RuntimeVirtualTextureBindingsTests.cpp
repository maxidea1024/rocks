#include "RuntimeVirtualTextureTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Renderer/RuntimeVirtualTextureBindings.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 머티리얼 slot에 묶을 런타임 가상 텍스처를 찾는 일의 시험이다(Docs/Design/VirtualTexture 7.8절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::virtual_texture_test;

namespace runtime_virtual_texture_bindings_tests_file {

constexpr VirtualTextureContent BaseColor = VirtualTextureContent::BaseColor;
constexpr RenderVirtualTextureId Missing{AssetId{Guid{0x5254, 9}}};

// 셰이더의 MaterialVirtualTextureUv와 같은 식이다. float으로 계산한다.
struct Uv {
    float u = 0.0f;
    float v = 0.0f;
};

float SubtractAxis(double world, float tile, float offset) noexcept {
    constexpr double TileSize = 2097152.0;
    const double worldTile = math::Floor(world / TileSize + 0.5);
    const float worldOffset = static_cast<float>(world - worldTile * TileSize);
    return (static_cast<float>(worldTile) - tile) * static_cast<float>(TileSize) +
           (worldOffset - offset);
}

Uv UvAt(const RuntimeVirtualTextureConstants& constants, const Vec3d& world) noexcept {
    const float x = SubtractAxis(world.x, constants.originTile.x, constants.originOffset.x);
    const float y = SubtractAxis(world.y, constants.originTile.y, constants.originOffset.y);
    const float z = SubtractAxis(world.z, constants.originTile.z, constants.originOffset.z);
    return Uv{x * constants.axisU.x + y * constants.axisU.y + z * constants.axisU.z,
              x * constants.axisV.x + y * constants.axisV.y + z * constants.axisV.z};
}

bool Near(float left, double right, double tolerance) noexcept {
    return math::Abs(static_cast<double>(left) - right) <= tolerance;
}

bool SameTextures(const RuntimeVirtualTextureBinding& left,
                  const RuntimeVirtualTextureBinding& right) noexcept {
    bool same = left.pageTable == right.pageTable;
    for (uint32 layer = 0; layer < VirtualTextureMaxLayers; ++layer) {
        same = same && left.layers[layer] == right.layers[layer];
    }

    return same;
}

// 볼륨을 돌리고 뒤집고 원점에서 멀리 두어도 볼륨 안의 점은 같은 UV가 된다.
TEST(RuntimeVirtualTextureConstants_MapTheWorldToTheVolume) {
    Transform transforms[4];
    transforms[0].scale = Vec3d(1000.0, 2000.0, 500.0);
    transforms[1] = transforms[0];
    transforms[1].rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.7);
    transforms[1].translation = Vec3d(-300.0, 4000.0, -120.0);
    // tile 경계를 사이에 둔 먼 볼륨이다.
    transforms[2] = transforms[1];
    transforms[2].translation = Vec3d(2097152.0 * 40.5 - 300.0, -2097152.0 * 7.5, 90.0);
    transforms[3] = transforms[1];
    transforms[3].scale.x = -1000.0;
    for (const Transform& transform : transforms) {
        RuntimeVirtualTextureShape shape;
        shape.localToWorld = transform;
        VirtualTextureLookupConstants lookup{};
        lookup.tile = shader::ShaderFloat4{64.0f, 72.0f, 3.0f, 1.0f};
        const RuntimeVirtualTextureConstants constants =
            MakeRuntimeVirtualTextureConstants(lookup, shape);
        CHECK(constants.lookup.tile.z == 3.0f);
        const RuntimeVirtualTextureSpace space(transform);
        const RuntimeVirtualTextureSpace::HeightRange height = space.WorldHeight();
        CHECK(constants.originTile.w == static_cast<float>(height.size));
        CHECK(constants.originOffset.w == static_cast<float>(height.lowest));
        for (const Vec3d& point :
             {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0), Vec3d(0.25, 0.75, 0.5)}) {
            const Uv uv = UvAt(constants, transform.TransformPoint(point));
            // 페이지를 그리는 공간과 같은 쪽이다.
            const Vec3d local = space.ToLocal(transform.TransformPoint(point));
            CHECK(Near(uv.u, local.x / space.size.x, 0.001));
            CHECK(Near(uv.v, local.y / space.size.y, 0.001));
        }
    }
}

// 장면을 열기 전에는 모두 비어 있는 것이고, 그래프마다 한 벌만 만든다.
TEST(RuntimeVirtualTextureBindings_AreEmptyWithoutAScene) {
    Bench bench;
    RuntimeVirtualTextureBindings bindings(bench.graphs.allocator);
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    REQUIRE(!bench.Visible().IsNull());
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
            bindings.BeginGraph(frame.number);
            CHECK(bindings.EmptyCount() == 0);
            auto first = bindings.Find(frame.graph, Texture, BaseColor, false);
            auto second = bindings.Find(frame.graph, RenderVirtualTextureId{}, BaseColor, false);
            REQUIRE(first && second);
            CHECK(!first.Value().isBound && !first.Value().isMismatched);
            CHECK(!first.Value().pageTable.IsNull() && !first.Value().constants.IsNull());
            CHECK(!first.Value().layers[VirtualTextureMaxLayers - 1].IsNull());
            CHECK(SameTextures(first.Value(), second.Value()));
            CHECK(first.Value().constants == second.Value().constants);
            // 같은 그래프의 다음 장면이다.
            bindings.BeginGraph(frame.number);
            CHECK(bindings.EmptyCount() == 2 && bindings.BoundCount() == 0);
        }));
    }

    CHECK(bench.graphs.device.ValidationErrorCount() == 0);
}

TEST(RuntimeVirtualTextureBindings_GiveTheTextureOfTheScene) {
    Bench bench;
    RuntimeVirtualTextureBindings bindings(bench.graphs.allocator);
    REQUIRE(bench.opened && bench.Add(VolumeDesc()));
    const auto open = [&](const SceneGpuFrame& frame, const RenderSceneId& scene) noexcept {
        bindings.BeginGraph(frame.number);
        bindings.OpenScene(frame, scene, bench.runtimeTextures, bench.textures);
    };
    // 아직 준비되지 않았다.
    REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
        open(frame, FirstScene);
        auto found = bindings.Find(frame.graph, Texture, BaseColor, false);
        REQUIRE(found);
        CHECK(!found.Value().isBound && !found.Value().isMismatched);
        bindings.CloseScene();
    }));
    REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
        open(frame, FirstScene);
        auto found = bindings.Find(frame.graph, Texture, BaseColor, false);
        auto again = bindings.Find(frame.graph, Texture, BaseColor, false);
        auto missing = bindings.Find(frame.graph, Missing, BaseColor, false);
        REQUIRE(found && again && missing);
        CHECK(found.Value().isBound && !found.Value().isMismatched);
        CHECK(SameTextures(found.Value(), again.Value()));
        // 상수 블록은 가상 텍스처마다 하나다.
        CHECK(found.Value().constants == again.Value().constants);
        CHECK(!missing.Value().isBound && !missing.Value().isMismatched);
        CHECK(!(found.Value().pageTable == missing.Value().pageTable));
        CHECK(!(found.Value().layers[0] == missing.Value().layers[0]));
        CHECK(!(found.Value().constants == missing.Value().constants));
        // BaseColor의 풀은 layer 하나다. 나머지는 검정이다.
        CHECK(found.Value().layers[1] == missing.Value().layers[1]);
        CHECK(bindings.BoundCount() == 2 && bindings.EmptyCount() == 1);

        // 셰이더가 다른 배치로 읽으면 비운다.
        auto height =
            bindings.Find(frame.graph, Texture, VirtualTextureContent::WorldHeight, false);
        auto adaptive = bindings.Find(frame.graph, Texture, BaseColor, true);
        REQUIRE(height && adaptive);
        CHECK(!height.Value().isBound && height.Value().isMismatched);
        CHECK(!adaptive.Value().isBound && adaptive.Value().isMismatched);
        CHECK(SameTextures(height.Value(), missing.Value()));

        // 다른 장면에는 없다.
        open(frame, SecondScene);
        auto other = bindings.Find(frame.graph, Texture, BaseColor, false);
        REQUIRE(other);
        CHECK(!other.Value().isBound && !other.Value().isMismatched);

        // 페이지를 다 더하지 못한 장면은 이 프레임에 읽지 않는다.
        bench.textures.Fail(FirstScene);
        open(frame, FirstScene);
        auto failed = bindings.Find(frame.graph, Texture, BaseColor, false);
        REQUIRE(failed);
        CHECK(!failed.Value().isBound);
        bindings.CloseScene();
    }));
    CHECK(bench.graphs.device.ValidationErrorCount() == 0);
}

// 칸으로 나누는 가상 텍스처는 그렇게 읽는 slot에만 묶는다.
TEST(RuntimeVirtualTextureBindings_AdaptiveReadsAdaptive) {
    Bench bench;
    RuntimeVirtualTextureBindings bindings(bench.graphs.allocator);
    RenderVirtualTextureVolumeDesc volume = VolumeDesc();
    volume.values.isAdaptive = true;
    REQUIRE(bench.opened && bench.Add(volume) && bench.Frames(2));
    REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
        bindings.BeginGraph(frame.number);
        bindings.OpenScene(frame, FirstScene, bench.runtimeTextures, bench.textures);
        auto adaptive = bindings.Find(frame.graph, Texture, BaseColor, true);
        auto plain = bindings.Find(frame.graph, Texture, BaseColor, false);
        REQUIRE(adaptive && plain);
        CHECK(adaptive.Value().isBound && !adaptive.Value().isMismatched);
        CHECK(!plain.Value().isBound && plain.Value().isMismatched);
        bindings.CloseScene();
    }));
}

// 거꾸로 보통의 가상 텍스처는 칸으로 나눈 것을 읽는 slot에 묶지 않는다.
TEST(RuntimeVirtualTextureBindings_PlainReadsPlain) {
    Bench bench;
    RuntimeVirtualTextureBindings bindings(bench.graphs.allocator);
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
        bindings.BeginGraph(frame.number);
        bindings.OpenScene(frame, FirstScene, bench.runtimeTextures, bench.textures);
        auto adaptive = bindings.Find(frame.graph, Texture, BaseColor, true);
        auto plain = bindings.Find(frame.graph, Texture, BaseColor, false);
        REQUIRE(adaptive && plain);
        CHECK(!adaptive.Value().isBound && adaptive.Value().isMismatched);
        CHECK(plain.Value().isBound && !plain.Value().isMismatched);
        bindings.CloseScene();
    }));
}

// 할당에 실패하면 오류를 돌려주고, 다음 부르기는 온전하다.
TEST(RuntimeVirtualTextureBindings_ReportAllocationFailures) {
    Bench bench;
    test::NFailAllocator memory(bench.graphs.allocator);
    RuntimeVirtualTextureBindings bindings(memory);
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
        bindings.BeginGraph(frame.number);
        bindings.OpenScene(frame, FirstScene, bench.runtimeTextures, bench.textures);
        memory.FailOnAttempt(1);
        CHECK(bindings.Find(frame.graph, Texture, BaseColor, false).Error() ==
              ErrorCode::OutOfMemory);
        memory.DisableFailure();
        CHECK(bindings.BoundCount() == 0 && bindings.EmptyCount() == 0);
        auto found = bindings.Find(frame.graph, Texture, BaseColor, false);
        REQUIRE(found);
        CHECK(found.Value().isBound);
        bindings.CloseScene();
    }));
}

} // namespace runtime_virtual_texture_bindings_tests_file
