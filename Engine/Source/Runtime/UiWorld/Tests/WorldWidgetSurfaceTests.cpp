#include "../../WorldIntegration/Tests/RenderSceneTestSupport.h"
#include "../Private/WidgetSurfaceMaterials.h"
#include "../Private/WidgetSurfaceShape.h"

#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <Platform/File.h>
#include <Platform/Memory.h>
#include <Projects/EngineDirectory.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>

// 월드 위젯이 장면에 보이는 면의 시험이다(Docs/Design/UiToolkit 53.11.7절 UH6e3): 면의 정점, 엔진
// 머티리얼 고르기, 장면에 들어가고 빠지는 때, 타깃과 색 넣기.

namespace rocks::ui {

namespace world_widget_surface_tests_file {

using namespace rocks::test::render_scene_test_support;
using material::MaterialParameterInfo;
using material::MaterialParameterType;

constexpr float SurfaceTolerance = 0.001f;

// 면 메시의 정점과 index를 렌더 기술로 읽는다(렌더러가 보는 값이다).
struct MeshReader {
    explicit MeshReader(const SceneMesh& source) noexcept
        : mesh(source),
          desc(source.MakeRenderDesc(render::RenderBufferRef{SlotHandle{1, 1}}, streams)) {
    }

    Vec3 Position(uint32 vertex) const noexcept {
        Vec3 out;
        Read(desc.streams[0], vertex, &out, sizeof(out));
        return out;
    }

    // 정규화한 16 bit 값이다.
    Vec3 Normal(uint32 vertex) const noexcept {
        int16 packed[4] = {};
        Read(desc.streams[2], vertex, packed, sizeof(packed));
        return Vec3(static_cast<float>(packed[0]), static_cast<float>(packed[1]),
                    static_cast<float>(packed[2])) *
               (1.0f / 32767.0f);
    }

    Vec2 TexCoord(uint32 vertex) const noexcept {
        Vec2 out;
        Read(desc.streams[3], vertex, &out, sizeof(out));
        return out;
    }

    uint32 Index(uint32 at) const noexcept {
        uint32 out = 0;
        platform::MemoryCopy(&out,
                             mesh.BufferBytes().Data() + desc.indices.offset + at * sizeof(uint32),
                             sizeof(out));
        return out;
    }

    // 모든 삼각형의 앞면이 법선 쪽인지다(엔진 규칙 — 화면에서 시계 방향).
    bool FacesNormals() const noexcept {
        for (uint32 at = 0; at < desc.sections[0].indexCount; at += 3) {
            const uint32 a = Index(at), b = Index(at + 1), c = Index(at + 2);
            const Vec3 face = Cross(Position(b) - Position(a), Position(c) - Position(a));
            if (Dot(face, Normal(a)) >= 0.0f || Dot(face, Normal(c)) >= 0.0f) {
                return false;
            }
        }

        return true;
    }

    void Read(const render::RenderVertexStreamDesc& stream, uint32 vertex, void* out,
              usize bytes) const noexcept {
        platform::MemoryCopy(
            out, mesh.BufferBytes().Data() + stream.offset + stream.stride * vertex, bytes);
    }

