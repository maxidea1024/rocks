#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/SceneVisibility.h>
#include <Renderer/VirtualTexturePrimitives.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 런타임 가상 텍스처에 그리는 물체를 주 pass에서 빼는 규칙의 시험이다(Docs/Design/VirtualTexture
// 8.2절).
using namespace rocks;
using namespace rocks::render;

namespace virtual_texture_primitives_tests_file {

constexpr RenderSceneId PrimitiveScene{7, 1, 0};
constexpr uint32 DrawnFlags = RenderInstanceVisible | RenderInstanceCastShadow;

constexpr RenderVirtualTextureId TextureId(uint64 value) noexcept {
    return RenderVirtualTextureId{AssetId{Guid{0x5654, value}}};
}

constexpr RenderInstanceId RowId(uint32 row, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{row, generation}};
}

ViewDesc PrimitiveView(uint32 index) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{index, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(256, 256);
    desc.bufferSize = IntVec2(256, 256);
    return desc;
}

// 메시 하나와 볼륨 표가 있는 장면이다. 렌더러처럼 변경 적용 → 볼륨 고르기 → 판정 순으로 돈다.
struct PrimitiveBench {
    PrimitiveBench() noexcept
        : scheduler(allocator), meshes(allocator), materials(allocator),
          scene(allocator, PrimitiveScene) {
        stream.buffer = RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = RenderMeshSection{0, 36};
        mesh.streams = Span<const RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const RenderMeshSection>(&section, 1);
        mesh.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        mesh.bounds.sphereRadius = 86.6;
        ready = materials.ready && meshes.Add(RenderMeshId{SlotHandle{0, 1}}, mesh).IsOk();
    }

    ~PrimitiveBench() {
        scene.Clear(meshes, materials);
    }

    RenderInstanceDesc Desc(RenderVirtualTextureMainPass pass,
                            Span<const RenderVirtualTextureId> textures) const noexcept {
        RenderInstanceDesc desc;
        desc.mesh = RenderMeshId{SlotHandle{0, 1}};
        desc.localToWorld = Mat4d::Translation(Vec3d(500.0, 0.0, 0.0));
        desc.actorWorldPosition = Vec3d(500.0, 0.0, 0.0);
        desc.flags = DrawnFlags;
        desc.sectionMaterials = renderer_test::NullSectionMaterials;
        desc.virtualTexture.textures = textures;
        desc.virtualTexture.mainPass = pass;
        return desc;
    }

    bool Step(const SceneChangeList& changes = SceneChangeList{}) noexcept {
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame)) {
            return false;
        }

        scene.VirtualTextureVolumes().Apply(changes);
        scene.VirtualTextureVolumes().Choose(true);
        scene.UpdateVirtualTexturePrimitives(enabled, shown);
        return true;
    }

    bool Add(uint32 row, const RenderInstanceDesc& desc, uint32 generation = 1) noexcept {
        const RenderInstanceAdd add{RowId(row, generation), desc};
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return Step(changes) && scene.IsAlive(add.id);
    }

    bool Remove(uint32 row, uint32 generation = 1) noexcept {
        const RenderInstanceId id = RowId(row, generation);
        SceneChangeList changes;
        changes.removes = Span<const RenderInstanceId>(&id, 1);
        return Step(changes);
    }

    bool SetFlags(uint32 row, uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{RowId(row), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return Step(changes);
    }

    bool AddVolume(uint32 index, uint64 texture, bool hidePrimitives) noexcept {
        RenderVirtualTextureVolumeAdd add;
        add.id = RenderVirtualTextureVolumeId{SlotHandle{index, 1}};
        add.desc.texture = TextureId(texture);
        add.desc.localToWorld.scale = Vec3d(1000.0, 1000.0, 500.0);
        add.desc.order = index + uint64{1};
        add.desc.hidePrimitives = hidePrimitives;
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&add, 1);
        return Step(changes);
    }

    bool RemoveVolume(uint32 index) noexcept {
        const RenderVirtualTextureVolumeId id{SlotHandle{index, 1}};
        SceneChangeList changes;
        changes.virtualTextureVolumeRemoves = Span<const RenderVirtualTextureVolumeId>(&id, 1);
        return Step(changes);
    }

    bool SeesRow(uint32 row, bool shows) noexcept {
        ViewDesc desc = PrimitiveView(0);
        desc.editorView = true;
        desc.showVirtualTexturePrimitives = shows;
        auto view = MakeRenderView(desc);
        Array<uint32> visible(allocator);
        return view &&
               ComputeVisibleRows(scene, view.Value(), scheduler, allocator, visible).IsOk() &&
               visible.Contains(row);
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    RenderScene scene;
    RenderVertexStreamDesc stream;
    RenderMeshSection section;
    RenderMeshDesc mesh;
    uint64 frame = 0;
    bool enabled = true;
    bool shown = false;
    bool ready = false;
};

} // namespace virtual_texture_primitives_tests_file

