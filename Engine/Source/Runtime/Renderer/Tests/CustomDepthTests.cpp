#include <Core/Memory/SystemAllocator.h>
#include <Renderer/CustomDepth.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// custom depth·stencil의 CPU 규칙 시험이다(Docs/Design/Renderer 51.9.5절 PP6b — UE
// CustomDepthRendering.cpp).
using namespace rocks;

namespace custom_depth_tests_file {

namespace {

render::ViewDesc DepthView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(640, 360);
    desc.bufferSize = IntVec2(640, 368);
    desc.outputSize = IntVec2(640, 360);
    return desc;
}

bool SameMatrix(const shader::ShaderFloat4x4& left, const shader::ShaderFloat4x4& right) noexcept {
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            if (left.m[row][column] != right.m[row][column]) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

TEST(Renderer_CustomDepthSettingsAndOrder) {
    render::ViewCustomDepthSettings settings;
    CHECK(render::ValidateCustomDepthSettings(settings) == nullptr);
    CHECK(!render::CustomDepthWritesStencil(settings));
    // 기본(2)은 DBuffer decal이 있는 view만 base pass 앞이다.
    CHECK(render::CustomDepthBeforeBasePass(settings, true));
    CHECK(!render::CustomDepthBeforeBasePass(settings, false));
    settings.order = 0;
    CHECK(render::CustomDepthBeforeBasePass(settings, false));
    settings.order = 1;
    CHECK(!render::CustomDepthBeforeBasePass(settings, true));
    settings.mode = 2;
    CHECK(!render::CustomDepthWritesStencil(settings));
    settings.mode = 3;
    CHECK(render::CustomDepthWritesStencil(settings));

    render::ViewDesc desc = DepthView();
    desc.customDepthSettings = settings;
    auto view = render::MakeRenderView(desc);
    REQUIRE(view);
    CHECK(view.Value().customDepthSettings == settings);
    const int32 badModes[] = {-1, 4};
    for (const int32 mode : badModes) {
        desc.customDepthSettings = render::ViewCustomDepthSettings{};
        desc.customDepthSettings.mode = mode;
        CHECK(!render::MakeRenderView(desc));
    }

    desc.customDepthSettings = render::ViewCustomDepthSettings{};
    desc.customDepthSettings.order = 3;
    CHECK(!render::MakeRenderView(desc));
}

// Default는 보이는 픽셀에만, 나머지 mask는 깊이와 상관없이 그 bit에 쓴다.
TEST(Renderer_CustomDepthStencilStates) {
    graphics::DepthStencilState state = render::CustomDepthStencilState({});
    CHECK(state.depthTest && state.depthWrite && !state.stencilTest);
    CHECK(state.depthCompare == graphics::CompareFunction::GreaterEqual);

    for (uint32 index = 0; index < render::RenderStencilMaskCount; ++index) {
        const auto mask = static_cast<render::RenderStencilMask>(index);
        state = render::CustomDepthStencilState({true, mask});
        const uint32 bits = index < 2 ? 255u : 1u << (index - 2);
        CHECK(state.stencilTest && state.stencilWriteMask == bits);
        CHECK(state.back.pass == state.front.pass && state.back.depthFail == state.front.depthFail);
        CHECK(state.front.compare == graphics::CompareFunction::Always);
        CHECK(state.front.pass == graphics::StencilOperation::Replace);
        CHECK(state.front.depthFail == (index == 0 ? graphics::StencilOperation::Keep
                                                   : graphics::StencilOperation::Replace));
        CHECK(state.depthTest && state.depthWrite);
    }
}

// View 상수는 늘 1표본이고, jitter를 끈 TAA view만 jitter 없는 투영을 쓴다.
TEST(Renderer_CustomDepthViewConstants) {
    auto made = render::MakeRenderView(DepthView());
    REQUIRE(made);
    render::RenderView view = made.Value();
    view.temporalAA = true;
    // 시험은 투영 둘이 다르기만 하면 된다.
    view.viewToClip.At(2, 0) = view.viewToClipNoJitter.At(2, 0) + 0.25;
    render::ViewConstants scene;
    render::FillViewConstants(view, view, 1, scene);
    scene.msaaSampleCount = 4;

    render::ViewConstants constants;
    render::MakeCustomDepthViewConstants(view, scene, constants);
    CHECK(constants.msaaSampleCount == 1);
    CHECK(SameMatrix(constants.viewToClip, scene.viewToClip));

    view.customDepthSettings.temporalAaJitter = false;
    render::MakeCustomDepthViewConstants(view, scene, constants);
    CHECK(constants.msaaSampleCount == 1);
    CHECK(SameMatrix(constants.viewToClip, render::ToShaderMatrix(view.viewToClipNoJitter)));
    CHECK(!SameMatrix(constants.viewToClip, scene.viewToClip));
    CHECK(constants.temporalAaParams.x == 0.0f && constants.temporalAaParams.z == 0.0f);
    CHECK(constants.renderSize.x == scene.renderSize.x);

    view.temporalAA = false;
    render::MakeCustomDepthViewConstants(view, scene, constants);
    CHECK(SameMatrix(constants.viewToClip, scene.viewToClip));
}

} // namespace custom_depth_tests_file
