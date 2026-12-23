#include "UiRenderTestBench.h"

#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiDistanceFieldConstants.h>
#include <UiRender/UiShaderTypes.h>

// 거리장 글자 셰이더 상수와 셰이더 등록 시험이다(Docs/Design/UiToolkit 49.2절 UO1a — UE
// ElementBatcher 3586–3599행). params는 (0.5 × pixelSpread, 0.5 × pixelSpread, bias, emSpread),
// params2.x는 MTSDF면 1이다.

namespace rocks::ui {

namespace distance_field_constants_file {

constexpr float PixelSpread = 8;
constexpr float HalfPixelSpread = 4;
constexpr float EmSpread = 0.25f;
constexpr float Bias = 0.6f;
constexpr float EmSize = 16;

const shader::ShaderTypeDesc* FindUiType(const shader::ShaderTypeName& name) noexcept {
    for (const shader::ShaderTypeDesc* type : UiShaderTypes()) {
        if (type->nameHash == name.hash) {
            return type;
        }
    }

    return nullptr;
}

} // namespace distance_field_constants_file

TEST(UiRender_DistanceFieldConstantsCarrySpreadBiasAndChannel) {
    const Vec4 screen{0.5f, -0.25f, -1, 1};
    DrawCommand command;
    command.distanceField.mode = PaintDistanceFieldMode::Sdf;
    command.distanceField.pixelSpread = distance_field_constants_file::PixelSpread;
    command.distanceField.emSpread = distance_field_constants_file::EmSpread;
    command.distanceField.bias = distance_field_constants_file::Bias;
    command.distanceField.emSize = distance_field_constants_file::EmSize;
    const UiDistanceFieldConstants single = MakeUiDistanceFieldConstants(screen, command);
    const Vec4 expectedParams{distance_field_constants_file::HalfPixelSpread,
                              distance_field_constants_file::HalfPixelSpread,
                              distance_field_constants_file::Bias,
                              distance_field_constants_file::EmSpread};
    CHECK((single.screen == screen));
    CHECK((single.params == expectedParams));
    // 한 채널 거리장(R8 페이지)은 r을 읽는다.
    CHECK((single.params2 == Vec4{}));

    // MTSDF는 Sdf 모드(둥근 외곽선)에서 실제 거리 채널 a를 읽는다.
    command.distanceField.multichannel = true;
    const UiDistanceFieldConstants multi = MakeUiDistanceFieldConstants(screen, command);
    const Vec4 alphaChannel{1, 0, 0, 0};
    CHECK((multi.params == expectedParams));
    CHECK((multi.params2 == alphaChannel));
    CHECK(sizeof(UiDistanceFieldConstants) == UiDistanceFieldConstantBytes);
}

TEST(UiRender_DistanceFieldShaderTypesAreRegistered) {
    const shader::ShaderTypeDesc* vertex =
        distance_field_constants_file::FindUiType(UiDistanceFieldTextVertexType);
    const shader::ShaderTypeDesc* sdf =
        distance_field_constants_file::FindUiType(UiSdfTextPixelType);
    const shader::ShaderTypeDesc* msdf =
        distance_field_constants_file::FindUiType(UiMsdfTextPixelType);
    REQUIRE(vertex != nullptr);
    REQUIRE(sdf != nullptr);
    REQUIRE(msdf != nullptr);
    const StringView path = "/Engine/Private/Ui/UiDistanceFieldText.rsf";
    CHECK(vertex->sourcePath == path && sdf->sourcePath == path && msdf->sourcePath == path);
    CHECK(vertex->stage == shader::ShaderStageVertex);
    CHECK(sdf->stage == shader::ShaderStagePixel && msdf->stage == shader::ShaderStagePixel);
    CHECK(sdf->entryPoint == StringView("UiSdfTextPixel"));
    CHECK(msdf->entryPoint == StringView("UiMsdfTextPixel"));
}

// 한 채널 거리장은 비트맵 글리프와 같은 AlphaMask 읽기 페이지(R8)에 있다. 렌더러는 읽기 방식이
// 아니라 명령의 거리장 모드로 거리장 셰이더를 고른다: 거리장 명령만 거리장 상수(48 byte)를 묶고,
// Sdf와 Msdf는 다른 pipeline이다(렌더러는 같은 pipeline을 다시 묶지 않으므로 둘 사이에
// SetPipeline이 있어야 한다).
TEST(UiRender_DistanceFieldCommandsPickTheDistanceFieldPipeline) {
    testing::LaneBench bench;
    testing::UiShaderRegistry types(bench.allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(shaders.ready);
    REQUIRE(bench.Start());
    REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::LinearWindow));
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        // 기록 장치는 OS 창을 보지 않는다(null이 아니기만 하면 된다).
        int fakeNativeWindow = 0;
        UiWindowSurfaceDesc windowDesc;
        windowDesc.nativeWindow = &fakeNativeWindow;
        windowDesc.width = 32;
        windowDesc.height = 16;
        auto surface = renderer.CreateWindowSurface(windowDesc);
        auto page = renderer.CreateRenderTarget(16, 16, UiTextureSampling::AlphaMask);
        REQUIRE(surface && page);
        REQUIRE(bench.Settle());