using namespace virtual_texture_primitives_tests_file;

// 세 종류 × 볼륨 없음, 있음, hidePrimitives, 기능 꺼짐.
TEST(VirtualTexturePrimitives_MainPassRules) {
    struct Case {
        RenderVirtualTextureMainPass pass;
        bool volume;
        bool hides;
        bool enabled;
        bool drawn;
    };
    constexpr auto Never = RenderVirtualTextureMainPass::Never;
    constexpr auto FromTexture = RenderVirtualTextureMainPass::FromVirtualTexture;
    constexpr auto Always = RenderVirtualTextureMainPass::Always;
    constexpr Case Cases[] = {
        {Never, false, false, true, false},     {Never, true, true, true, false},
        {Never, true, true, false, false},      {FromTexture, false, false, true, true},
        {FromTexture, true, false, true, true}, {FromTexture, true, true, true, false},
        {FromTexture, true, true, false, true}, {Always, true, true, true, true},
        {Always, false, false, true, true},
    };
    for (const Case& entry : Cases) {
        PrimitiveBench bench;
        REQUIRE(bench.ready);
        bench.enabled = entry.enabled;
        const RenderVirtualTextureId textures[] = {TextureId(1), TextureId(2)};
        REQUIRE(bench.Add(0, bench.Desc(entry.pass, textures)));
        // 목록의 둘째 가상 텍스처만 볼륨이 있어도 된다.
        REQUIRE(!entry.volume || bench.AddVolume(0, 2, entry.hides));
        CHECK(bench.scene.Flags(0) == (entry.drawn ? DrawnFlags : 0u));
        CHECK(bench.SeesRow(0, false) == entry.drawn);
    }
}

// 관계없는 볼륨은 영향이 없고, 볼륨이 빠지거나 설정이 바뀌면 판정을 다시 한다. 바뀐 행은 변경 행이
// 되고, 바뀐 것이 없으면 되지 않는다.
TEST(VirtualTexturePrimitives_FollowVolumesAndSettings) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId texture = TextureId(1);
    const Span<const RenderVirtualTextureId> textures(&texture, 1);
    REQUIRE(bench.Add(1, bench.Desc(RenderVirtualTextureMainPass::FromVirtualTexture, textures)));
    REQUIRE(bench.Add(0, bench.Desc(RenderVirtualTextureMainPass::Never, {})));
    // 목록이 비면 자료가 없고 종류에 뜻이 없다.
    CHECK(bench.scene.Flags(0) == DrawnFlags);
    CHECK(bench.scene.VirtualTextureRows().Find(0) == nullptr);
    CHECK(bench.scene.VirtualTextureRows().Rows().Size() == 1);

    REQUIRE(bench.AddVolume(0, 9, true));
    CHECK(bench.scene.Flags(1) == DrawnFlags && bench.scene.DirtyRows().IsEmpty());
    REQUIRE(bench.AddVolume(1, 1, true));
    CHECK(bench.scene.Flags(1) == 0);
    REQUIRE(bench.scene.DirtyRows().Size() == 1);
    CHECK(bench.scene.DirtyRows()[0] == 1 && bench.scene.ShapeFrame(1) == bench.frame);
    REQUIRE(bench.Step());
    CHECK(bench.scene.Flags(1) == 0 && bench.scene.DirtyRows().IsEmpty());

    bench.enabled = false;
    REQUIRE(bench.Step());
    CHECK(bench.scene.Flags(1) == DrawnFlags && bench.scene.DirtyRows().Size() == 1);
    bench.enabled = true;
    REQUIRE(bench.Step());
    CHECK(bench.scene.Flags(1) == 0);
    REQUIRE(bench.RemoveVolume(1));
    CHECK(bench.scene.Flags(1) == DrawnFlags);

    // 만들지 못한 가상 텍스처는 볼륨이 있어도 그림이 없으므로 물체를 화면에 그대로 둔다.
    REQUIRE(bench.AddVolume(3, 1, true));
    CHECK(bench.scene.Flags(1) == 0);
    bench.scene.VirtualTextureVolumes().SetUnavailable(texture, true);
    REQUIRE(bench.Step());
    CHECK(bench.scene.Flags(1) == DrawnFlags && bench.scene.DirtyRows().Size() == 1);
    bench.scene.VirtualTextureVolumes().SetUnavailable(texture, false);
    REQUIRE(bench.Step());
    CHECK(bench.scene.Flags(1) == 0);
    REQUIRE(bench.RemoveVolume(3));

    // 볼륨이 이미 있을 때 더한 행도 그 프레임에 판정한다. 변경 행 목록은 오름차순이다.
    REQUIRE(bench.AddVolume(2, 1, true));
    const RenderInstanceAdd adds[] = {
        {RowId(3), bench.Desc(RenderVirtualTextureMainPass::FromVirtualTexture, textures)},
        {RowId(2), bench.Desc(RenderVirtualTextureMainPass::FromVirtualTexture, textures)}};
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.Step(changes));
    CHECK(bench.scene.Flags(2) == 0 && bench.scene.Flags(3) == 0);
    REQUIRE(bench.scene.DirtyRows().Size() == 2);
    CHECK(bench.scene.DirtyRows()[0] == 2 && bench.scene.DirtyRows()[1] == 3);
}

