#include "RendererTestInstances.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderHandle.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RuntimeVirtualTextureWaits.h>
#include <Renderer/VirtualTextureSystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 덜 그린 페이지를 다시 그릴 때를 정하는 시험이다(Docs/Design/VirtualTexture 6.6절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::renderer_test;

namespace runtime_virtual_texture_waits_tests_file {

using Wait = RuntimeVirtualTextureWait;
using Waits = RuntimeVirtualTextureWaits;

constexpr RenderSceneId OneScene{1, 1, 0};
constexpr RenderSceneId OtherScene{1, 1, 1};
constexpr VirtualTexturePage FirstPage{0, 0, 0};
constexpr VirtualTexturePage SecondPage{0, 1, 0};

// 페이지 넷이 늘 풀에 있는 가상 텍스처 하나다.
struct Bench {
    Bench() noexcept
        : handles(allocator), meshes(allocator), materials(allocator), system(allocator),
          targets(allocator), waits(failing) {
        auto added = system.AddPool(8, 8);
        pool = added ? added.Value() : VirtualTexturePoolId{};
        texture = Add(OneScene);
        isReady = materials.ready && added.IsOk() && !texture.IsNull();
    }

    VirtualTextureId Add(const RenderSceneId& scene) noexcept {
        VirtualTextureDesc desc;
        desc.scene = scene;
        desc.pool = pool;
        desc.columns = 2;
        desc.rows = 2;
        auto added = system.Add(desc, frame);
        if (!added || !system.Update(scene, VirtualTextureBudget{}, frame, targets)) {
            return VirtualTextureId{};
        }

        system.Complete(scene, true);
        return system.IsReady(added.Value()) ? added.Value() : VirtualTextureId{};
    }

    // page를 그렸고 missing이 빠졌다.
    bool Draw(const VirtualTexturePage& page, Span<const Wait> missing) noexcept {
        return waits.Set(OneScene, VirtualTexturePageRef{texture, page}, missing, frame).IsOk();
    }

    bool Draw(const VirtualTexturePage& page, const Wait& missing) noexcept {
        return Draw(page, Span<const Wait>(&missing, 1));
    }

    // 다음 프레임에 다시 그릴 페이지 수다.
    usize Step(const RenderSceneId& scene = OneScene) noexcept {
        ++frame;
        return waits.Update(scene, Source(), system, frame).Size();
    }

    RuntimeVirtualTextureWaitSource Source() const noexcept {
        return RuntimeVirtualTextureWaitSource{materials.table, meshes, handles};
    }

    void Compile(MaterialBundleState bundle, MaterialBundleProvision provision) noexcept {
        materials.context.bundle = bundle;
        materials.context.provision = provision;
        materials.table.SetContext(&materials.context.context);
    }