    const SceneMesh& mesh;
    render::RenderVertexStreamDesc streams[SceneMesh::StreamCount];
    render::RenderMeshDesc desc;
};

bool Near(float value, double expected) noexcept {
    return math::Abs(static_cast<double>(value) - expected) <=
           static_cast<double>(SurfaceTolerance);
}

bool NearVector(const Vec3& value, const Vec3d& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

// 평면은 +X를 보고, UI의 왼쪽 위가 (0, pivot.x × 너비, pivot.y × 높이)다(UE와 같은 자리와 순서).
TEST(UiWorld_WidgetSurfacePlaneMesh) {
    WidgetSurfaceShape shape;
    shape.size = {40.0f, 20.0f};
    shape.pivot = {0.25f, 0.5f};
    auto made = MakeWidgetSurfaceMesh(shape);
    REQUIRE(made);
    const MeshReader reader(*made.Value());
    REQUIRE(reader.desc.vertexCount == 4 && reader.desc.sections.Size() == 1 &&
            reader.desc.sections[0].indexCount == 6);
    const Vec3d corners[] = {{0, 10, 10}, {0, 10, -10}, {0, -30, -10}, {0, -30, 10}};
    const Vec2 coords[] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    for (uint32 vertex = 0; vertex < 4; ++vertex) {
        CHECK(NearVector(reader.Position(vertex), corners[vertex]));
        CHECK(NearVector(reader.Normal(vertex), {1, 0, 0}));
        CHECK(reader.TexCoord(vertex) == coords[vertex]);
    }

    CHECK(reader.FacesNormals());
    shape.size = {0.0f, 20.0f};
    CHECK(MakeWidgetSurfaceMesh(shape).Error() == ErrorCode::InvalidArgument);
}

// 원통은 각에 따라 4–32 조각이고, 정점은 호 위에 있으며 법선은 원의 중심 쪽이다. 호의 두 끝은 현
// 위(x = 0)다.
TEST(UiWorld_WidgetSurfaceCylinderMesh) {
    struct Case {
        float degrees;
        uint32 segments;
    };

    const Case cases[] = {{180.0f, 32}, {90.0f, 18}, {1.0f, 4}};
    for (const Case& item : cases) {
        WidgetSurfaceShape shape;
        shape.size = {100.0f, 20.0f};
        shape.pivot = {0.5f, 1.0f};
        shape.mode = WidgetGeometryMode::Cylinder;
        shape.arcDegrees = item.degrees;
        auto made = MakeWidgetSurfaceMesh(shape);
        REQUIRE(made);
        const MeshReader reader(*made.Value());
        REQUIRE(reader.desc.vertexCount == item.segments * 4);
        CHECK(reader.desc.sections[0].indexCount == item.segments * 6);
        const CylinderArc arc = MakeCylinderArc(100.0, static_cast<double>(item.degrees));
        const uint32 last = item.segments * 4 - 1;
        CHECK(NearVector(reader.Position(0), {0, arc.chord * 0.5, 20}));
        CHECK(NearVector(reader.Position(last), {0, arc.chord * -0.5, 20}));
        for (uint32 vertex = 0; vertex < reader.desc.vertexCount; ++vertex) {
            const Vec3 at = reader.Position(vertex);
            const Vec3 inward(static_cast<float>(arc.apothem) - at.x, -at.y, 0.0f);
            CHECK(math::Abs(static_cast<double>(inward.Length()) - arc.radius) < arc.radius * 1e-5);
            CHECK(Dot(reader.Normal(vertex), inward) > 0.0f);
            // 조각 안의 순서는 좌상, 좌하, 우하, 우상이다.
            const uint32 corner = vertex % 4;
            const uint32 column = vertex / 4 + (corner >= 2 ? 1 : 0);
            CHECK(Near(reader.TexCoord(vertex).x,
                       static_cast<double>(column) / static_cast<double>(item.segments)));
            CHECK(at.z == (corner == 0 || corner == 3 ? 20.0f : 0.0f));
        }

        CHECK(reader.FacesNormals());
    }
}

// 위젯 머티리얼의 파라미터 표를 가진 가짜 부모다.
struct WidgetMaterialTable {
    WidgetMaterialTable() noexcept : names(allocator), table(allocator) {
        ready = names.Initialize().IsOk() &&
                Add(MaterialParameterType::Texture, WidgetTextureParameter) &&
                Add(MaterialParameterType::Vector, WidgetTintParameter) &&
                Add(MaterialParameterType::Scalar, WidgetOpacityParameter);
        if (!ready) {
            return;
        }

        table[0].texture = 0;
        desc.parameters = table.View();
        desc.referencedTextureCount = 1;
        desc.textures = Span<const render::RenderTextureRef>(&texture, 1);
        desc.textureExtents = Span<const render::RenderTextureExtent>(&extent, 1);
        info.state = MaterialRenderState::Ready;
        info.desc = &desc;
        info.names = &names;
    }

    bool Add(MaterialParameterType type, StringView name) noexcept {
        auto interned = names.TryIntern(name);
        if (!interned || !table.TryEmplaceBack(allocator)) {
            return false;
        }

        MaterialParameterInfo& parameter = table.Last();
        parameter.key.parameterId = Guid{0x574944474554ull, table.Size()};
        parameter.type = type;
        parameter.name = interned.Value();
        return true;
    }

    SystemAllocator allocator;
    NamePool names;
    Array<MaterialParameterInfo> table;
    render::RenderTextureRef texture{SlotHandle{90, 1}};
    render::RenderTextureExtent extent{4, 4, 1};
    render::RenderMaterialDesc desc;
    MaterialRenderInfo info;
    bool ready = false;
};

// 렌더 장면과 월드 위젯 Subsystem이 같은 Inline 렌더 lane을 쓰는 World다. 원점에 40 × 20 위젯
// 하나가 있다.
struct SurfaceBench {
    SurfaceBench() noexcept : types(allocator), modules(types, allocator), buffer(allocator) {
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        laneStarted = lane.Start(config).IsOk();
        if (!laneStarted || !material.ready || !RegisterUiWorldTypes(modules)) {
            return;
        }

        const WorldSubsystemType subsystems[] = {RenderSceneSubsystem::Type(),
                                                 WorldWidgetSubsystem::Type()};
        WorldDesc desc;
        desc.name = "WorldWidgetSurfaceTests";
        desc.context = {0x574944, 6};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        auto linked =
            UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, resources, lane);
        if (!created || !linked || !linked.Value()->Start() || !created.Value()->Initialize()) {
            return;
        }

        connection = Move(linked.Value());
        world = Move(created.Value());
        for (const bool twoSided : {false, true}) {
            for (const WidgetBlendMode mode :
                 {WidgetBlendMode::Opaque, WidgetBlendMode::Masked, WidgetBlendMode::Transparent}) {
                Publish(WidgetSurfaceMaterialId(mode, twoSided));
            }
        }

        Publish(MaterialAsset);
        auto* scene = world->GetSubsystem<RenderSceneSubsystem>();
        widgets = world->GetSubsystem<WorldWidgetSubsystem>();
        if (scene == nullptr || widgets == nullptr || !scene->AttachConnection(connection.Get()) ||
            !world->BeginPlay() || !widgets->AttachRenderer(renderer)) {
            return;
        }

        WorldWidgetPlayerView view;
        view.rectSize = {100, 80};
        auto spawned = world->SpawnActor<Actor>();
        if (!spawned || !widgets->SetPlayerView(0, view)) {
            return;
        }

        actor = spawned.Value();
        auto added = world->AddComponent<WorldWidgetComponent>(actor);
        if (!added) {
            return;
        }

        component = added.Value();
        ready = Edit([](WorldWidgetComponent& widget) noexcept {
            auto sized = widget.SetDrawSize({40, 20});
            return sized ? widget.SetWidgetClass(ClassRef<UserWidget>::Of<UserWidget>())
                         : Move(sized);
        });
    }

    ~SurfaceBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        connection.Reset();
    }