// 게임이 보낸 플래그를 지킨다: 숨긴 채 바꾼 플래그가 다시 보일 때 살아 있고, 고른 물체는 보이고,
// castHiddenShadow는 그림자를 남긴다.
TEST(VirtualTexturePrimitives_KeepGameFlags) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId texture = TextureId(1);
    RenderInstanceDesc desc = bench.Desc(RenderVirtualTextureMainPass::FromVirtualTexture,
                                         Span<const RenderVirtualTextureId>(&texture, 1));
    REQUIRE(bench.Add(0, desc));
    desc.virtualTexture.castHiddenShadow = true;
    REQUIRE(bench.Add(1, desc));
    REQUIRE(bench.AddVolume(0, 1, true));
    CHECK(bench.scene.Flags(0) == 0 && bench.scene.Flags(1) == RenderInstanceCastShadow);

    // 숨어 있는 동안의 갱신도 숨긴 값으로 들어간다.
    const uint32 changed = DrawnFlags | RenderInstanceNoDecals;
    REQUIRE(bench.SetFlags(0, changed));
    CHECK(bench.scene.Flags(0) == RenderInstanceNoDecals);
    REQUIRE(bench.scene.VirtualTextureRows().Find(0) != nullptr);
    CHECK(bench.scene.VirtualTextureRows().Find(0)->flags == changed);

    REQUIRE(bench.SetFlags(0, changed | RenderInstanceEditorSelected));
    CHECK(bench.scene.Flags(0) == (changed | RenderInstanceEditorSelected));
    REQUIRE(bench.SetFlags(0, changed));
    CHECK(bench.scene.Flags(0) == RenderInstanceNoDecals);
    REQUIRE(bench.RemoveVolume(0));
    CHECK(bench.scene.Flags(0) == changed && bench.scene.Flags(1) == DrawnFlags);

    // 게임이 숨긴 물체는 그대로다.
    REQUIRE(bench.SetFlags(1, 0));
    CHECK(bench.scene.Flags(1) == 0);
}

// 멀리서 대신 보일 그림이 있을 때만 최대 그리기 거리를 줄인다. 기능이 꺼지거나 볼륨이 없으면 물체가
// 사라지지 않게 게임이 보낸 거리를 쓴다.
TEST(VirtualTexturePrimitives_LimitsTheDistanceOnlyWithAPicture) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId texture = TextureId(1);
    RenderInstanceDesc desc = bench.Desc(RenderVirtualTextureMainPass::Always,
                                         Span<const RenderVirtualTextureId>(&texture, 1));
    desc.virtualTexture.mainPassMaxDrawDistance = 300.0;
    REQUIRE(bench.Add(0, desc));
    desc.maxDrawDistance = 200.0;
    REQUIRE(bench.Add(1, desc));
    desc.maxDrawDistance = 900.0;
    REQUIRE(bench.Add(2, desc));
    const auto farthest = [&bench](uint32 row) noexcept {
        return bench.scene.DrawDistance(row).maximum;
    };
    CHECK(farthest(0) == 0.0 && farthest(1) == 200.0 && farthest(2) == 900.0);
    CHECK(bench.SeesRow(0, false));

    REQUIRE(bench.AddVolume(0, 1, false));
    CHECK(farthest(0) == 300.0 && farthest(1) == 200.0 && farthest(2) == 300.0);
    CHECK(bench.scene.DirtyRows().Size() == 2);
    // 물체는 500 cm 앞에 있다.
    CHECK(!bench.SeesRow(0, false));

    bench.enabled = false;
    REQUIRE(bench.Step());
    CHECK(farthest(0) == 0.0 && farthest(2) == 900.0 && bench.SeesRow(0, false));
}

