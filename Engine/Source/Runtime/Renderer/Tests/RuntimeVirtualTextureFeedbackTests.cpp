#include "../Private/RendererMaterialDraw.h"
#include "../../RenderBase/Tests/CapturedLogs.h"
#include "RuntimeVirtualTextureTestBench.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/DeviceCaps.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <Renderer/RuntimeVirtualTextureFeedback.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 머티리얼 pass가 피드백을 적는 자리의 시험이다(Docs/Design/VirtualTexture 7.8절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::virtual_texture_test;

namespace runtime_virtual_texture_feedback_tests_file {

using testing::RecordingDevice;

TraceScopeName DrawName("RuntimeVirtualTextureFeedbackTests.Draw");
TraceScopeName WriteName("RuntimeVirtualTextureFeedbackTests.Write");

bool SameTarget(const RuntimeVirtualTextureFeedbackTarget& left,
                const RuntimeVirtualTextureFeedbackTarget& right) noexcept {
    return left.texture == right.texture && left.board == right.board &&
           left.constants == right.constants;
}

graphics::DeviceCaps DeviceWith(bool pixelStores, uint32 storageImages) noexcept {
    graphics::DeviceCaps caps;
    caps.features.pixelStores = pixelStores;
    caps.limits.pixel.storageImages = storageImages;
    return caps;
}

// 장치나 자리가 모자라면 적지 않는 퍼뮤테이션으로 그린다.
TEST(RuntimeVirtualTextureFeedback_WritesWhenThePassHasRoom) {
    shader::ShaderFormatFacts format;
    format.features = shader::ShaderFeaturePixelStorage;
    material::MaterialShaderTraitsFixed traits;
    CHECK(!WritesVirtualTextureFeedback(DeviceWith(true, 8), traits, format, 0));
    traits.usesVirtualTexture = true;
    CHECK(WritesVirtualTextureFeedback(DeviceWith(true, 8), traits, format, 0));
    CHECK(WritesVirtualTextureFeedback(DeviceWith(true, 1), traits, format, 0));
    CHECK(!WritesVirtualTextureFeedback(DeviceWith(true, 1), traits, format, 1));
    CHECK(WritesVirtualTextureFeedback(DeviceWith(true, 2), traits, format, 1));
    CHECK(!WritesVirtualTextureFeedback(DeviceWith(false, 8), traits, format, 0));
    // 색 대상과 상한을 나눠 갖는 장치다.
    format.limits.renderTargets = 4;
    graphics::DeviceCaps shared = DeviceWith(true, 8);
    CHECK(WritesVirtualTextureFeedback(shared, traits, format, 1));
    shared.limits.pixelOutputs = 5;
    CHECK(WritesVirtualTextureFeedback(shared, traits, format, 0));
    CHECK(!WritesVirtualTextureFeedback(shared, traits, format, 1));
    shared.limits.pixelOutputs = 4;
    CHECK(!WritesVirtualTextureFeedback(shared, traits, format, 0));
    CHECK(
        !WritesVirtualTextureFeedback(DeviceWith(true, 8), traits, shader::ShaderFormatFacts{}, 0));
}

TEST(RuntimeVirtualTextureFeedback_MaskedMaterialsNeedTheDepthPass) {
    shader::ShaderFormatFacts format;
    format.features = shader::ShaderFeaturePixelStorage;
    material::MaterialShaderTraitsFixed traits;
    traits.usesVirtualTexture = true;
    const graphics::DeviceCaps caps = DeviceWith(true, 8);
    CHECK(!VirtualTextureFeedbackNeedsDepthPass(caps, traits, format));
    traits.usesOpacityMask = true;
    CHECK(VirtualTextureFeedbackNeedsDepthPass(caps, traits, format));
    // 적지 않는 셰이더는 시험을 앞당기지 않는다.
    CHECK(!VirtualTextureFeedbackNeedsDepthPass(DeviceWith(false, 0), traits, format));
    traits.usesPdo = true;
    CHECK(!VirtualTextureFeedbackNeedsDepthPass(caps, traits, format));
    traits.usesPdo = false;
    traits.usesVirtualTexture = false;
    CHECK(!VirtualTextureFeedbackNeedsDepthPass(caps, traits, format));
}

// 판이 없어도 묶을 것은 있고, 그래프마다 한 벌만 만든다.
TEST(RuntimeVirtualTextureFeedback_IsEmptyWithoutABoard) {
    Bench bench;
    RuntimeVirtualTextureFeedback feedback;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    const IntVec2 sizes[] = {IntVec2(64, 32)};
    for (uint32 round = 0; round < 2; ++round) {
        // 첫 그래프에만 텍스처를 많이 둔다. 앞 그래프의 핸들이 남으면 둘째 그래프에는 없는
        // 번호라 pass가 실패한다.
        const uint32 fillers = round == 0 ? 64u : 0u;
        REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
            graphics::TextureDesc fillerDesc;
            fillerDesc.width = 1;
            fillerDesc.height = 1;
            fillerDesc.format = graphics::PixelFormat::RGBA8Unorm;
            fillerDesc.usage =
                graphics::TextureUsage::Storage | graphics::TextureUsage::RenderTarget;
            for (uint32 index = 0; index < fillers; ++index) {
                REQUIRE(frame.graph.CreateTexture(fillerDesc, "FeedbackTestFiller"));
            }

            feedback.BeginGraph(frame.number);
            auto closed = feedback.Current(frame.graph);
            REQUIRE(closed);
            auto color = frame.graph.CreateTexture(fillerDesc, "FeedbackTestColor");
            REQUIRE(color);
            GraphPassAccesses accesses(frame.graph);
            accesses.RenderTarget(color.Value(), GraphLoadAction::Clear, graphics::ClearColor{})
                .TextureView(closed.Value().board, graphics::ResourceAccess::UavGraphics);
            REQUIRE(frame.graph.AddPass(WriteName, GraphPassKind::Raster,
                                        GraphPassFlags::HasSideEffects, accesses,
                                        [](GraphPassContext&) noexcept {}));
            CHECK(!closed.Value().isWritten);
            CHECK(!closed.Value().board.IsNull() && !closed.Value().constants.IsNull());

            // 다른 장면에는 가상 텍스처가 없다.
            feedback.OpenScene(frame, SecondScene, sizes, bench.textures);
            feedback.SelectView(0);
            auto other = feedback.Current(frame.graph);
            REQUIRE(other);
            CHECK(!other.Value().isWritten && SameTarget(other.Value(), closed.Value()));

            // 고른 view가 없으면 적지 않는다.
            feedback.OpenScene(frame, FirstScene, sizes, bench.textures);
            auto unselected = feedback.Current(frame.graph);
            REQUIRE(unselected);
            CHECK(!unselected.Value().isWritten);
            CHECK(SameTarget(unselected.Value(), closed.Value()));
            feedback.CloseScene();
        }));
    }

    CHECK(bench.graphs.device.ValidationErrorCount() == 0);
}

