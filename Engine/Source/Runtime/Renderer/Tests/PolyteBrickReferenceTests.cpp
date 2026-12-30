#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteRasterReference.h>
#include <Renderer/SplineMeshReference.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <TestSupport/Test.h>

#include "../Private/PolyteBrickReference.h"
#include "PolyteCullTestScene.h"
#include "PolyteVoxelTestPage.h"

// voxel brick의 CPU 기준 시험이다(Docs/Design/Polyte 10.6.3절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_cull_test;
using namespace rocks::polyte_voxel_test;

namespace polyte_brick_reference_tests_file {
namespace {

constexpr IntVec2 BrickViewSize{160, 90};
constexpr usize BrickPixels = 160 * 90;
constexpr usize BrickCenter = 45 * 160 + 80;

// 손으로 만든 voxel cluster 하나를 distance cm 앞에서 본다.
struct BrickScene {
    explicit BrickScene(Allocator& allocatorIn)
        : allocator(allocatorIn), page(allocatorIn), scene(allocatorIn), custom(allocatorIn),
          skin(allocatorIn), attachments(allocatorIn), sections(allocatorIn), pixels(allocatorIn) {
        REQUIRE(pixels.TryResize(BrickPixels));
        Look(1000.0f, Vec3(1.0f, 1.0f, 1.0f));
    }

    void Look(float distance, const Vec3& scale) {
        scene.Clear();
        AppendCullInstance(scene, Vec3(0.0f, 0.0f, 0.0f), scale);
        view = MakeCullView(Vec3(-distance, 0.0f, 0.0f));
        view.current.viewSize = BrickViewSize;
    }

    // +X를 보는 직교 view다. 세로로 200 cm를 보고, 깊이 0(z = 1)은 카메라, 2000 cm가 z = 0이다.
    void LookOrtho(float distance) {
        Look(distance, Vec3(1.0f, 1.0f, 1.0f));
        PolyteCullCamera& camera = view.current;
        camera.translatedToClip = shader::ShaderFloat4x4{};
        camera.translatedToClip[1][0] = 0.01f * 90.0f / 160.0f;
        camera.translatedToClip[2][1] = 0.01f;
        camera.translatedToClip[0][2] = -1.0f / 2000.0f;
        camera.translatedToClip[3][2] = 1.0f;
        camera.translatedToClip[3][3] = 1.0f;
        camera.viewToClip = shader::ShaderFloat4x4{};
        camera.viewToClip[0][0] = 0.01f * 90.0f / 160.0f;
        camera.viewToClip[1][1] = 0.01f;
        camera.viewToClip[2][2] = -1.0f / 2000.0f;
        camera.viewToClip[3][2] = 1.0f;
        camera.viewToClip[3][3] = 1.0f;
        view.nearPlane = 0.0f;
        view.nearClip = false;
    }

    // 항등 회전이다.
    void Straighten() {
        scene[GpuSceneCurrentMatrixFloat4] = shader::ShaderFloat4{1.0f, 0.0f, 0.0f, 0.0f};
        scene[GpuSceneCurrentMatrixFloat4 + 1] = shader::ShaderFloat4{0.0f, 1.0f, 0.0f, 0.0f};
    }

    void Fill(const TestVoxels& settings, Span<const TestBrick> bricks) {
        BuildVoxelPage(settings, bricks, page);
        boneCount = settings.skinned ? 1u << TestBoneBits : 0u;
    }

    void Fill(const TestVoxels& settings, const TestBrick& brick) {
        Fill(settings, Span<const TestBrick>(&brick, 1));
    }

    PolyteRasterReferenceInputs Inputs() const {
        PolyteRasterReferenceInputs inputs;
        inputs.pages = page.View();
        inputs.sectionCount = 3;
        inputs.boneCount = boneCount;
        inputs.scene = scene.View();
        inputs.skin = skin.View();
        inputs.attachments = attachments.View();
        inputs.instanceCustomData = custom.View();
        inputs.sections = sections.View();
        inputs.view = &view;
        inputs.visible = Span<const uint32>(visible, layout::PolyteItemWords);
        inputs.softwareClusters = 1;
        return inputs;
    }