    // 이 머티리얼을 Ready로 내놓는다.
    void Publish(AssetId asset) noexcept {
        FakeResources::Entry& entry = resources.Ensure(asset);
        entry.materialInfo = &material.info;
        entry.state = MaterialRenderState::Ready;
    }

    template <typename Change>
    bool Edit(Change&& change) noexcept {
        return world->With<WorldWidgetComponent>(component, change).IsOk();
    }

    // Tick → 위젯 그리기 → 장면 packet을 받아들인다. 앞 프레임의 변경은 사라진다.
    const render::SceneChangeList* Frame() noexcept {
        if (open) {
            connection->Commit(true);
            open = false;
        }

        (void)arena.Reset();
        buffer.Clear();
        if (!world->Tick(1.0 / 60.0) || !widgets->Draw(++frame, buffer)) {
            return nullptr;
        }

        connection->Update();
        open = connection->BuildFrame(arena, nullptr, nullptr, packets).IsOk();
        return open && packets.packets.Size() == 1 ? &packets.packets[0].changes : nullptr;
    }

    // UI 렌더러가 지금 그리는 타깃이다.
    render::RenderTextureRef Target() const noexcept {
        return render::RenderTextureRef{renderer.HandleOf(widgets->Resource(component)).slot};
    }

    render::RenderTextureRef Shown() noexcept {
        render::RenderTextureRef shown;
        (void)Edit([&](WorldWidgetComponent& widget) noexcept {
            shown = widget.SurfaceTexture();
            return Result<void>::Success();
        });
        return shown;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    render::testing::RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    UiLaneRenderer laneRenderer{allocator};
    LaneUiRenderer renderer{allocator, lane, laneRenderer};
    WidgetMaterialTable material;
    FakeResources resources;
    FrameArena arena{allocator};
    UiDrawBuffer buffer;
    UniquePtr<RenderSceneConnection> connection;
    UniquePtr<World> world;
    WorldWidgetSubsystem* widgets = nullptr;
    ObjectHandle actor;
    ObjectHandle component;
    RenderSceneFrame packets;
    uint64 frame = 0;
    bool laneStarted = false;
    bool open = false;
    bool ready = false;
};

// 추가된 프리미티브의 머티리얼 추가를 찾는다(없으면 null).
const render::RenderMaterialDesc* AddedMaterial(const render::SceneChangeList& changes) noexcept {
    if (changes.adds.Size() != 1 || changes.adds[0].desc.sectionMaterials.Size() != 1) {
        return nullptr;
    }

    for (const render::RenderMaterialAdd& add : changes.materialAdds) {
        if (add.id == changes.adds[0].desc.sectionMaterials[0]) {
            return &add.desc;
        }
    }

    return nullptr;
}

// WidgetTexture가 읽는 텍스처다.
render::RenderTextureRef BoundTexture(Span<const MaterialParameterInfo> parameters,
                                      Span<const render::RenderTextureRef> textures) noexcept {
    const int32 slot = static_cast<int32>(parameters[0].texture);
    return slot >= 0 && static_cast<usize>(slot) < textures.Size()
               ? textures[static_cast<usize>(slot)]
               : render::RenderTextureRef{};
}

// 그린 위젯은 그 프레임에 장면에 들어가고, 크기를 바꾸면 새 메시와 새 타깃이 한 packet에 실린다.
// 화면 공간이 되거나 꺼지거나 위젯이 없거나 렌더러를 떼면 장면에서 빠진다.
TEST(UiWorld_WidgetSurfaceFollowsTheWidget) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    const render::SceneChangeList* changes = bench.Frame();
    // 첫 프레임은 엔진 기본 머티리얼이 준비되기 전일 수 있다.
    if (changes == nullptr || changes->adds.IsEmpty()) {
        changes = bench.Frame();
    }

