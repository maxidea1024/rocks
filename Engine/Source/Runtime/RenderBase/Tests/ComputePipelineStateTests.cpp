#include "ParameterLayoutFill.h"
#include "PipelineCacheBench.h"

#include <RenderBase/ComputePipelineState.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <TestSupport/Test.h>

// 셰이더의 바인딩 layout에서 compute 파이프라인의 상태를 만드는 함수의 시험이다
// (Docs/Design/PipelinePrewarm 5b.2a절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::testing::pipeline_cache;

namespace compute_pipeline_state_tests_file {

using shader::ShaderResourceKind;
using shader::ShaderResourceShape;

bool Add(shader::ShaderBindingLayout& layout, ShaderResourceKind kind, ShaderResourceShape shape,
         StringView name) noexcept {
    shader::ShaderBindingResource resource;
    resource.kind = kind;
    resource.shape = shape;
    resource.name = name;
    return static_cast<bool>(layout.resources.TryPushBack(resource));
}

TEST(ComputePipelineState_NamesFollowTheLayout) {
    shader::ShaderBindingLayout layout(Heap());
    layout.stage = shader::ShaderStageCompute;
    layout.rootConstantBytes = 32;
    REQUIRE(Add(layout, ShaderResourceKind::ConstantBuffer, ShaderResourceShape::None, "View"));
    REQUIRE(
        Add(layout, ShaderResourceKind::SampledTexture, ShaderResourceShape::Texture2D, "depth"));
    REQUIRE(Add(layout, ShaderResourceKind::SampledTexture, ShaderResourceShape::TypedBuffer,
                "typedRead"));
    REQUIRE(Add(layout, ShaderResourceKind::StorageBufferRead,
                ShaderResourceShape::StructuredBuffer, "items"));
    REQUIRE(Add(layout, ShaderResourceKind::StorageBufferRead, ShaderResourceShape::RawBuffer,
                "words"));
    REQUIRE(Add(layout, ShaderResourceKind::StorageBufferReadWrite, ShaderResourceShape::RawBuffer,
                "result"));
    REQUIRE(Add(layout, ShaderResourceKind::StorageImage, ShaderResourceShape::Texture2D, "image"));
    REQUIRE(Add(layout, ShaderResourceKind::StorageImage, ShaderResourceShape::TypedBuffer,
                "typedWrite"));

    graphics::ComputePipelineDesc state;
    state.bindings.bufferViews[7] = "stale";
    REQUIRE(FillComputeState(layout, state));

    const graphics::PipelineBindingNames& names = state.bindings;
    CHECK(state.drawConstantBytes == 32u);
    CHECK(names.bufferViews[0] == StringView("typedRead"));
    CHECK(names.bufferViews[1] == StringView("items"));
    CHECK(names.bufferViews[2] == StringView("words"));
    CHECK(names.bufferViews[3].IsEmpty());
    CHECK(names.bufferViews[7].IsEmpty());
    // 쓰기 버퍼와 쓰기 텍스처는 번호를 함께 쓰므로 겹치지 않아야 한다.
    CHECK(names.writableBuffers[0] == StringView("result"));
    CHECK(names.writableTextures[0].IsEmpty());
    CHECK(names.writableTextures[1] == StringView("image"));
    CHECK(names.writableBuffers[1].IsEmpty());
    CHECK(names.writableBuffers[2] == StringView("typedWrite"));

    CHECK(BufferViewSlot(names, "items") == 1u);
    CHECK(WritableSlot(names, "image") == 1u);
    CHECK(WritableSlot(names, "typedWrite") == 2u);
    CHECK(BufferViewSlot(names, "image") == NoBindingSlot);
    CHECK(WritableSlot(names, "depth") == NoBindingSlot);
    CHECK(BufferViewSlot(names, StringView()) == NoBindingSlot);
}

TEST(ComputePipelineState_TooManyResourcesFail) {
    const ShaderResourceKind kinds[] = {ShaderResourceKind::StorageBufferRead,
                                        ShaderResourceKind::StorageBufferReadWrite};
    for (const ShaderResourceKind kind : kinds) {
        shader::ShaderBindingLayout layout(Heap());
        for (usize index = 0; index < graphics::MaxPipelineNamedSlots; ++index) {
            REQUIRE(Add(layout, kind, ShaderResourceShape::RawBuffer, "buffer"));
        }

        graphics::ComputePipelineDesc state;
        REQUIRE(FillComputeState(layout, state));

        REQUIRE(Add(layout, kind, ShaderResourceShape::RawBuffer, "extra"));
        state.drawConstantBytes = 48;
        CHECK(FillComputeState(layout, state).Error() == ErrorCode::CapacityExceeded);
        // 실패하면 상태를 바꾸지 않는다.
        CHECK(state.drawConstantBytes == 48u);
    }
}

TEST(ComputePipelineState_RequestChecksTheEntryAndConstants) {
    CacheBench bench;
    REQUIRE(bench.ready);
    testing::RegistryShaderSet shaders(Heap(), bench.device, bench.registry,
                                       testing::FillParameterLayout, shader::ShaderFeatureCompute);
    REQUIRE(shaders.ready);

    const auto clear = shaders.set.FindEntry(ClearWritableComputeType.hash);
    const auto pixel = shaders.set.FindEntry(CopyTexturePixelType.hash);
    REQUIRE(clear);
    REQUIRE(pixel);

    const uint32 bytes = shaders.set.BindingLayout(clear.Value())->rootConstantBytes;
    REQUIRE(bytes != 0);
    const auto request = MakeComputeRequest(shaders.set, clear.Value(), bytes);
    REQUIRE(request);
    CHECK(request.Value().set == &shaders.set);
    CHECK(request.Value().computeEntry == clear.Value());
    CHECK(request.Value().state.drawConstantBytes == bytes);

    CHECK(MakeComputeRequest(shaders.set, clear.Value(), bytes + 16).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(MakeComputeRequest(shaders.set, pixel.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(MakeComputeRequest(shaders.set, shaders.set.EntryCount()).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace compute_pipeline_state_tests_file