    void Draw() {
        REQUIRE(DrawPolyteReference(Inputs(), allocator, pixels.View()));
    }

    PolyteRasterMismatch Compare() const {
        auto compared = ComparePolyteRaster(Inputs(), allocator, pixels.View());
        CHECK(compared);
        return compared ? compared.Value() : PolyteRasterMismatch{};
    }

    uint32 Covered() const {
        uint32 count = 0;
        for (const uint64 pixel : pixels) {
            count += pixel != 0 ? 1u : 0u;
        }

        return count;
    }

    float DeviceDepthAt(usize pixel) const noexcept {
        return platform::BitCast<float>(static_cast<uint32>(pixels[pixel] >> 32));
    }

    // 원근 view에서 픽셀이 보는 거리(cm)다.
    float DistanceAt(usize pixel) const noexcept {
        const float depth = DeviceDepthAt(pixel);
        return depth > 0.0f ? CullNearPlane / depth : 0.0f;
    }

    Allocator& allocator;
    PolyteCullView view;
    Array<uint32> page;
    Array<shader::ShaderFloat4> scene;
    Array<shader::ShaderFloat4> custom;
    Array<shader::ShaderFloat4> skin;
    Array<shader::ShaderFloat4> attachments;
    Array<uint32> sections;
    Array<uint64> pixels;
    uint32 visible[layout::PolyteItemWords] = {};
    uint32 boneCount = 0;
};

// 원점이 가운데인 한 칸(한 변 size)이다.
TestBrick OneVoxel(int32 x, int32 y, int32 z) {
    TestBrick brick;
    brick.mask = 1;
    brick.min[0] = x;
    brick.min[1] = y;
    brick.min[2] = z;
    return brick;
}

// 원점을 가운데에 두고 여덟 brick을 채운 정육면체다.
void AppendCube(Array<TestBrick>& bricks) {
    for (int32 corner = 0; corner < 8; ++corner) {
        TestBrick brick;
        brick.min[0] = (corner & 1) != 0 ? 0 : -4;
        brick.min[1] = (corner & 2) != 0 ? 0 : -4;
        brick.min[2] = (corner & 4) != 0 ? 0 : -4;
        REQUIRE(bricks.TryPushBack(brick));
    }
}

// 듬성듬성 채운 정육면체다. brick마다 모양이 다르다.
void AppendSparseCube(Array<TestBrick>& bricks) {
    AppendCube(bricks);
    uint64 mask = 0x9E3779B97F4A7C15ull;
    for (TestBrick& brick : bricks) {
        // 끝 칸을 채워 크기를 넷으로 둔다.
        brick.mask = mask | uint64{1} << 63;
        mask = mask * 0xBF58476D1CE4E5B9ull + 0x94D049BB133111EBull;
    }
}

} // namespace

TEST(PolyteBrickReference_SeesTheMiddleOfAVoxel) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    scene.Straighten();
    // 카메라는 +X를 본다. 칸 [0, 1) × 20 cm는 가운데가 10 cm다.
    scene.Fill(TestVoxels{20.0f}, OneVoxel(0, 0, 0));
    scene.Draw();
    CHECK(scene.Compare().IsMatch());
    CHECK(scene.Compare().voxels == scene.Covered());
    // 화면의 오른쪽은 +Y, 위는 +Z다.
    const usize inside = BrickCenter - 160 + 0;
    CHECK(math::Abs(scene.DistanceAt(inside) - 1010.0f) < 0.1f);
    // 뒤의 칸은 가려진다.
    TestBrick two = OneVoxel(0, 0, 0);
    two.mask = 3;
    scene.Fill(TestVoxels{20.0f}, two);
    scene.Draw();
    CHECK(math::Abs(scene.DistanceAt(inside) - 1010.0f) < 0.1f);
    // 앞의 칸이 비면 뒤의 칸이 보인다.
    two.mask = 2;
    scene.Fill(TestVoxels{20.0f}, two);
    scene.Draw();
    CHECK(math::Abs(scene.DistanceAt(inside) - 1030.0f) < 0.1f);
    CHECK((scene.pixels[inside] & layout::PolyteVisibilityTriangleMask) == 0);
}

