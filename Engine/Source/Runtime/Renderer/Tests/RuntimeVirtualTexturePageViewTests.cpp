#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RuntimeVirtualTexturePageView.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <TestSupport/Test.h>

// 페이지의 카메라와 머티리얼이 읽는 값의 시험이다(Docs/Design/VirtualTexture 6.1절).
using namespace rocks;
using namespace rocks::render;

namespace runtime_virtual_texture_page_view_tests_file {

bool Near(double left, double right, double tolerance = 1e-9) noexcept {
    return math::Abs(left - right) < tolerance;
}

// 800 × 400 × 50 cm이고 타일이 4 × 1이다. level 0의 페이지는 200 × 400 cm다.
RuntimeVirtualTextureShape ShapeOf(const Quatd& rotation, const Vec3d& scale) noexcept {
    RuntimeVirtualTextureShape shape;
    shape.localToWorld.translation = Vec3d(1.0e6, -2.0e6, 300.0);
    shape.localToWorld.rotation = rotation;
    shape.localToWorld.scale = scale;
    shape.layout.pool.tileSize = 128;
    shape.layout.pool.border = 4;
    shape.tiles = IntVec2(4, 1);
    shape.maxLevel = 2;
    return shape;
}

} // namespace runtime_virtual_texture_page_view_tests_file

using namespace runtime_virtual_texture_page_view_tests_file;

// 오른쪽이 U, 아래가 V이고 테두리의 끝이 화면의 끝이다. 깊이는 위에서 1, 아래에서 0에 가깝고 윗면과
// 아랫면도 잘리지 않는다. 기울이거나 뒤집은 볼륨, 볼륨 밖까지 나가는 페이지도 같다.
TEST(RuntimeVirtualTexturePageView_MapsThePageToTheViewport) {
    const Quatd turned = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.5);
    const RuntimeVirtualTextureShape shapes[] = {
        ShapeOf(Quatd::Identity(), Vec3d(800.0, 400.0, 50.0)),
        ShapeOf(turned, Vec3d(800.0, 400.0, 50.0)), ShapeOf(turned, Vec3d(-800.0, 400.0, 50.0)),
        ShapeOf(Quatd::Identity(), Vec3d(800.0, 400.0, 0.0))};
    for (const RuntimeVirtualTextureShape& shape : shapes) {
        const RuntimeVirtualTextureSpace space(shape.localToWorld);
        for (const VirtualTexturePage& page :
             {VirtualTexturePage{0, 2, 0}, VirtualTexturePage{2, 0, 0}}) {
            const RadiaCardView view =
                MakeRuntimeVirtualTexturePageView(shape, page, IntVec2(136, 272));
            CHECK(view.rect.x == 136 && view.rect.y == 272 && view.rect.width == 136 &&
                  view.rect.height == 136);
            const Box<double> area = space.PageBox(shape.tiles, shape.layout.pool, page);
            const Vec3d size = area.Size();
            for (uint32 corner = 0; corner < 8; ++corner) {
                const double u = (corner & 1u) != 0 ? 1.0 : 0.0;
                const double v = (corner & 2u) != 0 ? 1.0 : 0.0;
                const bool isTop = (corner & 4u) != 0;
                const Vec3d world = space.ToWorld(
                    Vec3d(area.min.x + size.x * u, area.min.y + size.y * v, isTop ? size.z : 0.0));
                const Vector4<double> clip = view.translatedWorldToClip.TransformVector4(
                    Vector4<double>::Point(world - view.cameraLocation));
                CHECK(Near(clip.x, 2.0 * u - 1.0, 1e-6) && Near(clip.y, 1.0 - 2.0 * v, 1e-6));
                CHECK(clip.w == 1.0);
                CHECK(clip.z > 0.0 && clip.z < 1.0 && (size.z == 0.0 || (clip.z > 0.5) == isTop));
                const Vec3d back =
                    view.clipToTranslatedWorld.TransformVector4(clip).Xyz() + view.cameraLocation;
                CHECK((back - world).Length() < 1e-6);
            }
        }
    }
}

TEST(RuntimeVirtualTexturePageView_ViewConstants) {
    const RuntimeVirtualTextureShape shape = ShapeOf(Quatd::Identity(), Vec3d(800.0, 400.0, 50.0));
    const RadiaCardView view =
        MakeRuntimeVirtualTexturePageView(shape, VirtualTexturePage{0, 1, 0}, IntVec2(136, 0));
    ViewConstants scene = {};
    scene.time = 7.0f;
    scene.msaaSampleCount = 4;
    scene.preExposure = 3.0f;
    ViewConstants constants;
    MakeRuntimeVirtualTexturePageViewConstants(view, IntVec2(544, 272), scene, constants);
    CHECK(constants.time == 7.0f && constants.msaaSampleCount == 1);
    CHECK(constants.preExposure == 1.0f && constants.oneOverPreExposure == 1.0f);
    CHECK(constants.viewRectMin.x == 136.0f && constants.viewRectMin.y == 0.0f);
    CHECK(constants.renderSize.x == 136.0f && constants.renderSize.y == 136.0f);
    CHECK(constants.invBufferSize.x == 1.0f / 544.0f && constants.invBufferSize.y == 1.0f / 272.0f);
    CHECK((constants.viewFlags & ViewFlagMirrored) == 0);
}

