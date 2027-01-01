#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteRasterReference.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <TestSupport/Test.h>

#include "PolyteCullTestScene.h"

// Polyte 래스터의 CPU 기준과 강제 방식의 시험이다(Docs/Design/Polyte 5.5절과 7.2절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_cull_test;

namespace polyte_raster_tests_file {
namespace {

constexpr IntVec2 RasterViewSize{320, 180};
constexpr uint32 RasterSections = 2;

// 구 하나를 distance cm 앞에서 보고 기준으로 그린다.
struct RasterScene {
    explicit RasterScene(Allocator& allocatorIn)
        : allocator(allocatorIn), cull(allocatorIn), visible(allocatorIn), sections(allocatorIn),
          pixels(allocatorIn) {
        cull.Finish();
    }

    void Look(float distance, const Vec3& scale) {
        cull.scene.Clear();
        AppendCullInstance(cull.scene, Vec3(0.0f, 0.0f, 0.0f), scale);
        if (scale.x * scale.y * scale.z < 0.0f) {
            cull.scene[GpuSceneCurrentPositionFloat4].w =
                static_cast<float>(GpuSceneInstanceFlagNegativeDeterminant);
        }

        view = MakeCullView(Vec3(-distance, 0.0f, 0.0f));
        view.current.viewSize = RasterViewSize;
        view.previous.viewSize = RasterViewSize;
        SelectClusters();
    }

    // 지금 보는 구를 spline을 따라 휘고 다시 고른다.
    void Bend(const RenderSplineMeshDesc& spline) {
        cull.Bend(spline);
        SelectClusters();
    }

    // 고른 cluster를 셰이더처럼 양 끝에서 적는다. 가운데 몇 칸은 비운다.
    void SelectClusters() {
        Array<PolyteCullChoice> choices(allocator);
        REQUIRE(SelectPolyteClusters(cull.Inputs(view), choices));
        const usize capacity = choices.Size() + 3;
        visible.Clear();
        REQUIRE(visible.TryResize(capacity * polyte_layout::PolyteItemWords));
        software = 0;
        hardware = 0;
        for (usize index = 0; index < choices.Size(); ++index) {
            const bool front = index % 3 != 0;
            const usize place = front ? software : capacity - 1 - hardware;
            software += front ? 1u : 0u;
            hardware += front ? 0u : 1u;
            uint32* item = &visible[place * polyte_layout::PolyteItemWords];
            item[0] = choices[index].row;
            item[1] = choices[index].cluster;
            item[2] = choices[index].view;
        }
    }

    PolyteRasterReferenceInputs Inputs() const {
        PolyteRasterReferenceInputs inputs;
        inputs.pages = cull.gpu.pages.View();
        inputs.sectionCount = RasterSections;
        inputs.scene = cull.scene.View();
        inputs.instanceCustomData = cull.custom.View();
        inputs.sections = sections.View();
        inputs.view = &view;
        inputs.visible = visible.View();
        inputs.softwareClusters = software;
        inputs.hardwareClusters = hardware;
        return inputs;
    }

    void Draw() {
        const usize count =
            static_cast<usize>(RasterViewSize.x) * static_cast<usize>(RasterViewSize.y);
        REQUIRE(pixels.TryResize(count));
        REQUIRE(DrawPolyteReference(Inputs(), allocator, pixels.View()));
    }

    PolyteRasterMismatch Compare() const {
        auto compared = ComparePolyteRaster(Inputs(), allocator, pixels.View());
        CHECK(compared);
        return compared ? compared.Value() : PolyteRasterMismatch{};
    }

    static usize Center() noexcept {
        return static_cast<usize>(RasterViewSize.y / 2) * static_cast<usize>(RasterViewSize.x) +
               static_cast<usize>(RasterViewSize.x / 2);
    }

    // 픽셀이 보는 표면까지의 거리(cm)다. 빈 픽셀은 0이다.
    float DistanceAt(usize pixel) const noexcept {
        const float depth = platform::BitCast<float>(static_cast<uint32>(pixels[pixel] >> 32));
        return depth > 0.0f ? CullNearPlane / depth : 0.0f;
    }

