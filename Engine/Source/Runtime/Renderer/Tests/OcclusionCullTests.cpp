#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Renderer/OcclusionCull.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <TestSupport/Test.h>

// RS4a HZB occlusion 판정 CPU 참조 시험이다(Docs/Design/Renderer 27.3절 — UE NaniteHZBCull.ush
// BoxCullFrustum·GetScreenRect·MipLevelForRect·IsVisibleHZB): mip 선택 경계, 원근·직교 상자, 근평면
// 걸침·근원평면 밖·픽셀 중심을 덮지 않는 사각형은 보임, HZB 4×4 최솟값, fp16 올림.
using namespace rocks;

namespace occlusion_cull_tests_file {

using render::OcclusionBox;
using render::OcclusionScreenRect;

namespace {

constexpr IntVec2 RenderSize(256, 128);

// 모든 texel이 같은 깊이인 HZB다(크기는 렌더러 규칙 — HzbSizeFor·HzbMipCountFor).
class ConstantHzb final : public render::OcclusionHzbSource {
public:
    explicit ConstantHzb(float value, IntVec2 renderSize = RenderSize) noexcept
        : depth(value), size(render::HzbSizeFor(renderSize)),
          mips(render::HzbMipCountFor(render::HzbSizeFor(renderSize))) {
    }

    uint32 MipCount() const noexcept override {
        return mips;
    }

    IntVec2 MipSize(uint32 mip) const noexcept override {
        return IntVec2(size.x >> mip > 0 ? size.x >> mip : 1,
                       size.y >> mip > 0 ? size.y >> mip : 1);
    }

    float Depth(uint32, int32, int32) const noexcept override {
        return depth;
    }

    float depth;
    IntVec2 size;
    uint32 mips;
};

// mip 0의 한 texel만 다른 깊이인 HZB다(4×4 표본 범위 확인).
class SpotHzb final : public render::OcclusionHzbSource {
public:
    uint32 MipCount() const noexcept override {
        return 1;
    }

    IntVec2 MipSize(uint32) const noexcept override {
        return IntVec2(16, 16);
    }

    float Depth(uint32, int32 x, int32 y) const noexcept override {
        return x == 5 && y == 5 ? 0.0f : 1.0f;
    }
};

render::RenderView MakeView(render::ViewProjection projection) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = RenderSize;
    desc.bufferSize = RenderSize;
    desc.projection = projection;
    desc.orthoWidth = 1000.0;
    return render::MakeRenderView(desc).Value();
}

OcclusionBox Cull(const render::RenderView& view, const Vec3d& at, double half) noexcept {
    return render::OcclusionBoxCull(Vec3d(0.0, 0.0, 0.0), Vec3d(half, half, half),
                                    Mat4d::Translation(at), view.translatedWorldToClip,
                                    view.viewToClip,
                                    view.projection == render::ViewProjection::Orthographic);
}

} // namespace

// UE MipLevelForRect(발자국 4): 차의 최고 비트 − 1, 정렬 뒤 발자국을 넘으면 한 단 위.
TEST(OcclusionCull_MipLevelForRectMatchesUe) {
    const auto level = [](int32 from, int32 to) noexcept {
        return render::OcclusionMipLevelForRect(IntVec2(from, from), IntVec2(to, to),
                                                render::OcclusionFootprintPixels);
    };
    CHECK(level(0, 0) == 0);
    CHECK(level(0, 3) == 0);
    CHECK(level(0, 4) == 1);
    CHECK(level(1, 4) == 0);
    CHECK(level(3, 7) == 1);
    // 차 7 → 1단이지만 (8 >> 1) − (1 >> 1) = 4 > 3이라 2단이다.
    CHECK(level(1, 8) == 2);
    CHECK(render::OcclusionMipLevelForRect(IntVec2(0, 0), IntVec2(3, 9),
                                           render::OcclusionFootprintPixels) == 2);
}

// 원근 상자: 앞 상자는 근원평면 사이이고 HZB가 앞에 있으면 가리고 뒤에 있거나 비었으면 보인다.
// 카메라를 감싸면 근평면 걸침, 뒤에 있으면 근원평면 밖 — 둘 다 HZB와 무관하게 보임이다.
TEST(OcclusionCull_PerspectiveBoxAgainstHzb) {
    const render::RenderView view = MakeView(render::ViewProjection::Perspective);
    const OcclusionBox front = Cull(view, Vec3d(500.0, 0.0, 0.0), 50.0);
    REQUIRE(front.visible && !front.crossesNearPlane);
    CHECK(front.rectMin.x > -1.0 && front.rectMax.x < 1.0 && front.rectMin.x < front.rectMax.x);
    // 가장 가까운 면(x = 450)의 reversed-Z 깊이 near/450이 rectMax.z다.
    CHECK(math::Abs(front.rectMax.z - 10.0 / 450.0) < 1e-9);
    CHECK(!render::IsVisibleOcclusion(front, RenderSize, ConstantHzb(10.0f / 200.0f)));
    CHECK(render::IsVisibleOcclusion(front, RenderSize, ConstantHzb(10.0f / 1000.0f)));
    CHECK(render::IsVisibleOcclusion(front, RenderSize, ConstantHzb(0.0f)));

    const OcclusionBox around = Cull(view, Vec3d(0.0, 0.0, 0.0), 50.0);
    CHECK(around.crossesNearPlane);
    CHECK(render::IsVisibleOcclusion(around, RenderSize, ConstantHzb(1.0f)));

    const OcclusionBox behind = Cull(view, Vec3d(-500.0, 0.0, 0.0), 50.0);
    CHECK(!behind.visible);
    CHECK(render::IsVisibleOcclusion(behind, RenderSize, ConstantHzb(1.0f)));
}