TEST(RuntimeVirtualTextureFeedback_GivesTheBoardToEachView) {
    Bench bench;
    RuntimeVirtualTextureFeedback feedback;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
        feedback.BeginGraph(frame.number);
        const IntVec2 sizes[] = {IntVec2(64, 32), IntVec2(0, 0), IntVec2(32, 32)};
        feedback.OpenScene(frame, FirstScene, sizes, bench.textures);
        feedback.SelectView(0);
        auto first = feedback.Current(frame.graph);
        feedback.SelectView(0);
        auto again = feedback.Current(frame.graph);
        feedback.SelectView(1);
        auto skipped = feedback.Current(frame.graph);
        feedback.SelectView(2);
        auto third = feedback.Current(frame.graph);
        feedback.SelectView(3);
        auto outside = feedback.Current(frame.graph);
        feedback.SelectNone();
        auto none = feedback.Current(frame.graph);
        REQUIRE(first && again && skipped && third && outside && none);
        CHECK(first.Value().isWritten && third.Value().isWritten);
        CHECK(SameTarget(first.Value(), again.Value()));
        // 판은 하나이고 상수가 view마다 다르다.
        CHECK(first.Value().texture == third.Value().texture);
        CHECK(!(first.Value().constants == third.Value().constants));
        CHECK(!skipped.Value().isWritten && !outside.Value().isWritten);
        CHECK(!none.Value().isWritten);
        CHECK(SameTarget(skipped.Value(), none.Value()));
        feedback.CloseScene();
    }));
    CHECK(bench.graphs.device.ValidationErrorCount() == 0);
}

