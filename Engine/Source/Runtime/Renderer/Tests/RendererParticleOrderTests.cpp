#include "VirtualShadowRendererBench.h"

#include <Core/Memory/SystemAllocator.h>
#include <Renderer/ParticleDrawTable.h>
#include <TestSupport/Test.h>

// 렌더러가 화면마다 입자의 차례를 기록하는가의 시험이다(Docs/Design/Renderer 53.13절 5.4). 표
// 하나의 규칙은 ParticleDrawTableTests.cpp가 본다.
using namespace rocks;

// 같은 카메라의 화면 둘에 각각 기록이 남고, 그림자를 그린 목록은 남지 않는다. 끄면 다음 프레임부터
// 비어 있다.
TEST(Renderer_RecordsTheParticleOrderOfEveryScreen) {
    using namespace virtual_shadow_renderer_bench;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready);
    bench.viewCount = 2;
    REQUIRE(bench.Start());

    render::RenderInstanceAdd add;
    add.id = render::RenderInstanceId{SlotHandle{InstanceCount, 1}};
    add.desc.kind = render::RenderInstanceKind::Particles;
    add.desc.localToWorld = Mat4d::Identity();
    add.desc.flags |= render::RenderInstanceCastShadow;
    add.desc.localBounds.center = Vec3d(1000.0, 0.0, 0.0);
    add.desc.localBounds.extent = Vec3d(100.0, 100.0, 100.0);
    add.desc.localBounds.sphereRadius = 174.0;
    const float values[6] = {950.0f, 1050.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    render::RenderParticleBatch batch;
    batch.object = add.id;
    batch.material = Surface;
    batch.count = 2;
    batch.floatStride = 2;
    batch.attributes.Bind(render::RenderSpriteAttribute::Position, 0);
    batch.sort.mode = render::RenderParticleSortMode::ViewDepth;
    batch.sort.onlyWhenTranslucent = false;

    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
    packet.views = Span<const render::ViewDesc>(bench.views, bench.viewCount);
    packet.particles.values = values;
    packet.particles.batches = Span<const render::RenderParticleBatch>(&batch, 1);
    bench.renderer.SetRecordsParticleOrder(true);
    REQUIRE(bench.renderer.ApplyFrame(packet, ++bench.frame));

    const render::ParticleDrawTable& particles = bench.renderer.Particles();
    REQUIRE(particles.Orders().Size() == bench.viewCount);
    for (usize index = 0; index < bench.viewCount; ++index) {
        const render::ParticleOrder& order = particles.Orders()[index];
        CHECK(order.frame == bench.frame);
        CHECK(order.view == bench.views[index].id);
        CHECK(order.object == add.id && order.batch == 0 && order.sorted);
        const Span<const uint32> indices = particles.OrderIndices(order);
        CHECK(indices.Size() == 2 && indices[0] == 1 && indices[1] == 0);
    }

    bench.renderer.SetRecordsParticleOrder(false);
    packet.changes = {};
    REQUIRE(bench.renderer.ApplyFrame(packet, ++bench.frame));
    CHECK(bench.renderer.Particles().Draws().Size() == 1);
    CHECK(bench.renderer.Particles().Orders().IsEmpty());
}
