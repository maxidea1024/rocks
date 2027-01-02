#include "PipelineCacheBench.h"

#include <RenderBase/ComputePipelineState.h>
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

    // 묶는 쪽이 얻는 번호는 표의 자리와 같다.
    const auto items = FindBufferViewSlot(layout, "items");
    const auto image = FindWritableSlot(layout, "image");
    const auto typedWrite = FindWritableSlot(layout, "typedWrite");
    REQUIRE(items && image && typedWrite);
    CHECK(items.Value() == 1u && image.Value() == 1u && typedWrite.Value() == 2u);
    CHECK(FindBufferViewSlot(layout, "image").Error() == ErrorCode::NotFound);
    CHECK(FindWritableSlot(layout, "items").Error() == ErrorCode::NotFound);
    CHECK(FindWritableSlot(layout, "depth").Error() == ErrorCode::NotFound);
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

TEST(ComputePipelineState_ConstantsFollowTheShader) {
    shader::ShaderBindingLayout layout(Heap());
    // 컴파일러가 쓰지 않는 상수를 지웠으면 보내지 않는다.
    auto reads = ReadsDrawConstants(layout, 32);
    REQUIRE(reads);
    CHECK(!reads.Value());

    layout.rootConstantBytes = 32;
    reads = ReadsDrawConstants(layout, 32);
    REQUIRE(reads);
    CHECK(reads.Value());
    CHECK(ReadsDrawConstants(layout, 48).Error() == ErrorCode::InvalidArgument);
    CHECK(ReadsDrawConstants(layout, 0).Error() == ErrorCode::InvalidArgument);
}

} // namespace compute_pipeline_state_tests_file