    Allocator& allocator;
    CullScene cull;
    PolyteCullView view;
    Array<uint32> visible;
    Array<uint32> sections;
    Array<uint64> pixels;
    uint32 software = 0;
    uint32 hardware = 0;
};

// 반지름 radius인 구의 실루엣 안에 있는 빈 픽셀 수다.
uint32 CountRasterHoles(const RasterScene& scene, float distance, float radius) {
    const float halfWidth = static_cast<float>(RasterViewSize.x) * 0.5f;
    // 실루엣의 각은 asin(반지름 / 거리)이고 가로 화각의 반은 45도다.
    const float reach =
        halfWidth * radius / platform::PlatformMath::Sqrt(distance * distance - radius * radius);
    uint32 holes = 0;
    for (int32 y = 0; y < RasterViewSize.y; ++y) {
        for (int32 x = 0; x < RasterViewSize.x; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - halfWidth;
            const float dy =
                static_cast<float>(y) + 0.5f - static_cast<float>(RasterViewSize.y) * 0.5f;
            const usize pixel = static_cast<usize>(y) * static_cast<usize>(RasterViewSize.x) +
                                static_cast<usize>(x);
            holes += dx * dx + dy * dy < reach * reach && scene.pixels[pixel] == 0 ? 1u : 0u;
        }
    }

    return holes;
}

} // namespace

TEST(PolyteRasterReference_DrawsTheFrontOfTheSphere) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    for (const float distance : {250.0f, 500.0f, 2000.0f}) {
        scene.Look(distance, Vec3(1.0f, 1.0f, 1.0f));
        CHECK(scene.software + scene.hardware > 0);
        scene.Draw();
        CHECK(scene.Compare().IsMatch());
        CHECK(CountRasterHoles(scene, distance, 98.0f) == 0);
        CHECK(math::Abs(scene.DistanceAt(RasterScene::Center()) - (distance - 100.0f)) <
              distance * 0.01f);
    }
}

TEST(PolyteRasterReference_MirroredInstancesKeepTheirFront) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    scene.Look(500.0f, Vec3(-1.0f, 1.0f, 1.0f));
    scene.Draw();
    CHECK(scene.Compare().IsMatch());
    CHECK(math::Abs(scene.DistanceAt(RasterScene::Center()) - 400.0f) < 5.0f);

    // 플래그가 틀리면 구의 안쪽이 보인다.
    scene.cull.scene[GpuSceneCurrentPositionFloat4].w = 0.0f;
    CHECK(scene.Compare().wrongSurface > 0);
    scene.Draw();
    CHECK(math::Abs(scene.DistanceAt(RasterScene::Center()) - 600.0f) < 5.0f);
}

// 휜 자리에 그리고, 거울상으로 시작하는 곡선은 앞뒤를 뒤집는다.
TEST(PolyteRasterReference_DrawsBentMeshes) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    scene.Look(500.0f, Vec3(1.0f, 1.0f, 1.0f));
    const auto centerDistance = [&](const RenderSplineMeshDesc& spline) {
        scene.Bend(spline);
        scene.Draw();
        CHECK(scene.Compare().IsMatch());
        return scene.DistanceAt(RasterScene::Center());
    };
    RenderSplineMeshDesc spline = StraightSphereSpline();
    CHECK(math::Abs(centerDistance(spline) - 400.0f) < 5.0f);

    // 카메라 쪽으로 50 cm 옮긴다. 물체의 x축은 world의 (0.8, 0.6)이다.
    const Vec3 toward(-40.0f, 30.0f, 0.0f);
    spline.startPosition = spline.startPosition + toward;
    spline.endPosition = spline.endPosition + toward;
    CHECK(math::Abs(centerDistance(spline) - 350.0f) < 5.0f);

    // 단면이나 구간을 뒤집어도 바깥쪽이 보인다. 음수 배율과 함께면 다시 바로다.
    spline = StraightSphereSpline();
    spline.startScale = spline.endScale = Vec2(-1.0f, 1.0f);
    spline.polyteMaxStretch = 1.0f;
    CHECK(math::Abs(centerDistance(spline) - 400.0f) < 5.0f);
    scene.cull.scene[GpuSceneCurrentPositionFloat4].w =
        static_cast<float>(GpuSceneInstanceFlagNegativeDeterminant);
    CHECK(math::Abs(centerDistance(spline) - 600.0f) < 5.0f);
    scene.cull.scene[GpuSceneCurrentPositionFloat4].w = 0.0f;
    spline = StraightSphereSpline();
    spline.meshLow = 100.0f;
    spline.meshRange = -200.0f;
    CHECK(math::Abs(centerDistance(spline) - 400.0f) < 5.0f);

    // 고친 곡선은 예전 그림과 다르다.
    spline = BentSphereSpline();
    MeasureSphereSpline(spline);
    CHECK(centerDistance(spline) > 0.0f);
    scene.cull.Bend(StraightSphereSpline());
    CHECK(!scene.Compare().IsMatch());

    const PolyteRasterReferenceInputs whole = scene.Inputs();
    PolyteRasterReferenceInputs cut = whole;
    cut.instanceCustomData = whole.instanceCustomData.Left(whole.instanceCustomData.Size() - 1);
    CHECK(ComparePolyteRaster(cut, allocator, scene.pixels.View()).Error() ==
          ErrorCode::CorruptData);
}

