#include "../../RenderBase/Tests/RecordingDevice.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/TextureAllocationSizes.h>

using namespace rocks;
// 장치가 할당하는 크기를 기억하는 시험이다(Docs/Design/TextureStreaming 5.10.1절).
namespace texture_allocation_sizes_tests_file {

using render::testing::RecordingDevice;

namespace {

graphics::TextureDesc BaseDesc() noexcept {
    graphics::TextureDesc desc;
    desc.width = 256;
    desc.height = 128;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.mipLevels = 3;
    return desc;
}

} // namespace

// 같은 설정은 한 번만 묻는다. 크기를 바꾸지 않는 값만 다르면 같은 설정이다.
TEST(TextureAllocationSizes_AsksOncePerShape) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.SetAllocationUnit(65536);
    TextureAllocationSizes sizes(allocator, device);
    graphics::TextureDesc desc = BaseDesc();
    // 131072 + 32768 + 8192 = 172032다.
    CHECK(sizes.BytesOf(desc) == 3 * 65536);
    desc.deferredContents = true;
    desc.isStreamed = true;
    desc.sampler.filter = graphics::Filter::Point;
    CHECK(sizes.BytesOf(desc) == 3 * 65536);
    CHECK(device.AllocationQueries() == 1);
}

// 크기에 드는 값이 하나라도 다르면 따로 묻는다.
TEST(TextureAllocationSizes_TellsShapesApart) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.SetAllocationUnit(1);
    TextureAllocationSizes sizes(allocator, device);
    using Desc = graphics::TextureDesc;
    void (*const changes[])(Desc&) = {
        [](Desc&) {},
        [](Desc& desc) { desc.width = 128; },
        [](Desc& desc) { desc.height = 256; },
        [](Desc& desc) { desc.mipLevels = 2; },
        [](Desc& desc) { desc.format = graphics::PixelFormat::R8Unorm; },
        [](Desc& desc) { desc.usage = graphics::TextureUsage::RenderTarget; },
        [](Desc& desc) {
            desc.dimension = graphics::TextureDimension::Texture2DArray;
            desc.arraySize = 1;
        },
        [](Desc& desc) {
            desc.dimension = graphics::TextureDimension::Texture2DArray;
            desc.arraySize = 2;
        },
        [](Desc& desc) {
            desc.dimension = graphics::TextureDimension::Texture3D;
            desc.depth = 4;
        },
        [](Desc& desc) {
            desc.usage = graphics::TextureUsage::RenderTarget;
            desc.mipLevels = 1;
            desc.sampleCount = 4;
        },
    };
    uint64 asked = 0;
    for (uint32 round = 0; round < 2; ++round) {
        for (void (*const change)(Desc&) : changes) {
            Desc desc = BaseDesc();
            change(desc);
            CHECK(sizes.BytesOf(desc) == graphics::TextureDataBytes(desc) * desc.sampleCount);
            asked += round == 0 ? 1u : 0u;
            CHECK(device.AllocationQueries() == asked);
        }
    }
}

// 답하지 못하는 장치와 만들 수 없는 설정은 0이고, 그것도 기억한다.
TEST(TextureAllocationSizes_RemembersThatThereIsNoAnswer) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    TextureAllocationSizes sizes(allocator, device);
    CHECK(sizes.BytesOf(BaseDesc()) == 0 && sizes.BytesOf(BaseDesc()) == 0);
    CHECK(device.AllocationQueries() == 1);
    device.SetAllocationUnit(65536);
    graphics::TextureDesc wrong = BaseDesc();
    wrong.width = 0;
    CHECK(sizes.BytesOf(wrong) == 0 && sizes.BytesOf(wrong) == 0);
    CHECK(device.AllocationQueries() == 2);
}

} // namespace texture_allocation_sizes_tests_file