// 숨길 때와 다시 보일 때 모두 Polyte의 섹션 상태를 다시 정한다. 그림자 설정이 그 안에 있다.
TEST(VirtualTexturePrimitives_HidingRefreshesTheSectionStates) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId texture = TextureId(1);
    const RenderInstanceDesc desc = bench.Desc(RenderVirtualTextureMainPass::FromVirtualTexture,
                                               Span<const RenderVirtualTextureId>(&texture, 1));
    REQUIRE(bench.Add(0, desc));
    bench.scene.ClearChangedSectionRows();
    REQUIRE(bench.AddVolume(0, 1, true));
    CHECK(bench.scene.ChangedSectionRows().Size() == 1);
    bench.scene.ClearChangedSectionRows();
    REQUIRE(bench.Step());
    CHECK(bench.scene.ChangedSectionRows().IsEmpty());
    // 숨은 채로 온 같은 플래그는 상태를 바꾸지 않는다.
    REQUIRE(bench.SetFlags(0, desc.flags));
    CHECK(bench.scene.ChangedSectionRows().IsEmpty());
    REQUIRE(bench.RemoveVolume(0));
    CHECK(bench.scene.ChangedSectionRows().Size() == 1);
}

// 가상 텍스처에 그릴 수 없는 종류는 Never일 때만 뺀다.
TEST(VirtualTexturePrimitives_UndrawableKindsStayVisible) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.AddVolume(0, 1, true));
    const RenderVirtualTextureId texture = TextureId(1);
    const Span<const RenderVirtualTextureId> textures(&texture, 1);
    const auto particles = [&](RenderVirtualTextureMainPass pass) noexcept {
        RenderInstanceDesc desc = bench.Desc(pass, textures);
        desc.kind = RenderInstanceKind::Particles;
        desc.mesh = RenderMeshId{};
        desc.sectionMaterials = {};
        desc.localBounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.localBounds.sphereRadius = 86.6;
        return desc;
    };
    REQUIRE(bench.Add(0, particles(RenderVirtualTextureMainPass::FromVirtualTexture)));
    REQUIRE(bench.Add(1, particles(RenderVirtualTextureMainPass::Never)));
    CHECK(bench.scene.Flags(0) == DrawnFlags && bench.scene.Flags(1) == 0);
}

// 보이라는 view가 있으면 장면에는 남고, 그렇지 않은 view는 자기 행에서 뺀다.
TEST(VirtualTexturePrimitives_ShowFlagIsPerView) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId texture = TextureId(1);
    REQUIRE(bench.Add(0, bench.Desc(RenderVirtualTextureMainPass::Never,
                                    Span<const RenderVirtualTextureId>(&texture, 1))));
    REQUIRE(bench.Add(1, bench.Desc(RenderVirtualTextureMainPass::Never, {})));
    CHECK(!bench.SeesRow(0, true) && bench.SeesRow(1, false));

    bench.shown = true;
    REQUIRE(bench.Step());
    CHECK(bench.scene.Flags(0) == DrawnFlags);
    CHECK(bench.SeesRow(0, true) && !bench.SeesRow(0, false) && bench.SeesRow(1, false));
    // 고른 물체는 어느 view에서나 보인다.
    REQUIRE(bench.SetFlags(0, DrawnFlags | RenderInstanceEditorSelected));
    CHECK(bench.SeesRow(0, false));
}