TEST(PolyteBrickReference_CubesHaveNoHoles) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    Array<TestBrick> bricks(allocator);
    AppendCube(bricks);
    scene.Fill(TestVoxels{10.0f}, bricks.View());
    for (const Vec3& scale :
         {Vec3(1.0f, 1.0f, 1.0f), Vec3(-1.0f, 1.0f, 1.0f), Vec3(0.3f, 2.0f, 1.5f)}) {
        scene.Look(300.0f, scale);
        scene.Draw();
        const PolyteRasterMismatch mismatch = scene.Compare();
        CHECK(mismatch.IsMatch());
        CHECK(mismatch.covered == scene.Covered());
        // 줄마다 그린 픽셀이 이어져 있다(볼록한 물체다).
        for (int32 y = 0; y < BrickViewSize.y; ++y) {
            uint32 edges = 0;
            bool last = false;
            for (int32 x = 0; x < BrickViewSize.x; ++x) {
                const usize pixel = static_cast<usize>(y * BrickViewSize.x + x);
                const bool drawn = scene.pixels[pixel] != 0;
                edges += drawn != last ? 1u : 0u;
                last = drawn;
            }

            CHECK(edges <= 2);
        }
    }
}

TEST(PolyteBrickReference_StartsAtTheNearPlane) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    Array<TestBrick> bricks(allocator);
    AppendCube(bricks);
    scene.Fill(TestVoxels{10.0f}, bricks.View());
    // 카메라가 정육면체 안에 있다. 모든 픽셀이 가까운 평면(10 cm) 바로 뒤의 칸을 본다.
    scene.Look(1.0f, Vec3(1.0f, 1.0f, 1.0f));
    scene.Draw();
    CHECK(scene.Compare().IsMatch());
    CHECK(scene.Covered() == BrickPixels);
    for (usize pixel = 0; pixel < BrickPixels; ++pixel) {
        CHECK(scene.DistanceAt(pixel) >= CullNearPlane);
        CHECK(scene.DistanceAt(pixel) < CullNearPlane + 15.0f);
    }

    // 카메라 뒤의 정육면체는 보이지 않는다.
    scene.Look(-300.0f, Vec3(1.0f, 1.0f, 1.0f));
    scene.Draw();
    CHECK(scene.Covered() == 0);
}

TEST(PolyteBrickReference_OrthographicViewsKeepLinearDepth) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    scene.LookOrtho(500.0f);
    scene.Straighten();
    TestBrick brick = OneVoxel(-2, -2, -2);
    brick.mask = FullBrick;
    scene.Fill(TestVoxels{20.0f}, brick);
    scene.Draw();
    CHECK(scene.Compare().IsMatch());
    // 80 cm 정육면체가 높이 200 cm인 화면에 36 × 36 픽셀이다.
    CHECK(scene.Covered() == 36 * 36);
    // 첫 칸의 가운데는 500 − 40 + 10 cm다.
    CHECK(math::Abs(scene.DeviceDepthAt(BrickCenter) - (1.0f - 470.0f / 2000.0f)) < 1.0e-5f);

    // 가까운 평면 앞의 물체는 평면에 눌린다. 자르는 view에서는 사라진다.
    scene.view.current.positionLow.x = 500.0f;
    scene.Draw();
    CHECK(scene.DeviceDepthAt(BrickCenter) == 1.0f);
    CHECK(scene.Compare().IsMatch());
    scene.view.nearClip = true;
    scene.Draw();
    CHECK(scene.Covered() == 0);
    // 먼 평면 뒤는 그리지 않는다.
    scene.view.current.positionLow.x = -2500.0f;
    scene.Draw();
    CHECK(scene.Covered() == 0);
}