    SystemAllocator allocator;
    test::NFailAllocator failing{allocator};
    RenderHandleTable handles;
    RenderMeshTable meshes;
    ReadyMaterials materials;
    VirtualTextureSystem system;
    Array<VirtualTexturePageTarget> targets;
    Waits waits;
    VirtualTexturePoolId pool;
    VirtualTextureId texture;
    uint64 frame = 1;
    bool isReady = false;
};

// 컴파일이 성공하든 실패하든 끝나면 한 번 다시 그린다.
TEST(RuntimeVirtualTextureWaits_RedrawsWhenTheMaterialIsJudged) {
    for (const MaterialBundleProvision ended :
         {MaterialBundleProvision::Ready, MaterialBundleProvision::Failed}) {
        Bench bench;
        REQUIRE(bench.isReady);
        bench.Compile(MaterialBundleState::Incomplete, MaterialBundleProvision::Pending);
        REQUIRE(bench.Draw(FirstPage, Wait::ForMaterial(DrawMaterialId)));
        CHECK(bench.Step() == 0 && bench.Step() == 0 && bench.waits.Count(OneScene) == 1);

        bench.Compile(ended == MaterialBundleProvision::Ready ? MaterialBundleState::Complete
                                                              : MaterialBundleState::Incomplete,
                      ended);
        ++bench.frame;
        const Span<const VirtualTexturePageRef> due =
            bench.waits.Update(OneScene, bench.Source(), bench.system, bench.frame);
        REQUIRE(due.Size() == 1);
        CHECK((due[0] == VirtualTexturePageRef{bench.texture, FirstPage}));
        // 다시 그릴 때까지는 되풀이해 알리지 않지만 아직 덜 그린 페이지다.
        CHECK(bench.Step() == 0 && bench.waits.Count(OneScene) == 1);
        REQUIRE(bench.Draw(FirstPage, Span<const Wait>()));
        CHECK(bench.Step() == 0 && bench.waits.Count(OneScene) == 0);
    }
}

TEST(RuntimeVirtualTextureWaits_RedrawsWhenEveryMeshHasItsBuffers) {
    Bench bench;
    REQUIRE(bench.isReady);
    constexpr RenderMeshId MeshIds[2] = {RenderMeshId{SlotHandle{1, 1}},
                                         RenderMeshId{SlotHandle{2, 1}}};
    RenderHandle vertices[2];
    for (uint32 index = 0; index < 2; ++index) {
        auto stream = bench.handles.Reserve(RenderResourceKind::Buffer);
        auto indices = bench.handles.Reserve(RenderResourceKind::Buffer);
        REQUIRE((stream && indices));
        vertices[index] = stream.Value();
        REQUIRE(bench.handles.BindBuffer(indices.Value(),
                                         graphics::BufferHandle{SlotHandle{index + 1, 1}}));
        BoxMesh mesh(50.0);
        mesh.stream.buffer = RenderBufferRef{stream.Value().slot};
        mesh.desc.indices.buffer = RenderBufferRef{indices.Value().slot};
        REQUIRE(bench.meshes.Add(MeshIds[index], mesh.desc));
    }

    const Wait both[] = {Wait::ForMesh(MeshIds[0]), Wait::ForMesh(MeshIds[1])};
    REQUIRE((bench.Draw(FirstPage, both) && bench.Draw(SecondPage, both[1])));
    CHECK(bench.Step() == 0);
    // 읽지 못한 버퍼도 끝난 것이다.
    REQUIRE(bench.handles.MarkFailed(vertices[1], ErrorCode::NotFound));
    CHECK(bench.Step() == 1 && bench.waits.Count(OneScene) == 2);
    REQUIRE(bench.Draw(SecondPage, Span<const Wait>()));
    CHECK(bench.Step() == 0);
    REQUIRE(bench.handles.BindBuffer(vertices[0], graphics::BufferHandle{SlotHandle{5, 1}}));
    CHECK(bench.Step() == 1);
    // 없어진 메시는 기다리지 않는다.
    REQUIRE(bench.Draw(FirstPage, Wait::ForMesh(RenderMeshId{SlotHandle{7, 1}})));
    CHECK(bench.Step() == 1);
}

TEST(RuntimeVirtualTextureWaits_RedrawsWhenTheTextureEnds) {
    for (const bool isLoaded : {true, false}) {
        Bench bench;
        REQUIRE(bench.isReady);
        auto texture = bench.handles.Reserve(RenderResourceKind::Texture);
        REQUIRE(texture);
        REQUIRE(bench.Draw(FirstPage, Wait::ForTexture(RenderTextureRef{texture.Value().slot})));
        CHECK(bench.Step() == 0);
        if (isLoaded) {
            REQUIRE(bench.handles.BindTexture(texture.Value(),
                                              graphics::TextureHandle{SlotHandle{1, 1}}));
        } else {
            REQUIRE(bench.handles.MarkFailed(texture.Value(), ErrorCode::NotFound));
        }

        CHECK(bench.Step() == 1);
    }

    // 없는 텍스처는 기다리지 않는다.
    Bench bench;
    REQUIRE(bench.isReady);
    REQUIRE(bench.Draw(FirstPage, Wait::ForTexture(RenderTextureRef{SlotHandle{7, 1}})));
    CHECK(bench.Step() == 1);
}

// 오래 걸리면 끝나기 전에 한 번만 더 그린다.
TEST(RuntimeVirtualTextureWaits_RedrawsOnceBeforeALongWaitEnds) {
    Bench bench;
    REQUIRE(bench.isReady);
    bench.Compile(MaterialBundleState::Incomplete, MaterialBundleProvision::Pending);
    REQUIRE(bench.Draw(FirstPage, Wait::ForMaterial(DrawMaterialId)));
    for (uint64 step = 0; step < Waits::PatienceFrames; ++step) {
        CHECK(bench.Step() == 0);
    }

    CHECK(bench.Step() == 1);
    REQUIRE(bench.Draw(FirstPage, Wait::ForMaterial(DrawMaterialId)));
    for (uint64 step = 0; step < Waits::PatienceFrames * 2; ++step) {
        CHECK(bench.Step() == 0);
    }

    bench.Compile(MaterialBundleState::Complete, MaterialBundleProvision::Ready);
    CHECK(bench.Step() == 1);
}

// 까닭을 모르는 것은 사이를 두 배씩 늘리며 정한 횟수만 다시 그린다.
TEST(RuntimeVirtualTextureWaits_RetriesABoundedNumberOfTimes) {
    Bench bench;
    REQUIRE(bench.isReady);
    REQUIRE(bench.Draw(FirstPage, Wait{}));
    uint32 redraws = 0;
    uint64 last = bench.frame;
    for (uint32 step = 0; step < 1000; ++step) {
        if (bench.Step() == 0) {
            continue;
        }

        CHECK(bench.frame - last == uint64{1} << redraws);
        last = bench.frame;
        ++redraws;
        REQUIRE(bench.Draw(FirstPage, Wait{}));
    }

    CHECK(redraws == Waits::MaxRetries && bench.waits.Count(OneScene) == 0);

    // 다른 기다림이 함께 있으면 그것이 끝난 뒤에 센다. 횟수를 다 써도 다른 기다림은 남는다.
    bench.Compile(MaterialBundleState::Incomplete, MaterialBundleProvision::Pending);
    const Wait both[] = {Wait{}, Wait::ForMaterial(DrawMaterialId)};
    REQUIRE(bench.Draw(SecondPage, both));
    CHECK(bench.Step() == 0 && bench.Step() == 0);
    bench.Compile(MaterialBundleState::Complete, MaterialBundleProvision::Ready);
    CHECK(bench.Step() == 1);
}

// 풀에서 빠진 페이지와 없어진 가상 텍스처와 장면의 것은 잊는다.
TEST(RuntimeVirtualTextureWaits_ForgetsPagesThatAreGone) {
    Bench bench;
    REQUIRE(bench.isReady);
    const VirtualTextureId other = bench.Add(OtherScene);
    REQUIRE(!other.IsNull());
    bench.Compile(MaterialBundleState::Incomplete, MaterialBundleProvision::Pending);
    const Wait wait = Wait::ForMaterial(DrawMaterialId);
    REQUIRE(bench.Draw(FirstPage, wait));
    REQUIRE(bench.Draw(VirtualTexturePage{0, 5, 0}, wait));
    REQUIRE(bench.waits.Set(OtherScene, VirtualTexturePageRef{other, FirstPage},
                            Span<const Wait>(&wait, 1), bench.frame));
    CHECK(bench.Step() == 0);
    CHECK(bench.waits.Count(OneScene) == 1 && bench.waits.Count(OtherScene) == 1);

    bench.waits.RemoveScene(OtherScene);
    CHECK(bench.waits.Count(OneScene) == 1 && bench.waits.Count(OtherScene) == 0);

    // 같은 자리에 새로 만든 가상 텍스처는 옛 페이지의 것을 이어받지 않는다.
    const VirtualTextureId old = bench.texture;
    bench.system.Remove(old);
    bench.texture = bench.Add(OneScene);
    REQUIRE((bench.texture.slot.index == old.slot.index && !(bench.texture == old)));
    REQUIRE(bench.Draw(FirstPage, wait));
    bench.Compile(MaterialBundleState::Complete, MaterialBundleProvision::Ready);
    ++bench.frame;
    const Span<const VirtualTexturePageRef> due =
        bench.waits.Update(OneScene, bench.Source(), bench.system, bench.frame);
    REQUIRE(due.Size() == 1);
    CHECK(due[0].texture == bench.texture);
    bench.system.Remove(bench.texture);
    CHECK(bench.Step() == 0 && bench.waits.Count(OneScene) == 0);
}

TEST(RuntimeVirtualTextureWaits_SurvivesAllocationFailures) {
    Bench bench;
    REQUIRE(bench.isReady);
    const Wait wait = Wait::ForMaterial(DrawMaterialId);
    bool stored = false;
    for (uint32 attempt = 1; attempt < 8 && !stored; ++attempt) {
        bench.failing.FailOnAttempt(attempt);
        stored = bench.Draw(FirstPage, wait);
        bench.failing.DisableFailure();
    }

    REQUIRE(stored);
    // 담지 못한 페이지는 다음 프레임에 다시 나온다.
    bench.failing.FailOnAttempt(1);
    CHECK(bench.Step() == 0);
    bench.failing.DisableFailure();
    CHECK(bench.Step() == 1);
}

// 그린 뒤에 알게 된 실패는 이미 적은 기다림을 지우지 않고, 같은 그리기에서 두 번 세지 않는다.
TEST(RuntimeVirtualTextureWaits_RetryKeepsWhatThePageWaitsFor) {
    Bench bench;
    REQUIRE(bench.isReady);
    bench.Compile(MaterialBundleState::Incomplete, MaterialBundleProvision::Pending);
    REQUIRE(bench.Draw(FirstPage, Wait::ForMaterial(DrawMaterialId)));
    const VirtualTexturePageRef page{bench.texture, FirstPage};
    REQUIRE((bench.waits.Retry(OneScene, page, bench.frame) &&
             bench.waits.Retry(OneScene, page, bench.frame)));
    CHECK(bench.Step() == 0 && bench.Step() == 0);
    bench.Compile(MaterialBundleState::Complete, MaterialBundleProvision::Ready);
    CHECK(bench.Step() == 1);

    // 적은 것이 없던 페이지도 다음 프레임에 다시 그린다.
    const VirtualTexturePageRef other{bench.texture, SecondPage};
    REQUIRE(bench.waits.Retry(OneScene, other, bench.frame));
    CHECK(bench.Step() == 1);
}

// 다시 그린 것이 실행하다 또 실패하면 횟수를 이어서 센다. 처음부터 세면 끝없이 다시 그린다.
TEST(RuntimeVirtualTextureWaits_CountsRetriesAcrossRedraws) {
    Bench bench;
    REQUIRE(bench.isReady);
    const VirtualTexturePageRef page{bench.texture, FirstPage};
    uint32 redraws = 0;
    REQUIRE(bench.waits.Retry(OneScene, page, bench.frame));
    for (uint32 step = 0; step < 600; ++step) {
        if (bench.Step() == 0) {
            continue;
        }

        ++redraws;
        REQUIRE((bench.Draw(FirstPage, Span<const Wait>()) && bench.waits.Count(OneScene) == 0 &&
                 bench.waits.Retry(OneScene, page, bench.frame)));
    }

    CHECK(redraws == RuntimeVirtualTextureWaits::MaxRetries && bench.waits.Count(OneScene) == 0);
    // 잊은 뒤의 실패는 새로 센다.
    REQUIRE(bench.waits.Retry(OneScene, page, bench.frame));
    CHECK(bench.Step() == 1);
}

// 물체가 움직이거나 늘 갱신해 다시 그린 것은 그려 본 횟수로 세지 않는다. 세면 준비되기 전에 횟수가
// 바닥난다.
TEST(RuntimeVirtualTextureWaits_DoesNotCountRedrawsItDidNotAskFor) {
    Bench bench;
    REQUIRE(bench.isReady);
    const VirtualTexturePageRef page{bench.texture, FirstPage};
    CHECK(!bench.waits.IsIncomplete(page));
    REQUIRE(bench.Draw(FirstPage, Wait{}));
    CHECK(bench.waits.IsIncomplete(page));
    REQUIRE(bench.Step() == 1);
    for (uint32 step = 0; step < 100; ++step) {
        REQUIRE(bench.Draw(FirstPage, Wait{}));
        CHECK(bench.waits.IsIncomplete(page));
        // 부탁한 첫 그리기만 세었으므로 다음은 늘 두 프레임 뒤다.
        CHECK(bench.Step() == 0);
    }

    CHECK(bench.Step() == 1);
    REQUIRE(bench.Draw(FirstPage, Span<const Wait>()));
    CHECK(!bench.waits.IsIncomplete(page));
}

} // namespace runtime_virtual_texture_waits_tests_file