TEST(PolyteRasterReference_CutsAtTheNearPlane) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    // 10 cm 앞의 평면이 구의 앞쪽을 반지름 4 cm로 자른다: 가운데는 뚫리고 둘레는 남는다.
    scene.Look(109.92f, Vec3(1.0f, 1.0f, 1.0f));
    scene.Draw();
    const PolyteRasterMismatch mismatch = scene.Compare();
    CHECK(mismatch.IsMatch());
    CHECK(scene.pixels[RasterScene::Center()] == 0);
    CHECK(mismatch.covered > scene.pixels.Size() / 4);
    CHECK(mismatch.covered < scene.pixels.Size());
}

TEST(PolyteRasterReference_FollowsTheSectionStates) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    scene.Look(500.0f, Vec3(1.0f, 1.0f, 1.0f));
    scene.Draw();
    const uint32 all = scene.Compare().covered;

    // 표의 두 번째 칸부터 이 인스턴스의 섹션이다.
    REQUIRE(scene.sections.TryResize(1 + RasterSections));
    scene.cull.scene[GpuSceneWorldOffsetFloat4].w = 2.0f;
    scene.sections[1] = polyte_layout::PolyteSectionHidden;
    CHECK(scene.Compare().wrongSurface > 0);
    scene.Draw();
    PolyteRasterMismatch mismatch = scene.Compare();
    CHECK(mismatch.IsMatch());
    CHECK(mismatch.covered < all);

    // 남은 섹션이 양면이면 뚫린 곳으로 안쪽이 보인다.
    const uint32 single = mismatch.covered;
    scene.sections[2] = polyte_layout::PolyteSectionTwoSided;
    CHECK(scene.Compare().missing > 0);
    scene.Draw();
    mismatch = scene.Compare();
    CHECK(mismatch.IsMatch());
    CHECK(mismatch.covered > single);

    scene.sections.Clear();
    CHECK(ComparePolyteRaster(scene.Inputs(), allocator, scene.pixels.View()).Error() ==
          ErrorCode::CorruptData);
}

// 그림자를 끈 섹션은 그림자를 그리는 cluster에서만 숨긴 섹션과 같다.
TEST(PolyteRasterReference_ShadowsSkipSectionsWithoutShadow) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    scene.Look(500.0f, Vec3(1.0f, 1.0f, 1.0f));
    REQUIRE(scene.sections.TryResize(1 + RasterSections));
    scene.cull.scene[GpuSceneWorldOffsetFloat4].w = 2.0f;
    scene.sections[1] = polyte_layout::PolyteSectionHidden;
    scene.Draw();
    const uint32 hidden = scene.Compare().covered;
    scene.sections[1] = polyte_layout::PolyteSectionNoShadow;
    scene.Draw();
    const PolyteRasterMismatch whole = scene.Compare();
    CHECK(whole.IsMatch() && whole.covered > hidden);

    // 같은 그림을 그림자의 것으로 보면 끈 섹션의 화소가 틀렸다.
    for (usize item = 0; item < scene.visible.Size(); item += polyte_layout::PolyteItemWords) {
        scene.visible[item] |= polyte_layout::PolyteDrawsShadow;
    }

    CHECK(!scene.Compare().IsMatch());
    scene.Draw();
    const PolyteRasterMismatch shadow = scene.Compare();
    CHECK(shadow.IsMatch() && shadow.covered == hidden);
}