TEST(PolyteBrickReference_FindsWrongPixels) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    Array<TestBrick> bricks(allocator);
    AppendSparseCube(bricks);
    scene.Fill(TestVoxels{10.0f}, bricks.View());
    scene.Look(250.0f, Vec3(1.0f, 1.0f, 1.0f));
    scene.Draw();
    CHECK(scene.Compare().IsMatch());
    const uint64 right = scene.pixels[BrickCenter];
    REQUIRE(right != 0);

    scene.pixels[BrickCenter] = 0;
    CHECK(scene.Compare().missing == 1);
    // 구석의 픽셀은 어떤 brick도 덮지 않는다.
    scene.pixels[BrickCenter] = right;
    scene.pixels[0] = right;
    CHECK(scene.Compare().wrongSurface == 1);
    scene.pixels[0] = 0;
    // 칸의 가운데가 아닌 깊이는 틀렸다.
    const float depth = scene.DeviceDepthAt(BrickCenter);
    scene.pixels[BrickCenter] =
        uint64{platform::BitCast<uint32>(depth * 1.01f)} << 32 | (right & 0xFFFFFFFFu);
    CHECK(scene.Compare().wrongDepth == 1);
}

// 가림이 일부인 칸은 픽셀마다 그만큼만 맞고, 뒤의 칸과 따로 뽑는다.
TEST(PolyteBrickReference_CoverageIsIndependentPerVoxel) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    scene.LookOrtho(500.0f);
    scene.Straighten();
    TestVoxels settings{50.0f};
    settings.coverage = true;
    // 화면을 채우는 판 하나와, 그 뒤에 이어진 넷이다.
    const auto fraction = [&](uint64 mask, uint8 coverage, uint32 frame) {
        TestBrick brick;
        brick.mask = mask;
        brick.min[1] = -2;
        brick.min[2] = -2;
        brick.coverage = coverage;
        scene.view.noiseFrame = frame;
        scene.Fill(settings, brick);
        scene.Draw();
        CHECK(scene.Compare().IsMatch() || coverage == 0);
        // 200 cm 정육면체는 90 × 90 픽셀이다.
        return static_cast<double>(scene.Covered()) / (90.0 * 90.0);
    };
    constexpr uint64 OneLayer = 0x1111111111111111ull;
    CHECK(fraction(OneLayer, 255, 0) == 1.0);
    CHECK(fraction(OneLayer, 0, 0) == 0.0);
    CHECK(math::Abs(fraction(OneLayer, 77, 0) - 77.0 / 255.0) < 0.02);
    CHECK(math::Abs(fraction(OneLayer, 77, 5) - 77.0 / 255.0) < 0.02);
    const double through = 1.0 - 77.0 / 255.0;
    CHECK(math::Abs(fraction(FullBrick, 77, 0) - (1.0 - through * through * through * through)) <
          0.02);

    // 프레임이 바뀌면 다른 픽셀을 고르고, 한 바퀴 돌면 같다.
    fraction(OneLayer, 128, 3);
    const uint64 hash = scene.pixels[BrickCenter];
    uint32 changed = 0;
    for (uint32 frame = 4; frame < 24; ++frame) {
        fraction(OneLayer, 128, frame);
        changed += (scene.pixels[BrickCenter] != 0) != (hash != 0) ? 1u : 0u;
    }

    CHECK(changed > 4 && changed < 16);
    fraction(OneLayer, 128, 3 + PolyteNoiseFrames);
    CHECK(scene.pixels[BrickCenter] == hash);
}