// 렌더러가 장치 지원, 설정, 묶음에 든 view를 모아 판정을 고른다.
TEST(VirtualTexturePrimitives_RendererGathersTheConditions) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    Renderer renderer(allocator, RendererDesc{&scheduler, 2});
    renderer.SetMaterialContext(&context.context);
    const auto frame = [&renderer](const SceneChangeList& changes,
                                   Span<const ViewDesc> views) noexcept {
        RendererFramePacket packet;
        packet.scene = PrimitiveScene;
        packet.changes = changes;
        packet.views = views;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    };
    renderer_test::BoxMesh box(50.0);
    const RenderMeshAdd meshes[] = {{renderer_test::BoxMeshId(), box.desc}};
    const RenderMaterialAdd materials[] = {{renderer_test::DrawMaterialId, material.Desc()}};
    const RenderVirtualTextureId texture = TextureId(1);
    RenderInstanceAdd adds[] = {
        renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(500.0)),
        renderer_test::InstanceAddOf(1, renderer_test::TranslationOf(500.0))};
    for (RenderInstanceAdd& add : adds) {
        add.desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&texture, 1);
    }

    adds[0].desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::FromVirtualTexture;
    adds[1].desc.virtualTexture.mainPass = RenderVirtualTextureMainPass::Never;
    RenderVirtualTextureVolumeAdd volume;
    volume.id = RenderVirtualTextureVolumeId{SlotHandle{0, 1}};
    volume.desc.texture = texture;
    volume.desc.order = 1;
    volume.desc.hidePrimitives = true;
    SceneChangeList changes;
    changes.meshAdds = meshes;
    changes.materialAdds = materials;
    changes.adds = adds;
    changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&volume, 1);
    REQUIRE(frame(changes, {}));
    const RenderScene* const scene = renderer.FindScene(PrimitiveScene);
    REQUIRE(scene != nullptr);
    // 그리지 못하는 렌더러는 미리 부르기를 기다리게 하지 않는다.
    auto preload = SharedPtr<VirtualTexturePreload>::TryMake(allocator);
    REQUIRE(preload);
    auto source = SharedPtr<VirtualTexturePreloadSource>::TryMake(allocator, preload.Value());
    REQUIRE(source);
    const RenderVirtualTexturePreload request{
        volume.id, Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0)), 0, source.Value()};
    SceneChangeList requests;
    requests.virtualTexturePreloads = Span<const RenderVirtualTexturePreload>(&request, 1);
    REQUIRE(frame(requests, {}));
    CHECK(preload.Value()->Error() == ErrorCode::Unsupported);

    // 장치 지원을 알리기 전이다. Never만 뺀다.
    CHECK(scene->Flags(0) == DrawnFlags && scene->Flags(1) == 0);

    // packet에 변경이 없어도 장면의 그림이 바뀌었음을 알린다.
    const uint64 invalidation = renderer.PathTracingInvalidation();
    renderer.SetVirtualTextureSupport(true);
    REQUIRE(frame({}, {}));
    CHECK(scene->Flags(0) == 0 && scene->Flags(1) == 0);
    CHECK(renderer.PathTracingInvalidation() == invalidation + 1);
    REQUIRE(frame({}, {}));
    CHECK(renderer.PathTracingInvalidation() == invalidation + 1);

    RendererSystemSettings settings;
    settings.virtualTexture.enabled = false;
    renderer.SetSystemSettings(settings);
    REQUIRE(frame({}, {}));
    CHECK(scene->Flags(0) == DrawnFlags && scene->Flags(1) == 0);
    renderer.SetSystemSettings(RendererSystemSettings{});

    // 보이라는 에디터 view가 하나라도 있으면 장면에 남긴다. 게임 view의 값은 보지 않는다.
    ViewDesc views[] = {PrimitiveView(0), PrimitiveView(1)};
    views[1].showVirtualTexturePrimitives = true;
    REQUIRE(frame({}, views));
    CHECK(scene->Flags(0) == 0 && scene->Flags(1) == 0);
    views[1].editorView = true;
    REQUIRE(frame({}, views));
    CHECK(scene->Flags(0) == DrawnFlags && scene->Flags(1) == DrawnFlags);
    REQUIRE(frame({}, {}));
    CHECK(scene->Flags(0) == 0 && scene->Flags(1) == 0);
}

