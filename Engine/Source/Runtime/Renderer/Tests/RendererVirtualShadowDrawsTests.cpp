#include <Core/Containers/Array.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/VirtualShadowMeshGpu.h>
#include <Renderer/VirtualShadowMeshInputs.h>
#include <TestSupport/Test.h>

#include "../Private/RendererVirtualShadowDraws.h"

// 가상 그림자의 묶음을 간접 그리기로 펴는 규칙이다(Docs/Design/VirtualShadows 5.5절).
namespace rocks::render::renderer_virtual_shadow_draws_tests {

InstanceBatch BatchOf(MeshPass pass) noexcept {
    InstanceBatch batch;
    batch.pass = pass;
    batch.count = 1;
    return batch;
}

TEST(RendererVirtualShadowDraws_SamePassCountStopsAtTheNextPass) {
    const InstanceBatch batches[] = {BatchOf(MeshPass::ShadowDepth), BatchOf(MeshPass::ShadowDepth),
                                     BatchOf(MeshPass::ShadowMaterial),
                                     BatchOf(MeshPass::ShadowDepth)};
    CHECK(SamePassCount(batches, 0) == usize{2});
    CHECK(SamePassCount(batches, 1) == usize{1});
    CHECK(SamePassCount(batches, 2) == usize{1});
    CHECK(SamePassCount(batches, 3) == usize{1});
}

TEST(RendererVirtualShadowDraws_TemplatesKeepAPlaceForSkippedBatches) {
    InstanceBatch batches[] = {BatchOf(MeshPass::ShadowDepth), BatchOf(MeshPass::ShadowDepth),
                               BatchOf(MeshPass::ShadowMaterial)};
    // 입자 묶음은 항목 하나가 입자 수만큼 그린다.
    batches[2].particleDraw = 0;
    batches[2].count = 7;
    RenderMeshSection sections[2];
    sections[0].firstIndex = 30;
    sections[0].indexCount = 60;
    sections[1].firstIndex = 0;
    sections[1].indexCount = 6;
    // 묶음 1은 메시가 준비되지 않아 그리기가 없다.
    DrawBatch draws[2];
    draws[0].source = 0;
    draws[0].sections = &sections[0];
    draws[0].sectionCount = 1;
    draws[1].source = 2;
    draws[1].sections = &sections[1];
    draws[1].sectionCount = 1;
    VirtualShadowMeshTemplate templates[3];
    // 지난 값이 남지 않는다.
    templates[1].indexCount = 99;
    MakeVirtualShadowTemplates(draws, batches, templates);
    CHECK(templates[0].indexCount == 60u);
    CHECK(templates[0].firstIndex == 30u);
    CHECK(templates[0].instances == 1u);
    CHECK(templates[1].indexCount == 0u);
    CHECK(templates[2].indexCount == 6u);
    CHECK(templates[2].firstIndex == 0u);
    CHECK(templates[2].instances == 7u);
}

TEST(RendererVirtualShadowDraws_ExpandUsesTheSlotOfTheBatch) {
    SystemAllocator allocator;
    FrameArena arena(allocator);
    DrawBatch draws[2];
    draws[0].source = 0;
    draws[0].vertexInputRecord = 11;
    draws[1].source = 4;
    draws[1].vertexInputRecord = 12;
    const VirtualShadowMeshList list;
    const auto expanded = ExpandVirtualShadowDraws(arena, draws, list);
    REQUIRE(expanded);
    REQUIRE(expanded.Value().Size() == 2 * VirtualShadowWindowSizeCount);
    const uint32 extents[] = {512, 2048, 4096};
    for (uint32 size = 0; size < VirtualShadowWindowSizeCount; ++size) {
        for (uint32 index = 0; index < 2; ++index) {
            // 창 크기가 바깥 차례다.
            const DrawBatch& draw = expanded.Value()[usize{size} * 2 + index];
            const uint32 slot = draws[index].source * 3 + size;
            CHECK(draw.virtualShadowSlot == slot);
            CHECK(draw.indirect);
            CHECK(draw.firstArg == 0u);
            CHECK(draw.indirectOffset == VirtualShadowMeshArgumentOffset(slot));
            CHECK(draw.vertexInputRecord == draws[index].vertexInputRecord);
            REQUIRE(draw.viewport != nullptr);
            REQUIRE(draw.scissor != nullptr);
            CHECK(draw.viewport->width == static_cast<float>(extents[size]));
            CHECK(draw.viewport->height == static_cast<float>(extents[size]));
            CHECK(draw.scissor->width == extents[size]);
            CHECK(draw.scissor->height == extents[size]);
        }
    }
}

} // namespace rocks::render::renderer_virtual_shadow_draws_tests