TEST(PolyteRasterReference_FindsWrongPixels) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    scene.Look(500.0f, Vec3(1.0f, 1.0f, 1.0f));
    scene.Draw();
    const usize center = RasterScene::Center();
    const uint64 right = scene.pixels[center];
    REQUIRE(right != 0);

    scene.pixels[center] = 0;
    CHECK(scene.Compare().missing == 1);

    // 화면 밖 구석의 픽셀은 어떤 삼각형도 덮지 않는다.
    scene.pixels[center] = right;
    scene.pixels[0] = right;
    CHECK(scene.Compare().wrongSurface == 1);
    scene.pixels[0] = 0;

    // 깊이의 아래 bit 몇은 반올림이다. 1/1000이 다르면 틀렸다.
    const float depth = platform::BitCast<float>(static_cast<uint32>(right >> 32));
    const auto withDepth = [&](float value) {
        return uint64{platform::BitCast<uint32>(value)} << 32 | (right & 0xFFFFFFFFu);
    };
    scene.pixels[center] = withDepth(depth * 1.000001f);
    CHECK(scene.Compare().IsMatch());
    scene.pixels[center] = withDepth(depth * 1.001f);
    CHECK(scene.Compare().wrongDepth == 1);
    scene.pixels[center] = withDepth(depth * 0.999f);
    CHECK(scene.Compare().missing == 1);

    CHECK(ComparePolyteRaster(scene.Inputs(), allocator, scene.pixels.View().Left(10)).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(PolyteCullView_RasterModeSetsTheHardwareScale) {
    PolyteCullView view = MakeCullView(Vec3(0.0f, 0.0f, 0.0f));
    PolyteSettings settings;
    const auto scale = [&](PolyteRasterMode mode) {
        view.raster = mode;
        shader::ShaderFloat4 rows[PolyteCullViewRows];
        EncodePolyteCullView(view, settings, rows);
        return rows[polyte_layout::PolyteViewPreviousCameraHigh].w;
    };
    CHECK(scale(PolyteRasterMode::Software) == 0.0f);
    CHECK(scale(PolyteRasterMode::Auto) > 0.0f);
    CHECK(scale(PolyteRasterMode::Hardware) > scale(PolyteRasterMode::Auto) * 1.0e6f);
    // 끄면 고르던 view도 모두 하드웨어다.
    const float always = scale(PolyteRasterMode::Hardware);
    settings.computeRaster = false;
    CHECK(scale(PolyteRasterMode::Auto) == always);
}

TEST(PolyteCullReference_ComputeRasterCanBeTurnedOff) {
    SystemAllocator allocator;
    RasterScene scene(allocator);
    scene.Look(2000.0f, Vec3(1.0f, 1.0f, 1.0f));
    const auto countHardware = [&](bool compute, usize& all) {
        PolyteCullReferenceInputs inputs = scene.cull.Inputs(scene.view);
        inputs.settings.computeRaster = compute;
        Array<PolyteCullChoice> choices(allocator);
        CHECK(SelectPolyteClusters(inputs, choices));
        usize count = 0;
        for (const PolyteCullChoice& choice : choices) {
            count += choice.hardware == PolyteCullAnswer::Yes ? 1u : 0u;
        }

        all = choices.Size();
        return count;
    };
    usize all = 0;
    CHECK(countHardware(true, all) < all);
    CHECK(countHardware(false, all) == all && all != 0);
}
} // namespace polyte_raster_tests_file