        // 같은 페이지의 비트맵 글리프 하나, Sdf 글리프 하나, Msdf 글리프 하나다.
        PaintList list(bench.allocator);
        PaintBox bitmap{Geometry::Root({4, 4}, {}), {1, 1, 1, 1}, 0};
        bitmap.resource = page.Value();
        REQUIRE(list.TryAddBox(bitmap));
        PaintBox sdf = bitmap;
        sdf.geometry = Geometry::Root({4, 4}, {1, 0, 0, 1, 8, 0});
        sdf.distanceField.mode = PaintDistanceFieldMode::Sdf;
        sdf.distanceField.pixelSpread = distance_field_constants_file::PixelSpread;
        sdf.distanceField.emSpread = distance_field_constants_file::EmSpread;
        sdf.distanceField.bias = distance_field_constants_file::Bias;
        sdf.distanceField.emSize = distance_field_constants_file::EmSize;
        REQUIRE(list.TryAddBox(sdf));
        PaintBox msdf = sdf;
        msdf.geometry = Geometry::Root({4, 4}, {1, 0, 0, 1, 16, 0});
        msdf.distanceField.mode = PaintDistanceFieldMode::Msdf;
        msdf.distanceField.multichannel = true;
        REQUIRE(list.TryAddBox(msdf));
        DrawBatch batch(bench.allocator);
        REQUIRE(batch.Build(list));
        REQUIRE(batch.Commands().Size() == 3);
        UiDrawBuffer buffer(bench.allocator);
        REQUIRE(buffer.AddWindow(surface.Value(), 32, 16, {0, 0, 0, 1}, batch));
        REQUIRE(renderer.DrawWindows(buffer));
        REQUIRE(bench.Settle());
        CHECK(bench.device.ValidationErrorCount() == 0);

        usize fieldConstants = 0;
        usize draws = 0;
        bool switchedBetweenFields = false;
        for (const testing::RecordingDevice::Call& call : bench.device.Calls()) {
            if (call.op == testing::RecordingDevice::Op::SetDrawConstants &&
                (call.value >> 32) == UiDistanceFieldConstantBytes) {
                ++fieldConstants;
            } else if (call.op == testing::RecordingDevice::Op::SetPipeline &&
                       fieldConstants == 1) {
                switchedBetweenFields = true;
            }

            draws += call.op == testing::RecordingDevice::Op::DrawIndexed ? 1 : 0;
        }

        CHECK(fieldConstants == 2);
        CHECK(switchedBetweenFields);
        CHECK(draws >= 3);
        renderer.ReleaseTexture(page.Value());
        REQUIRE(renderer.DestroyWindowSurface(surface.Value()));
    }

    REQUIRE(bench.Settle());
    bench.laneRenderer.Close(bench.device);
    REQUIRE(bench.lane.Shutdown());
}

} // namespace rocks::ui