    REQUIRE(changes != nullptr);
    REQUIRE(changes->meshAdds.Size() == 1);
    const render::RenderMaterialDesc* material = AddedMaterial(*changes);
    REQUIRE(material != nullptr);
    const render::RenderTextureRef first = bench.Target();
    CHECK(!first.IsNull() && bench.Shown() == first);
    CHECK(BoundTexture(material->parameters, material->textures) == first);
    CHECK(changes->meshAdds[0].desc.bounds.extent == Vec3d(0.0, 20.0, 10.0));

    // 그대로면 보낼 것이 없다.
    changes = bench.Frame();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.IsEmpty() && changes->removes.IsEmpty() &&
          changes->materialUpdates.IsEmpty());

    REQUIRE(bench.Edit(
        [](WorldWidgetComponent& widget) noexcept { return widget.SetDrawSize({60, 20}); }));
    changes = bench.Frame();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.Size() == 1 && changes->removes.Size() == 1);
    REQUIRE(changes->meshAdds.Size() == 1 && changes->materialUpdates.Size() == 1);
    CHECK(changes->materialAdds.IsEmpty() && changes->materialRemoves.IsEmpty());
    CHECK(changes->meshAdds[0].desc.bounds.extent == Vec3d(0.0, 30.0, 10.0));
    const render::RenderTextureRef second = bench.Target();
    CHECK(!(second == first) && bench.Shown() == second);
    CHECK(BoundTexture(changes->materialUpdates[0].parameters,
                       changes->materialUpdates[0].textures) == second);

    const auto leaves = [&](bool gone) noexcept {
        const render::SceneChangeList* list = bench.Frame();
        return list != nullptr && list->removes.Size() == (gone ? 1u : 0u) &&
               list->adds.Size() == (gone ? 0u : 1u) && bench.Shown().IsNull() == gone;
    };
    const auto space = [&](bool screen) noexcept {
        return bench.Edit([screen](WorldWidgetComponent& widget) noexcept {
            widget.SetScreenSpace(screen);
            return Result<void>::Success();
        });
    };
    REQUIRE(space(true));
    CHECK(leaves(true));
    REQUIRE(space(false));
    CHECK(leaves(false));

    const auto enable = [&](bool enabled) noexcept {
        return bench.world
            ->With<Actor>(bench.actor,
                          [enabled](Actor& owner) noexcept { return owner.SetEnabled(enabled); })
            .IsOk();
    };
    REQUIRE(enable(false));
    CHECK(leaves(true));
    REQUIRE(enable(true));
    CHECK(leaves(false));

    // 위젯을 비우면 앞 그림이 남지 않는다.
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept { return widget.SetWidget({}); }));
    CHECK(leaves(true));
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        auto cleared = widget.SetWidgetClass({});
        return cleared ? widget.SetWidgetClass(ClassRef<UserWidget>::Of<UserWidget>())
                       : Move(cleared);
    }));
    CHECK(leaves(false));

    bench.widgets->DetachRenderer();
    CHECK(leaves(true));
}