TEST(PolyteBrickReference_FollowsSectionsAndBones) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    scene.Straighten();
    TestBrick near = OneVoxel(-3, 0, 0);
    TestBrick far = OneVoxel(2, 0, 0);
    near.section = 0;
    near.bone = 2;
    far.section = 1;
    far.bone = 5;
    TestVoxels settings{20.0f};
    settings.skinned = true;
    const TestBrick both[] = {near, far};
    scene.Fill(settings, Span<const TestBrick>(both, 2));
    const usize inside = BrickCenter - 160;
    scene.Draw();
    CHECK(math::Abs(scene.DistanceAt(inside) - 950.0f) < 0.1f);

    // 숨긴 섹션은 빠지고, 머티리얼이 깊이를 정하는 섹션도 voxel은 그린다.
    REQUIRE(scene.sections.TryResize(3));
    scene.scene[GpuSceneWorldOffsetFloat4].w = 1.0f;
    scene.sections[0] = layout::PolyteSectionHidden;
    scene.sections[1] = layout::PolyteSectionMaterialRaster;
    scene.Draw();
    CHECK(scene.Compare().IsMatch());
    CHECK(math::Abs(scene.DistanceAt(inside) - 1050.0f) < 0.1f);

    // 본 5만 30 cm 뒤로 옮긴다.
    constexpr uint32 Bones = 1u << TestBoneBits;
    REQUIRE(scene.skin.TryResize(1 + Bones * SkinRecordBoneElements));
    scene.skin[0] = shader::ShaderFloat4{1.0f, 1.0f, static_cast<float>(Bones), 0.0f};
    for (uint32 bone = 0; bone < Bones; ++bone) {
        shader::ShaderFloat4* const rows = &scene.skin[1 + bone * SkinRecordBoneElements];
        rows[0] = shader::ShaderFloat4{1.0f, 0.0f, 0.0f, bone == 5 ? 30.0f : 0.0f};
        rows[1] = shader::ShaderFloat4{0.0f, 1.0f, 0.0f, 0.0f};
        rows[2] = shader::ShaderFloat4{0.0f, 0.0f, 1.0f, 0.0f};
    }

    scene.scene[GpuSceneBoundsPadFloat4].y = 1.0f;
    scene.Draw();
    CHECK(math::Abs(scene.DistanceAt(inside) - 1080.0f) < 0.1f);
    scene.sections[0] = 0;
    scene.Draw();
    CHECK(math::Abs(scene.DistanceAt(inside) - 950.0f) < 0.1f);

    // 본 자료가 모자라면 오류다.
    scene.skin[0].z = 4.0f;
    CHECK(DrawPolyteReference(scene.Inputs(), allocator, scene.pixels.View()).Error() ==
          ErrorCode::CorruptData);
}

// 붙임으로 놓은 brick은 인스턴스를 그 변환으로 놓은 것과 같다. 거울과 기울임, 가림이 있어도 같다.
TEST(PolyteBrickReference_FollowsTheAttachment) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    scene.Straighten();
    Array<TestBrick> bricks(allocator);
    AppendSparseCube(bricks);
    for (TestBrick& brick : bricks) {
        brick.coverage = 140;
    }

    TestVoxels settings{20.0f};
    settings.coverage = true;
    scene.Fill(settings, bricks.View());
    // 부품의 x, y, z축이 놓이는 방향과 옮기는 자리다. y를 뒤집고 z를 기울인다.
    const Vec3 axes[3] = {Vec3(0.9f, 0.5f, 0.0f), Vec3(0.4f, -1.1f, 0.2f), Vec3(0.1f, 0.3f, 1.2f)};
    const Vec3 at(40.0f, -15.0f, 10.0f);
    const auto columnsOf = [&](uint32 row) noexcept {
        const auto part = [row](const Vec3& value) noexcept {
            return row == 0 ? value.x : row == 1 ? value.y : value.z;
        };
        return shader::ShaderFloat4{part(axes[0]), part(axes[1]), part(axes[2]), part(at)};
    };
    REQUIRE(scene.attachments.TryResize(layout::PolyteAttachmentFloat4Count));
    for (uint32 row = 0; row < 3; ++row) {
        scene.attachments[row] = columnsOf(row);
    }

    scene.attachments[layout::PolyteAttachmentInfoFloat4] =
        shader::ShaderFloat4{-1.5f, 0.0f, 0.0f, 0.0f};
    scene.scene[GpuSceneBoundsPadFloat4].z = 1.0f;
    scene.Draw();
    const uint32 straight = scene.Covered();
    scene.visible[2] = 1u << layout::PolyteItemAttachmentShift;
    CHECK(!scene.Compare().IsMatch());
    scene.Draw();
    CHECK(scene.Compare().IsMatch());
    CHECK(scene.Covered() > 200 && scene.Covered() != straight);

    scene.visible[2] = 0;
    for (uint32 row = 0; row < 3; ++row) {
        scene.scene[GpuSceneCurrentMatrixFloat4 + row] = columnsOf(row);
    }

    CHECK(scene.Compare().IsMatch());
}