// 행을 지우고 다시 쓰면 앞의 값이 남지 않는다. 가운데 행을 지워도 나머지 목록이 맞다.
TEST(VirtualTexturePrimitives_RowsAreReused) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    const RenderVirtualTextureId textures[] = {TextureId(1), TextureId(2)};
    for (uint32 row = 0; row < 3; ++row) {
        REQUIRE(bench.Add(row, bench.Desc(RenderVirtualTextureMainPass::Never, textures)));
    }

    REQUIRE(bench.Remove(0));
    const VirtualTexturePrimitives& rows = bench.scene.VirtualTextureRows();
    CHECK(rows.Find(0) == nullptr && rows.Rows().Size() == 2);
    // 순서는 정하지 않는다.
    CHECK(rows.Rows()[0] + rows.Rows()[1] == 3 && rows.Find(1) != nullptr);
    CHECK(rows.Find(2) != nullptr);
    REQUIRE(bench.Remove(2));
    REQUIRE(rows.Rows().Size() == 1);
    CHECK(rows.Rows()[0] == 1);

    REQUIRE(bench.Add(0, bench.Desc(RenderVirtualTextureMainPass::Never, {}), 2));
    CHECK(rows.Find(0) == nullptr && bench.scene.Flags(0) == DrawnFlags);
    RenderInstanceDesc desc = bench.Desc(RenderVirtualTextureMainPass::Always,
                                         Span<const RenderVirtualTextureId>(textures, 1));
    desc.virtualTexture.lodBias = -7;
    desc.virtualTexture.cullMips = 3;
    desc.virtualTexture.minCoverage = 4;
    REQUIRE(bench.Add(2, desc, 2));
    const VirtualTexturePrimitive* const primitive = rows.Find(2);
    REQUIRE(primitive != nullptr);
    REQUIRE(primitive->Textures().Size() == 1);
    CHECK(primitive->Textures()[0] == textures[0]);
    CHECK(primitive->lodBias == -7 && primitive->cullMips == 3 && primitive->minCoverage == 4);
    CHECK(primitive->canDraw && !primitive->leavesMainPass);
}

// 계약을 어긴 값은 그 추가만 거부한다.
TEST(VirtualTexturePrimitives_RejectsInvalidValues) {
    PrimitiveBench bench;
    REQUIRE(bench.ready);
    RenderVirtualTextureId many[RenderMaxVirtualTexturesPerInstance + 1];
    for (usize index = 0; index <= RenderMaxVirtualTexturesPerInstance; ++index) {
        many[index] = TextureId(index + 1);
    }

    const RenderInstanceDesc good =
        bench.Desc(RenderVirtualTextureMainPass::Always,
                   Span<const RenderVirtualTextureId>(many, RenderMaxVirtualTexturesPerInstance));
    CHECK(VirtualTexturePrimitives::Violation(good.virtualTexture) == nullptr);
    RenderPrimitiveVirtualTextureDesc bad[8];
    for (RenderPrimitiveVirtualTextureDesc& desc : bad) {
        desc = good.virtualTexture;
    }

    const RenderVirtualTextureId null[] = {TextureId(1), RenderVirtualTextureId{}};
    bad[0].textures = many;
    bad[1].textures = null;
    bad[2].lodBias = -8;
    bad[3].lodBias = 9;
    bad[4].cullMips = 8;
    bad[5].minCoverage = 8;
    bad[6].mainPass = static_cast<RenderVirtualTextureMainPass>(3);
    bad[7].mainPassMaxDrawDistance = -1.0;
    for (const RenderPrimitiveVirtualTextureDesc& desc : bad) {
        CHECK(VirtualTexturePrimitives::Violation(desc) != nullptr);
    }

    RenderInstanceDesc refused = good;
    refused.virtualTexture = bad[2];
    CHECK(!bench.Add(0, refused));
    CHECK(bench.scene.ContractViolations() == 1);
    CHECK(bench.Add(0, good));
}

// 자료를 만들다 실패하면 표는 그대로고, 다시 하면 된다.
TEST(VirtualTexturePrimitives_ReserveSurvivesAllocationFailure) {
    const RenderVirtualTextureId texture = TextureId(1);
    RenderInstanceAdd add;
    add.id = RowId(3);
    add.desc.virtualTexture.textures = Span<const RenderVirtualTextureId>(&texture, 1);
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    bool succeeded = false;
    for (usize attempt = 1; attempt < 16 && !succeeded; ++attempt) {
        SystemAllocator memory;
        test::NFailAllocator allocator(memory);
        VirtualTexturePrimitives rows(allocator);
        allocator.FailOnAttempt(attempt);
        succeeded = rows.Reserve(changes, 4).IsOk();
        CHECK(rows.Rows().IsEmpty() && rows.Find(3) == nullptr);
        allocator.DisableFailure();
        REQUIRE(rows.Reserve(changes, 4));
        CHECK(rows.Add(3, add.desc) == add.desc.flags && rows.Find(3) != nullptr);
        CHECK(attempt > 1 || !succeeded);
    }

    CHECK(succeeded);
}