// 면이 보이는 동안 컴포넌트를 지우면 장면에서 빠지고, 장면 자원이 남지 않는다.
TEST(UiWorld_WidgetSurfaceLeavesWithItsComponent) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Frame() != nullptr);
    REQUIRE(bench.Frame() != nullptr);
    REQUIRE(bench.connection->LiveSceneMeshes() == 1);
    REQUIRE(bench.world->DestroyComponent(bench.component));
    const render::SceneChangeList* changes = bench.Frame();
    REQUIRE(changes != nullptr);
    CHECK(changes->removes.Size() == 1 && changes->meshRemoves.Size() == 1);
    CHECK(bench.connection->LiveSceneMeshes() == 0 &&
          bench.connection->LiveMaterialInstances() == 0);
}

// 섞는 방법과 양면이 엔진 머티리얼을 고르고, 슬롯 0에 건 머티리얼이 그것을 이긴다. 저장되는
// override 값은 바뀌지 않는다.
TEST(UiWorld_WidgetSurfaceChoosesItsMaterial) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Frame() != nullptr);
    const auto shown = [&]() noexcept {
        AssetId parent;
        (void)bench.Frame();
        (void)bench.Edit([&](WorldWidgetComponent& widget) noexcept {
            const SharedPtr<SceneMaterialInstance> instance = widget.MaterialInstance(0);
            parent = instance ? instance->Parent() : AssetId{};
            CHECK(parent == widget.RenderMaterialAsset(0));
            return Result<void>::Success();
        });
        return parent;
    };
    for (const bool twoSided : {false, true}) {
        for (const WidgetBlendMode mode :
             {WidgetBlendMode::Opaque, WidgetBlendMode::Masked, WidgetBlendMode::Transparent}) {
            REQUIRE(bench.Edit([&](WorldWidgetComponent& widget) noexcept {
                widget.SetBlendMode(mode);
                widget.SetTwoSided(twoSided);
                return Result<void>::Success();
            }));
            CHECK(shown() == WidgetSurfaceMaterialId(mode, twoSided));
        }
    }

    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        CHECK(widget.NumOverrideMaterials() == 0);
        auto own = widget.CreateMaterialInstance(0);
        CHECK(own && own.Value() == widget.MaterialInstance(0));
        CHECK(widget.NumOverrideMaterials() == 0);
        return Result<void>::Success();
    }));

    REQUIRE(bench.Edit([&](WorldWidgetComponent& widget) noexcept {
        SoftObjectRef<MaterialBase> custom(bench.allocator);
        custom.asset = MaterialAsset;
        return widget.SetMaterial(0, custom);
    }));
    CHECK(shown() == MaterialAsset);

    // 직접 만든 인스턴스를 걸면 그것이 타깃을 받고, 빼면 놓는다.
    auto made = SceneMaterialInstance::TryCreate(MaterialAsset);
    REQUIRE(made);
    const SharedPtr<SceneMaterialInstance> given = made.Value();
    REQUIRE(bench.Edit([&](WorldWidgetComponent& widget) noexcept {
        return widget.SetMaterialInstance(0, given);
    }));
    REQUIRE(bench.Frame() != nullptr);
    REQUIRE(given->Parameters().Size() == 1);
    CHECK(given->Parameters()[0].usesRenderTexture &&
          given->Parameters()[0].renderTexture == bench.Target());
    REQUIRE(bench.Edit([&](WorldWidgetComponent& widget) noexcept {
        return widget.SetMaterialInstance(0, nullptr);
    }));
    CHECK(shown() == MaterialAsset);
    CHECK(!given->Parameters()[0].usesRenderTexture && given->Parameters()[0].texture.IsNull());
}