// 직교 상자: 깊이는 선형이고 같은 HZB 판정이다.
TEST(OcclusionCull_OrthographicBoxAgainstHzb) {
    const render::RenderView view = MakeView(render::ViewProjection::Orthographic);
    const OcclusionBox box = Cull(view, Vec3d(500.0, 0.0, 0.0), 50.0);
    REQUIRE(box.visible && !box.crossesNearPlane);
    CHECK(box.rectMin.z < box.rectMax.z && box.rectMax.z < 1.0 && box.rectMin.z > 0.0);
    CHECK(math::Abs((box.rectMax.x - box.rectMin.x) - 100.0 / 500.0) < 1e-9);
    const float closer = static_cast<float>(box.rectMax.z) + 0.01f;
    const float farther = static_cast<float>(box.rectMin.z) - 0.01f;
    CHECK(!render::IsVisibleOcclusion(box, RenderSize, ConstantHzb(closer)));
    CHECK(render::IsVisibleOcclusion(box, RenderSize, ConstantHzb(farther)));
}

// 판정 사각형(view 상대): NDC 전체는 픽셀 [0, 크기 − 1], 픽셀 중심을 덮지 않는 상자는 겹침 없음이고
// 보임이다. 피라미드 밖 mip은 보임이다. 4×4 최솟값은 사각형 texel만 본다.
TEST(OcclusionCull_ScreenRectAndMinDepth) {
    OcclusionBox full;
    full.rectMin = Vec3d(-1.0, -1.0, 0.1);
    full.rectMax = Vec3d(1.0, 1.0, 0.2);
    full.visible = true;
    const OcclusionScreenRect whole = render::OcclusionScreenRectFor(full, RenderSize);
    CHECK(whole.overlapsPixelCenter);
    CHECK(whole.pixelMin == IntVec2(0, 0) && whole.pixelMax == IntVec2(255, 127));
    // 화면 전체 사각형의 mip은 피라미드(mip 1개짜리 HZB) 밖이라 HZB와 무관하게 보임이다.
    CHECK(whole.level > 0);
    CHECK(render::IsVisibleOcclusion(full, RenderSize, SpotHzb()));

    // x 픽셀 3.6–3.9(중심 3.5를 덮지 않는다).
    OcclusionBox sliver = full;
    sliver.rectMin.x = 3.6 / RenderSize.x * 2.0 - 1.0;
    sliver.rectMax.x = 3.9 / RenderSize.x * 2.0 - 1.0;
    const OcclusionScreenRect thin = render::OcclusionScreenRectFor(sliver, RenderSize);
    CHECK(!thin.overlapsPixelCenter);
    CHECK(render::IsVisibleOcclusion(sliver, RenderSize, ConstantHzb(1.0f)));

    OcclusionScreenRect rect;
    rect.level = 0;
    rect.texelMin = IntVec2(0, 0);
    rect.texelMax = IntVec2(3, 3);
    CHECK(render::OcclusionMinHzbDepth(rect, SpotHzb()) == 1.0f);
    rect.texelMin = IntVec2(4, 4);
    rect.texelMax = IntVec2(7, 7);
    CHECK(render::OcclusionMinHzbDepth(rect, SpotHzb()) == 0.0f);
    // 한 texel 폭이면 그 texel만 본다(min(시작 + i, 끝)).
    rect.texelMin = IntVec2(6, 6);
    rect.texelMax = IntVec2(6, 6);
    CHECK(render::OcclusionMinHzbDepth(rect, SpotHzb()) == 1.0f);
}

// fp16 올림: 표현되는 값은 그대로, 아니면 다음 fp16 값(≥ 입력)이다.
TEST(OcclusionCull_RoundUpF16) {
    CHECK(render::OcclusionRoundUpF16(0.5f) == 0.5f);
    CHECK(render::OcclusionRoundUpF16(0.0f) == 0.0f);
    const float value = 10.0f / 450.0f;
    const float rounded = render::OcclusionRoundUpF16(value);
    CHECK(rounded >= value && rounded - value < value * 1e-3f);
    CHECK(render::OcclusionRoundUpF16(rounded) == rounded);
}

} // namespace occlusion_cull_tests_file