// 화면의 감는 방향이 뒤집히는 볼륨만 거울 view다. 양면 머티리얼의 법선이 뒤집히지 않는다.
TEST(RuntimeVirtualTexturePageView_MirroredVolumesAreMirroredViews) {
    const Quatd turned = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.5);
    for (const Vec3d& scale :
         {Vec3d(800.0, 400.0, 50.0), Vec3d(-800.0, 400.0, 50.0), Vec3d(-800.0, -400.0, 50.0),
          Vec3d(800.0, 400.0, -50.0), Vec3d(-800.0, -400.0, -50.0)}) {
        const RuntimeVirtualTextureShape shape = ShapeOf(turned, scale);
        ViewConstants constants;
        MakeRuntimeVirtualTexturePageViewConstants(
            MakeRuntimeVirtualTexturePageView(shape, VirtualTexturePage{0, 0, 0}, IntVec2(0, 0)),
            IntVec2(136, 136), ViewConstants{}, constants);
        CHECK(((constants.viewFlags & ViewFlagMirrored) != 0) ==
              (scale.x * scale.y * scale.z < 0.0));
    }
}

TEST(RuntimeVirtualTexturePageView_PassConstants) {
    RuntimeVirtualTextureShape shape = ShapeOf(Quatd::Identity(), Vec3d(800.0, 400.0, 50.0));
    shape.values.customMaterialData = Vec4(1.0f, 2.0f, 3.0f, 4.0f);
    const RuntimeVirtualTexturePassConstants fine =
        MakeRuntimeVirtualTexturePassConstants(shape, VirtualTexturePage{0, 0, 0});
    CHECK(fine.runtimeVirtualTextureCustomData.x == 1.0f &&
          fine.runtimeVirtualTextureCustomData.w == 4.0f);
    // 테두리를 빼면 200 × 400 cm를 128 texel로 나눈다.
    CHECK(Near(fine.runtimeVirtualTexturePage.x, 1.5625, 1e-6) &&
          Near(fine.runtimeVirtualTexturePage.y, 3.125, 1e-6));
    CHECK(fine.runtimeVirtualTexturePage.z == 0.0f && fine.runtimeVirtualTexturePage.w == 2.0f);
    CHECK(fine.runtimeVirtualTextureHeight.y == 300.0f &&
          Near(fine.runtimeVirtualTextureHeight.x, 0.02, 1e-6));
    const RuntimeVirtualTexturePassConstants coarse =
        MakeRuntimeVirtualTexturePassConstants(shape, VirtualTexturePage{2, 0, 0});
    CHECK(Near(coarse.runtimeVirtualTexturePage.x, 6.25, 1e-6) &&
          coarse.runtimeVirtualTexturePage.z == 2.0f);

    // 두께가 없으면 범위를 1 cm로 본다.
    shape.localToWorld.scale.z = 0.0;
    CHECK(MakeRuntimeVirtualTexturePassConstants(shape, VirtualTexturePage{0, 0, 0})
              .runtimeVirtualTextureHeight.x == 1.0f);
}

// 높이의 범위는 볼륨의 모서리 여덟을 감싼다.
TEST(RuntimeVirtualTextureSpace_WorldHeight) {
    for (const double angle : {0.0, 0.5, -0.5, 3.0}) {
        for (const double depth : {50.0, -50.0}) {
            const RuntimeVirtualTextureShape shape = ShapeOf(
                Quatd::FromUnitAxisAngle(Vec3d::UnitX(), angle), Vec3d(800.0, 400.0, depth));
            double lowest = 1e30;
            double highest = -1e30;
            for (uint32 corner = 0; corner < 8; ++corner) {
                const double z = shape.localToWorld
                                     .TransformPoint(Vec3d((corner & 1u) != 0 ? 1.0 : 0.0,
                                                           (corner & 2u) != 0 ? 1.0 : 0.0,
                                                           (corner & 4u) != 0 ? 1.0 : 0.0))
                                     .z;
                lowest = math::Min(lowest, z);
                highest = math::Max(highest, z);
            }

            const RuntimeVirtualTextureSpace::HeightRange range =
                RuntimeVirtualTextureSpace(shape.localToWorld).WorldHeight();
            CHECK(Near(range.lowest, lowest, 1e-6) &&
                  Near(range.lowest + range.size, highest, 1e-6));
        }
    }
}