// 휜 brick은 이웃과 끝이 맞닿고, 정점을 휜 자리에서 조금만 벗어난다.
TEST(SplineMeshReference_PlacesBricksEndToEnd) {
    RenderSplineMeshDesc spline = BentSphereSpline();
    MeasureSphereSpline(spline);
    shader::ShaderFloat4 rows[SplineMeshFloat4Count];
    PackSplineMesh(spline, rows);
    const SplineMeshReference bend(rows);
    constexpr double Reach = 4.0;
    const Vec3d extent = Vec3d::Splat(Reach);
    for (int32 step = -12; step < 12; ++step) {
        const Vec3d center(step * Reach * 2.0, 0.0, 0.0);
        const Vec3d next = center + Vec3d(Reach * 2.0, 0.0, 0.0);
        const Vec3d edge = center + Vec3d(Reach, 0.0, 0.0);
        const Vec3d mine = bend.PlaceAround(center, extent).Point(edge);
        CHECK((mine - bend.PlaceAround(next, extent).Point(edge)).Length() < 1.0e-9);
        CHECK((mine - bend.DeformPoint(edge)).Length() < 1.0e-9);
        const Vec3d corner = center + Vec3d(Reach, 60.0, -40.0);
        const Vec3d beside(center.x, 60.0, -40.0);
        CHECK((bend.PlaceAround(beside, extent).Point(corner) - bend.DeformPoint(corner)).Length() <
              Reach);
    }

    // 휘지 않는 메시는 제자리다. 두께가 없는 상자도 유한하다.
    const Vec3d at(3.0, -4.0, 5.0);
    CHECK((SplineMeshReference().PlaceAround(at, extent).Point(at + extent) - (at + extent))
              .Length() == 0.0);
    CHECK((bend.PlaceAround(at, Vec3d(0.0, 1.0, 1.0)).Point(at) - bend.DeformPoint(at)).Length() <
          1.0e-9);
}

TEST(PolyteBrickReference_DrawsBentBricks) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    Array<TestBrick> bricks(allocator);
    AppendCube(bricks);
    scene.Fill(TestVoxels{10.0f}, bricks.View());
    scene.Look(400.0f, Vec3(1.0f, 1.0f, 1.0f));
    scene.Draw();
    const uint32 straight = scene.Covered();
    const float distance = scene.DistanceAt(BrickCenter);

    // 곧은 곡선은 그대로고, 카메라 쪽으로 50 cm 옮기면 그만큼 가까워진다.
    RenderSplineMeshDesc spline = StraightSphereSpline();
    const auto bendTo = [&](const RenderSplineMeshDesc& desc) {
        scene.custom.Clear();
        REQUIRE(scene.custom.TryResize(SplineMeshElementCount));
        PackSplineMesh(desc, scene.custom.Data());
        scene.scene[GpuSceneBoundsExtentFloat4].w = -1.0f;
        scene.Draw();
        CHECK(scene.Compare().IsMatch());
    };
    bendTo(spline);
    CHECK(scene.Covered() == straight);
    CHECK(math::Abs(scene.DistanceAt(BrickCenter) - distance) < 0.1f);
    const Vec3 toward(-40.0f, 30.0f, 0.0f);
    spline.startPosition = spline.startPosition + toward;
    spline.endPosition = spline.endPosition + toward;
    bendTo(spline);
    CHECK(scene.Covered() > straight);
    CHECK(math::Abs(scene.DistanceAt(BrickCenter) - (distance - 50.0f)) < 1.0f);
}

// 납작하게 눌린 인스턴스의 brick은 부피가 없어 그리지 않는다.
TEST(PolyteBrickReference_SkipsFlatBricks) {
    SystemAllocator allocator;
    BrickScene scene(allocator);
    scene.Fill(TestVoxels{20.0f}, OneVoxel(0, 0, 0));
    scene.Look(300.0f, Vec3(1.0f, 1.0f, 0.0f));
    scene.Draw();
    CHECK(scene.Covered() == 0);
}

} // namespace polyte_brick_reference_tests_file