// 피드백 자리가 있는 그리기만 판과 상수를 묶는다.
TEST(RuntimeVirtualTextureFeedback_BindsWithTheMaterial) {
    CHECK(MeshPassBindingNames().writableTextures[VirtualTextureFeedbackSlot] ==
          StringView(VirtualTextureFeedbackBoardName));
    CHECK(PolyteMeshPassBindingNames().writableTextures[VirtualTextureFeedbackSlot] ==
          StringView(VirtualTextureFeedbackBoardName));

    Bench bench;
    RuntimeVirtualTextureFeedback feedback;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    using Op = RecordingDevice::Op;
    usize written = 0;
    usize blocks = 0;
    bool isBound = false;
    REQUIRE(bench.Frame([&](const SceneGpuFrame& frame) noexcept {
        feedback.BeginGraph(frame.number);
        const IntVec2 sizes[] = {IntVec2(64, 32)};
        feedback.OpenScene(frame, FirstScene, sizes, bench.textures);
        feedback.SelectView(0);
        auto target = feedback.Current(frame.graph);
        REQUIRE(target);
        feedback.CloseScene();

        graphics::TextureDesc colorDesc;
        colorDesc.width = 64;
        colorDesc.height = 32;
        colorDesc.format = graphics::PixelFormat::RGBA8Unorm;
        colorDesc.usage = graphics::TextureUsage::RenderTarget;
        auto color = frame.graph.CreateTexture(colorDesc, "FeedbackTestColor");
        auto* draw = frame.graph.Arena().TryNew<MaterialDraw>().Value();
        REQUIRE(color && draw != nullptr);
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            draw->constantSlots[stage] = NoMaterialBindingSlot;
            draw->sharedWrapSlots[stage] = NoMaterialBindingSlot;
            draw->sharedClampSlots[stage] = NoMaterialBindingSlot;
        }

        auto* silent = frame.graph.Arena().TryNew<MaterialDraw>(*draw).Value();
        REQUIRE(silent != nullptr);
        draw->feedbackConstantsSlot = 5;
        draw->feedbackBoard = target.Value().board;
        draw->feedbackConstants = target.Value().constants;
        GraphPassAccesses accesses(frame.graph);
        accesses.RenderTarget(color.Value(), GraphLoadAction::Clear, graphics::ClearColor{})
            .TextureView(target.Value().board, graphics::ResourceAccess::UavGraphics);
        testing::GraphBench* const graphs = &bench.graphs;
        REQUIRE(frame.graph.AddPass(
            DrawName, GraphPassKind::Raster, GraphPassFlags::HasSideEffects, accesses,
            [=, &written, &blocks, &isBound](GraphPassContext& pass) noexcept {
                const usize writesBefore = graphs->Count(Op::SetWritableTexture);
                const usize blocksBefore = graphs->Count(Op::SetConstantBuffer);
                isBound = BindMaterial(pass, *silent) &&
                          graphs->Count(Op::SetWritableTexture) == writesBefore &&
                          graphs->Count(Op::SetConstantBuffer) == blocksBefore &&
                          BindMaterial(pass, *draw);
                written = graphs->Count(Op::SetWritableTexture) - writesBefore;
                blocks = graphs->Count(Op::SetConstantBuffer) - blocksBefore;
            }));
    }));
    CHECK(isBound);
    CHECK(written == 1);
    CHECK(blocks == 1);
    CHECK(bench.graphs.device.ValidationErrorCount() == 0);
}

// 판을 만들지 못한 장면은 적지 않고, 이어지는 실패는 한 번만 알린다.
TEST(RuntimeVirtualTextureFeedback_ReportsAFailedBoardOnce) {
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    Bench bench;
    RuntimeVirtualTextureFeedback feedback;
    REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
    constexpr char Message[] = "The virtual texture feedback of scene {Scene} could not be "
                               "prepared ({Error}); its virtual textures load no new pages until "
                               "it can";
    const auto runFrame = [&](bool fails) noexcept {
        bool isWritten = false;
        const bool succeeded = bench.Frame([&](const SceneGpuFrame& frame) noexcept {
            feedback.BeginGraph(frame.number);
            // 처음 준비할 때만 줄의 배열을 할당한다.
            const IntVec2 sizes[] = {IntVec2(64, 32)};
            if (fails) {
                bench.memory.FailFromAttempt(1);
            }

            feedback.OpenScene(frame, FirstScene, sizes, bench.textures);
            bench.memory.DisableFailure();
            feedback.SelectView(0);
            auto target = feedback.Current(frame.graph);
            REQUIRE(target);
            isWritten = target.Value().isWritten;
            // 뒤의 장면이 성공해도 앞 장면의 실패를 다시 알리지 않는다.
            feedback.OpenScene(frame, SecondScene, sizes, bench.textures);
            feedback.CloseScene();
        });
        CHECK(succeeded);
        return isWritten;
    };
    CHECK(!runFrame(true));
    CHECK(!runFrame(true));
    CHECK(logs.Count(LogLevel::Error, Message) == 1);
    CHECK(runFrame(false));
    CHECK(logs.Count(LogLevel::Error, Message) == 1);
}

} // namespace runtime_virtual_texture_feedback_tests_file