// 색과 불투명도는 다시 그리지 않고 머티리얼에 들어간다. 배경색은 타깃을 지우는 색이라 간격과 수동
// 다시 그리기를 기다리지 않고 다시 그린다.
TEST(UiWorld_WidgetSurfaceColors) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        widget.SetManualRedraw(true);
        widget.SetBlendMode(WidgetBlendMode::Transparent);
        return Result<void>::Success();
    }));
    REQUIRE(bench.Frame() != nullptr);
    REQUIRE(bench.Frame() != nullptr);
    CHECK(bench.buffer.PendingPassCount() == 0);

    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        CHECK(widget.SetOpacityFromTexture(2.0f).IsOk() && widget.OpacityFromTexture() == 1.0f);
        CHECK(widget.SetOpacityFromTexture(0.25f).IsOk());
        const LinearColor broken(platform::BitCast<float>(0x7FC00000u), 0.0f, 0.0f, 1.0f);
        CHECK(widget.SetTintColorAndOpacity(broken).Error() == ErrorCode::InvalidArgument);
        CHECK(widget.SetBackgroundColor(broken).Error() == ErrorCode::InvalidArgument);
        return widget.SetTintColorAndOpacity({0.5f, 1.0f, 1.0f, 0.75f});
    }));
    const render::SceneChangeList* changes = bench.Frame();
    REQUIRE(changes != nullptr);
    CHECK(changes->adds.IsEmpty() && bench.buffer.PendingPassCount() == 0);
    REQUIRE(changes->materialUpdates.Size() == 1);
    const Span<const MaterialParameterInfo> parameters = changes->materialUpdates[0].parameters;
    REQUIRE(parameters.Size() == 3);
    CHECK(parameters[1].defaults[0] == 0.5 && parameters[1].defaults[3] == 0.75);
    CHECK(parameters[2].defaults[0] == 0.25);

    const auto clear = [&](WidgetBlendMode mode) noexcept {
        LinearColor color;
        CHECK(bench.Edit([&](WorldWidgetComponent& widget) noexcept {
            widget.SetBlendMode(mode);
            color = widget.SurfaceClearColor();
            return Result<void>::Success();
        }));
        return color;
    };
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        return widget.SetBackgroundColor({1.0f, 0.5f, 0.0f, 0.5f});
    }));
    REQUIRE(bench.Frame() != nullptr);
    CHECK(bench.buffer.PendingPassCount() == 1);
    REQUIRE(bench.Frame() != nullptr);
    CHECK(bench.buffer.PendingPassCount() == 0);
    CHECK((clear(WidgetBlendMode::Transparent) == LinearColor(0.5f, 0.25f, 0.0f, 0.5f)));
    CHECK((clear(WidgetBlendMode::Opaque) == LinearColor(1.0f, 0.5f, 0.0f, 1.0f)));
    CHECK((clear(WidgetBlendMode::Masked) == LinearColor(0.0f, 0.0f, 0.0f, 0.0f)));
}

// 코드의 고정 id가 필수 콘텐츠 표와 같다. 어긋나면 쿠킹한 게임에서 월드 위젯이 기본 머티리얼로
// 보인다.
TEST(UiWorld_WidgetSurfaceMaterialAssets) {
    constexpr usize EnginePathBytes = 1024;
    constexpr uint64 MaxContentBytes = 1024u * 1024u;
    // 항목 하나의 path에서 id까지의 거리 상한이다.
    constexpr usize EntryBytes = 160;
    SystemAllocator allocator;
    char engine[EnginePathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine));
    REQUIRE(found);
    StringBuilder<> path(allocator);
    REQUIRE(
        path.TryAppendFormat("{}/Config/EngineContent.json5", StringView(engine, found.Value())));
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxContentBytes, bytes,
                          existed));
    REQUIRE(existed);
    const StringView content(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    const auto listed = [&](const char* asset, AssetId id) noexcept {
        StringBuilder<> key(allocator);
        StringBuilder<> value(allocator);
        if (!key.TryAppendFormat("\"{}\"", asset) || !value.TryAppendFormat("\"{}\"", id)) {
            return false;
        }

        const usize at = content.Find(key.View());
        if (at == StringView::NotFound) {
            return false;
        }

        const usize rest = content.ByteCount() - at;
        return content.SliceBytes(at, rest < EntryBytes ? rest : EntryBytes).Contains(value.View());
    };
    for (const WidgetSurfaceMaterial& material : WidgetSurfaceMaterials) {
        CHECK(listed(material.path, material.oneSided));
        CHECK(listed(material.twoSidedPath, material.twoSided));
    }
}

} // namespace world_widget_surface_tests_file

} // namespace rocks::ui
