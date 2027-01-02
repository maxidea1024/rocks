#include "RenderSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/RenderVisualizerLines.h>
#include <World/Primitives/RenderVisualizerSlot.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/DrawSphereComponent.generated.h>
#include <World/Primitives/DrawSphereComponent.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>
#include <WorldIntegration/Components/BillboardComponent.generated.h>
#include <WorldIntegration/Components/BillboardComponent.h>
#include <WorldIntegration/Components/ArrowComponent.h>
#include <WorldIntegration/Components/DrawFrustumComponent.generated.h>
#include <WorldIntegration/Components/DrawFrustumComponent.h>

// 렌더 장면의 시각화 컴포넌트 시험이다(Docs/Design/Renderer 39.5e절 RS13d2a): 게임 World 기본
// (hiddenInGame)은 없고, 보이면 Normal 집합에 Arrow 삼각형 94(UE 원뿔 32 + 원기둥 62)·DrawFrustum
// 선 12다. 화면 크기 배율은 가까운 view에서 줄이고, Editor World는 숨김과 상관없이 Editor 집합이다.
namespace rocks::test::render_scene_visualizer_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr usize ArrowTriangles = 32 + 15 * 2 + 16 * 2;
constexpr usize FrustumLines = 12;
constexpr double VisualizerTolerance = 1.0e-3;

// 집합 삼각형 꼭짓점의 가장 큰 x다.
double MaxTriangleX(const render::RenderSimpleElementSet& set) noexcept {
    double maxX = -1.0e30;
    for (const render::RenderSimpleTriangle& triangle : set.triangles) {
        maxX = math::Max(maxX, math::Max(triangle.a.x, math::Max(triangle.b.x, triangle.c.x)));
    }

    return maxX;
}

// 가까운 카메라(원점 뒤 100 cm, +X를 봄, 90° 시야)다.
uint32 NearView(void*, World&, Span<render::ViewDesc> views) noexcept {
    views[0].cameraLocation = Vec3d(-100.0, 0.0, 0.0);
    views[0].renderSize = IntVec2(256, 256);
    return 1;
}

TEST(WorldIntegration_RenderSceneSendsVisualizers) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    World& world = *rig.world;
    auto actor = world.SpawnActor<SceneActor>();
    REQUIRE(actor);
    auto arrow = world.AddComponent<ArrowComponent>(actor.Value());
    auto frustum = world.AddComponent<DrawFrustumComponent>(actor.Value());
    REQUIRE(arrow && frustum);
    REQUIRE(rig.scene->LiveVisualizers() == 2);
    // 들고 난 것은 한 번만 알려 준다.
    CHECK(rig.scene->TakeVisualizersChanged());
    CHECK(!rig.scene->TakeVisualizersChanged());

    // 기본은 게임에서 숨는다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(world.With<ArrowComponent>(
        arrow.Value(), [](ArrowComponent& value) noexcept { value.SetHiddenInGame(false); }));
    REQUIRE(
        world.With<DrawFrustumComponent>(frustum.Value(), [](DrawFrustumComponent& value) noexcept {
            value.SetHiddenInGame(false);
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    const render::RenderSimpleElementSet& set = frame.packets[0].simpleElements[0];
    CHECK(set.collection == render::RenderSimpleElementCollection::Normal &&
          set.group == render::RenderDepthGroup::World);
    REQUIRE(set.triangles.Size() == ArrowTriangles && set.lines.Size() == FrustumLines);
    // 화살표 끝은 크기 1 × 길이 80, 색은 기본 빨강이다.
    CHECK(math::Abs(MaxTriangleX(set) - ArrowComponent::DefaultArrowLength) <= VisualizerTolerance);
    CHECK(set.triangles[0].colors[0] == render::RenderSimpleColor(255, 0, 0));
    // 원평면 모서리: x 1000, |y| 1000 × tan 45°, |z| 그 / 1.333333.
    double maxY = 0.0;
    double maxZ = 0.0;
    double maxX = 0.0;
    for (const render::RenderSimpleLine& line : set.lines) {
        maxX = math::Max(maxX, math::Max(line.start.x, line.end.x));
        maxY = math::Max(maxY, math::Max(math::Abs(line.start.y), math::Abs(line.end.y)));
        maxZ = math::Max(maxZ, math::Max(math::Abs(line.start.z), math::Abs(line.end.z)));
    }

    CHECK(math::Abs(maxX - 1000.0) <= VisualizerTolerance);
    CHECK(math::Abs(maxY - 1000.0) <= VisualizerTolerance);
    CHECK(math::Abs(maxZ - 1000.0 / DrawFrustumComponent::DefaultFrustumAspectRatio) <= 1.0e-2);
    rig.connection->Commit(true);

#if ROCKS_WITH_EDITOR_DATA
    // 편집과 undo는 다음 프레임에 보인다.
    {
        using namespace component_edit_test_support;
        ComponentEditTarget target{&world, &world.Objects().Types(),
                                   &world.Objects().ObjectAllocator(), arrow.Value(),
                                   GeneratedType<ArrowComponent>::Id()};
        EditRecorder recorder(target);
        REQUIRE(target.Edit("arrowLength", ArrowComponent::DefaultArrowLength * 0.5f));
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].simpleElements.Size() == 1);
        CHECK(math::Abs(MaxTriangleX(frame.packets[0].simpleElements[0]) -
                        ArrowComponent::DefaultArrowLength * 0.5) <= VisualizerTolerance);
        rig.connection->Commit(true);
        REQUIRE(recorder.ready && recorder.Undo());
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].simpleElements.Size() == 1);
        CHECK(math::Abs(MaxTriangleX(frame.packets[0].simpleElements[0]) -
                        ArrowComponent::DefaultArrowLength) <= VisualizerTolerance);
        rig.connection->Commit(true);
    }
#endif

    // 화면 크기 배율: W = 100, Radius = 100 × 0.0025 / 1 = 0.25 → 화살표 길이 20.
    REQUIRE(world.With<ArrowComponent>(
        arrow.Value(), [](ArrowComponent& value) noexcept { value.SetScreenSizeScaled(true); }));
    REQUIRE(world.Tick(1.0 / 60.0));
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &NearView, nullptr, frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    CHECK(math::Abs(MaxTriangleX(frame.packets[0].simpleElements[0]) -
                    ArrowComponent::DefaultArrowLength * 0.25) <= VisualizerTolerance);
    rig.connection->Commit(true);

    // 프러스텀을 끄고 화살표를 지우면 없다.
    REQUIRE(
        world.With<DrawFrustumComponent>(frustum.Value(), [](DrawFrustumComponent& value) noexcept {
            value.SetFrustumEnabled(false);
        }));
    REQUIRE(world.DestroyComponent(arrow.Value()));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    CHECK(rig.scene->LiveVisualizers() == 1);
    rig.connection->Commit(true);
    CHECK(rig.scene->TakeVisualizersChanged());
    CHECK(!rig.scene->TakeVisualizersChanged());
    REQUIRE(rig.connection->WorldCount() == 1);
    CHECK(&rig.connection->WorldAt(0) == rig.scene);
    // 그림만 달라졌다는 알림도 같다.
    rig.scene->NotifyVisualizersChanged();
    CHECK(rig.scene->TakeVisualizersChanged());
    CHECK(!rig.scene->TakeVisualizersChanged());
}

// Billboard(39.5e절 RS13d2b): sprite 텍스처를 연결 사용자로 잡고 Ready일 때만 sprite 하나(반 크기
// 0.25 × UL·VL 텍셀, UV는 텍셀 / 크기, 흰색, 기준 0.5)를 싣는다. Failed는 없고, 지우면 사용자를
// 놓는다.
constexpr AssetId IconAsset{Guid{0x5253424200000000ull, 1}};
constexpr uint32 IconWidth = 64;
constexpr uint32 IconHeight = 32;

TEST(WorldIntegration_RenderSceneSendsBillboard) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    World& world = *rig.world;
    FakeResources::Entry& icon = rig.resources.Ensure(IconAsset);
    icon.textureState = TextureRenderState::Uploading;
    icon.dimension = graphics::TextureDimension::Texture2D;
    icon.textureWidth = IconWidth;
    icon.textureHeight = IconHeight;
    auto actor = world.SpawnActor<SceneActor>();
    REQUIRE(actor);
    auto billboard = world.AddComponent<BillboardComponent>(actor.Value());
    REQUIRE(billboard);
    REQUIRE(
        world.With<BillboardComponent>(billboard.Value(), [&](BillboardComponent& value) noexcept {
            SoftObjectRef<Texture> sprite(rig.allocator);
            value.SetHiddenInGame(false);
            REQUIRE(sprite.TryAssign(IconAsset, {}));
            REQUIRE(value.SetSprite(sprite));
            REQUIRE(value.SetUv(16.0f, 32.0f, 0.0f, 0.0f));
        }));

    // 아직 Uploading이라 그리지 않지만 사용자는 잡았다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    CHECK(icon.users == 1 && icon.streamedUsers == 0);
    rig.connection->Commit(true);

    // 꼬리만 올라온 그림은 흐리므로 더 기다린다.
    icon.textureState = TextureRenderState::Ready;
    icon.textureTailOnly = true;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);

    icon.textureTailOnly = false;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    const render::RenderSimpleElementSet& set = frame.packets[0].simpleElements[0];
    REQUIRE(set.sprites.Size() == 1);
    const render::RenderSimpleSprite& sprite = set.sprites[0];
    CHECK(sprite.texture.slot == rig.resources.TextureSlot(IconAsset));
    CHECK(math::Abs(sprite.sizeX - 8.0f) <= 1.0e-5f && math::Abs(sprite.sizeY - 8.0f) <= 1.0e-5f);
    CHECK(math::Abs(sprite.u0 - 0.25f) <= 1.0e-6f && math::Abs(sprite.u1 - 0.75f) <= 1.0e-6f &&
          sprite.v0 == 0.0f && sprite.v1 == 1.0f);
    CHECK(sprite.color == render::RenderSimpleColor(255, 255, 255) && sprite.maskReference == 0.5f);
    rig.connection->Commit(true);

    icon.textureState = TextureRenderState::Failed;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);

    // 지우면 목록에서 빠지고, 연결은 사용자 0인 텍스처를 받아들여진 packet의 lane 표지 뒤에 놓는다.
    REQUIRE(world.DestroyComponent(billboard.Value()));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.scene->LiveVisualizers() == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(icon.users == 0);
    rig.connection->Commit(true);
}

// World 모양(39.5e절 RS13d2c): 기본 숨김은 없고, 보이면 Box 선 12(원점 ± extent), Sphere 원 셋 × 변
// 16(반경 32), Capsule 원 둘 × 16 + 반원 넷 × 8 + 세로 넷(반경 34·반 높이 88)이다. 색은 모양 색,
// 두께는 lineThickness다.
template <typename Shape>
usize ShapeLines(SceneRig& rig, ObjectHandle shape) noexcept {
    World& world = *rig.world;
    (void)world.With<Shape>(shape, [](Shape& value) noexcept { value.SetHiddenInGame(false); });
    RenderSceneFrame frame;
    usize lines = 0;
    if (rig.Frame(frame) && frame.packets[0].simpleElements.Size() == 1) {
        lines = frame.packets[0].simpleElements[0].lines.Size();
    }

    rig.connection->Commit(true);
    (void)world.With<Shape>(shape, [](Shape& value) noexcept { value.SetHiddenInGame(true); });
    return lines;
}

// 고르지 않은 모양 선의 색이다(UE 0.5^2.2 배, 알파는 그대로).
Color DimmedShapeColor(Color base) noexcept {
    const LinearColor linear = LinearColor::FromSRGB(base);
    constexpr float factor = 0.2176376f; // 0.5^2.2
    return LinearColor(linear.r * factor, linear.g * factor, linear.b * factor, linear.a).ToSRGB();
}

TEST(WorldIntegration_RenderSceneSendsShapes) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    World& world = *rig.world;
    auto actor = world.SpawnActor<SceneActor>();
    REQUIRE(actor);
    auto box = world.AddComponent<BoxComponent>(actor.Value());
    auto sphere = world.AddComponent<SphereComponent>(actor.Value());
    auto capsule = world.AddComponent<CapsuleComponent>(actor.Value());
    auto drawn = world.AddComponent<DrawSphereComponent>(actor.Value());
    REQUIRE(box && sphere && capsule && drawn);
    REQUIRE(rig.scene->LiveVisualizers() == 4);
    REQUIRE(world.With<CapsuleComponent>(capsule.Value(), [](CapsuleComponent& value) noexcept {
        REQUIRE(value.SetCapsuleRadius(34.0f));
        REQUIRE(value.SetCapsuleHalfHeight(88.0f));
    }));
    REQUIRE(world.With<BoxComponent>(
        box.Value(), [](BoxComponent& value) noexcept { REQUIRE(value.SetLineThickness(2.0f)); }));

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(world.With<BoxComponent>(
        box.Value(), [](BoxComponent& value) noexcept { value.SetHiddenInGame(false); }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    const render::RenderSimpleElementSet& set = frame.packets[0].simpleElements[0];
    REQUIRE(set.lines.Size() == 12);
    double maxX = 0.0;
    for (const render::RenderSimpleLine& line : set.lines) {
        maxX = math::Max(maxX, math::Max(math::Abs(line.start.x), math::Abs(line.end.x)));
        CHECK(line.thickness == 2.0f);
    }

    CHECK(math::Abs(maxX - BoxComponent::DefaultBoxHalfExtent) <= VisualizerTolerance);
    // 고르지 않은 모양은 선형으로 0.5^2.2 배 어둡다(UE ApplySelectionIntensity).
    const Color shapeColor = DimmedShapeColor(ShapeComponent::DefaultShapeColor);
    CHECK(set.lines[0].color ==
          render::RenderSimpleColor(shapeColor.r, shapeColor.g, shapeColor.b, shapeColor.a));
    rig.connection->Commit(true);
    REQUIRE(world.With<BoxComponent>(
        box.Value(), [](BoxComponent& value) noexcept { value.SetHiddenInGame(true); }));

    CHECK(ShapeLines<SphereComponent>(rig, sphere.Value()) == 3 * 16);
    // 보이기만 하는 구도 구와 같은 선이다.
    CHECK(ShapeLines<DrawSphereComponent>(rig, drawn.Value()) == 3 * 16);
    CHECK(ShapeLines<CapsuleComponent>(rig, capsule.Value()) == 2 * 16 + 4 * 8 + 4);
}

// 편집 요소 picking(Renderer 49.8절 SP-RN2c): 시각화 요소의 hitProxy는 칸 + 1이고,
// NoteEditorPickFrame이 칸 → 컴포넌트 표를 고리에 남긴다. 없는 프레임·빈 칸·요소 0은 없음이고,
// 고리가 차면 가장 오래된 프레임을 버린다.
bool FoundVisualizer(RenderSceneSubsystem& scene, uint64 frame, uint32 element,
                     ObjectHandle expected) noexcept {
    const Optional<ObjectHandle> found = scene.FindVisualizerComponent(frame, element);
    return found.HasValue() && found.Value() == expected;
}

TEST(WorldIntegration_RenderSceneVisualizerPickIds) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    World& world = *rig.world;
    auto actor = world.SpawnActor<SceneActor>();
    REQUIRE(actor);
    auto arrow = world.AddComponent<ArrowComponent>(actor.Value());
    auto frustum = world.AddComponent<DrawFrustumComponent>(actor.Value());
    auto box = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(arrow && frustum && box);
    REQUIRE(world.With<ArrowComponent>(
        arrow.Value(), [](ArrowComponent& value) noexcept { value.SetHiddenInGame(false); }));
    REQUIRE(
        world.With<DrawFrustumComponent>(frustum.Value(), [](DrawFrustumComponent& value) noexcept {
            value.SetHiddenInGame(false);
        }));

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    const render::RenderSimpleElementSet& set = frame.packets[0].simpleElements[0];
    REQUIRE(set.triangles.Size() == ArrowTriangles && set.lines.Size() == FrustumLines);
    for (const render::RenderSimpleTriangle& triangle : set.triangles) {
        CHECK(triangle.hitProxy == 1);
    }

    for (const render::RenderSimpleLine& line : set.lines) {
        CHECK(line.hitProxy == 2);
    }

    RenderSceneSubsystem& scene = *rig.scene;
    CHECK(scene.NoteEditorPickFrame(0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.NoteEditorPickFrame(10));
    rig.connection->Commit(true);
    CHECK(FoundVisualizer(scene, 10, 1, arrow.Value()));
    CHECK(FoundVisualizer(scene, 10, 2, frustum.Value()));
    // 요소를 내지 않은 칸(숨은 box)은 표에 없다 — 표는 빌드가 id를 매긴 칸만이다.
    CHECK(!scene.FindVisualizerComponent(10, 3).HasValue());
    CHECK(!scene.FindVisualizerComponent(10, 0).HasValue());
    CHECK(!scene.FindVisualizerComponent(10, 4).HasValue());
    CHECK(!scene.FindVisualizerComponent(11, 1).HasValue());
    CHECK(!scene.FindVisualizerComponent(0, 1).HasValue());

    // 지운 칸은 다음 표에서 비고, 앞 프레임 표는 그대로다. 빌드 뒤·표 찍기 전에 새 컴포넌트가
    // 그 칸을 다시 써도 표는 빌드 때의 것이다(id 1은 이 프레임에 아무 요소도 가리키지 않았다).
    REQUIRE(world.DestroyComponent(arrow.Value()));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    CHECK(frame.packets[0].simpleElements[0].triangles.IsEmpty());
    CHECK(frame.packets[0].simpleElements[0].lines[0].hitProxy == 2);
    auto reused = world.AddComponent<ArrowComponent>(actor.Value());
    REQUIRE(reused);
    REQUIRE(world.With<ArrowComponent>(
        reused.Value(), [](ArrowComponent& value) noexcept { value.SetHiddenInGame(false); }));
    REQUIRE(scene.NoteEditorPickFrame(11));
    rig.connection->Commit(true);
    CHECK(!scene.FindVisualizerComponent(11, 1).HasValue());
    CHECK(FoundVisualizer(scene, 11, 2, frustum.Value()));
    CHECK(FoundVisualizer(scene, 10, 1, arrow.Value()));

    // 고리(VisualizerPickFrameCount칸): 12–18을 더하면 10이 빠지고 11은 남는다.
    for (uint64 next = 12; next < 12 + VisualizerPickFrameCount - 1; ++next) {
        REQUIRE(scene.NoteEditorPickFrame(next));
    }

    CHECK(!scene.FindVisualizerComponent(10, 2).HasValue());
    CHECK(FoundVisualizer(scene, 11, 2, frustum.Value()));
    CHECK(FoundVisualizer(scene, 12 + VisualizerPickFrameCount - 2, 2, frustum.Value()));
}

// 편집 World는 hiddenInGame이어도 보이고 편집 수집(PC9a)이다.
TEST(WorldIntegration_RenderSceneEditorVisualizers) {
    SceneRig rig;
    REQUIRE(rig.StartConnection());
    WorldDesc desc;
    desc.name = "RenderSceneEditor";
    desc.context = {0x52534345ull, 3};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = WorldKind::Editor;
    desc.subsystems = Span<const WorldSubsystemType>(rig.subsystems, SceneRigSubsystemCount);
    auto created = UniquePtr<World>::TryMake(rig.allocator, rig.allocator, rig.types, desc);
    REQUIRE(created && created.Value()->Initialize());
    rig.secondWorld = Move(created.Value());
    World& editor = *rig.secondWorld;
    auto* scene = editor.GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(scene != nullptr && scene->AttachConnection(rig.connection.Get()));
    auto actor = editor.SpawnActor<SceneActor>();
    REQUIRE(actor);
    REQUIRE(editor.AddComponent<ArrowComponent>(actor.Value()));
    RenderSceneFrame frame;
    (void)rig.arena.Reset();
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(!frame.packets.IsEmpty());
    const render::RendererFramePacket* packet = nullptr;
    for (const render::RendererFramePacket& candidate : frame.packets) {
        if (candidate.scene == scene->SceneId()) {
            packet = &candidate;
        }
    }

    REQUIRE(packet != nullptr && packet->simpleElements.Size() == 1);
    CHECK(packet->simpleElements[0].collection == render::RenderSimpleElementCollection::Editor);
    CHECK(packet->simpleElements[0].triangles.Size() == ArrowTriangles);
    rig.connection->Commit(true);

    // 모양 선은 선택 표시를 따른다(UE GetViewSelectionColor): 없으면 어두운 모양 색, Selected는
    // 선택색, Subdued는 하위 선택색, None으로 되돌리면 다시 모양 색이다.
    auto box = editor.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(box);
    const render::ViewDesc defaults;
    const struct {
        EditorSelectionMark mark;
        Color color;
    } cases[] = {{EditorSelectionMark::None, DimmedShapeColor(ShapeComponent::DefaultShapeColor)},
                 {EditorSelectionMark::Selected, defaults.editorSelectionColor.ToSRGB()},
                 {EditorSelectionMark::Subdued, defaults.editorSubduedSelectionColor.ToSRGB()},
                 {EditorSelectionMark::None, DimmedShapeColor(ShapeComponent::DefaultShapeColor)}};
    for (const auto& expected : cases) {
        scene->SetEditorSelection(box.Value(), expected.mark);
        (void)rig.arena.Reset();
        rig.connection->Update();
        REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
        const render::RenderSimpleLine* line = nullptr;
        for (const render::RendererFramePacket& candidate : frame.packets) {
            if (candidate.scene == scene->SceneId() && candidate.simpleElements.Size() == 1 &&
                candidate.simpleElements[0].lines.Size() == 12) {
                line = &candidate.simpleElements[0].lines[0];
            }
        }

        REQUIRE(line != nullptr);
        CHECK(line->color == render::RenderSimpleColor(expected.color.r, expected.color.g,
                                                       expected.color.b, expected.color.a));
        rig.connection->Commit(true);
    }

    REQUIRE(scene->AttachConnection(nullptr));
}

// 요소를 스스로 담는 컴포넌트(39.5e절 RS13d2d, RS13d2e)다. sprite가 있으면 면과 그림도 담는다.
class LineDrawingComponent final : public PrimitiveComponent {
    ROCKS_NATIVE_TYPE(LineDrawingComponent, PrimitiveComponent, 0x6e2b9d40c7f1835aull,
                      0xb4083fd52a9e671cull)

public:
    explicit LineDrawingComponent(Allocator& allocator) noexcept : PrimitiveComponent(allocator) {
    }

    Result<void> CollectVisualizerLines(RenderVisualizerLines& out) const noexcept override {
        const Color green(0, 192, 48);
        if (auto line = out.AddLine(Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0), green, 2.0f, 0.5f);
            !line) {
            return line;
        }

        if (auto point = out.AddPoint(Vec3d(7.0, 8.0, 9.0), green, 6.0f); !point) {
            return point;
        }

        if (sprite.IsNull()) {
            return Result<void>::Success();
        }

        if (auto face = out.AddTriangle(Vec3d(), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                                        Color(0, 192, 48, 64));
            !face) {
            return face;
        }

        return out.AddSprite(Vec3d(0.0, 0.0, 100.0), 125.0, out.SelectionColor());
    }

    AssetId VisualizerSprite() const noexcept override {
        return sprite;
    }

    AssetId sprite;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override {
        return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
    }

    Result<void> CreateSystemState(SystemStateKind kind) noexcept override {
        return kind == SystemStateKind::Render
                   ? visualizer_.Create(GetWorld(), Handle(), RenderVisualizerKind::Lines)
                   : PrimitiveComponent::CreateSystemState(kind);
    }

    void DestroySystemState(SystemStateKind kind) noexcept override {
        if (kind == SystemStateKind::Render) {
            visualizer_.Destroy(HasWorld() ? &GetWorld() : nullptr);
            return;
        }

        PrimitiveComponent::DestroySystemState(kind);
    }

private:
    RenderVisualizerSlot visualizer_;
};

TEST(WorldIntegration_RenderSceneSendsComponentLines) {
    SceneRig rig;
    auto token = RegisterNativeClass<LineDrawingComponent>(rig.types);
    REQUIRE(token);
    REQUIRE(rig.Begin());
    World& world = *rig.world;
    auto actor = world.SpawnActor<SceneActor>();
    REQUIRE(actor);
    // 선을 담지 않는 종류가 앞 칸을 차지해 hit proxy가 1과 다르다.
    auto arrow = world.AddComponent<ArrowComponent>(actor.Value());
    auto drawing = world.AddComponent<LineDrawingComponent>(actor.Value());
    REQUIRE(arrow && drawing);

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    const render::RenderSimpleElementSet& set = frame.packets[0].simpleElements[0];
    REQUIRE(set.lines.Size() == 1 && set.points.Size() == 1);
    CHECK(set.triangles.IsEmpty() && set.sprites.IsEmpty());
    const render::RenderSimpleLine& line = set.lines[0];
    CHECK(line.start == Vec3d(1.0, 2.0, 3.0) && line.end == Vec3d(4.0, 5.0, 6.0));
    CHECK(line.color == render::RenderSimpleColor(0, 192, 48));
    CHECK(line.thickness == 2.0f && line.depthBias == 0.5f && line.hitProxy == 2);
    const render::RenderSimplePoint& point = set.points[0];
    CHECK(point.position == Vec3d(7.0, 8.0, 9.0) && point.size == 6.0f);
    CHECK(point.color == render::RenderSimpleColor(0, 192, 48) && point.hitProxy == 2);
    rig.connection->Commit(true);

    // 텍스처가 준비되기 전에는 면만 보내고, 준비되면 그림도 보낸다. 색은 화면의 선택색이다.
    FakeResources::Entry& icon = rig.resources.Ensure(IconAsset);
    icon.textureState = TextureRenderState::Uploading;
    icon.dimension = graphics::TextureDimension::Texture2D;
    icon.textureWidth = IconWidth;
    icon.textureHeight = IconHeight;
    REQUIRE(world.With<LineDrawingComponent>(
        drawing.Value(), [](LineDrawingComponent& value) noexcept { value.sprite = IconAsset; }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    CHECK(frame.packets[0].simpleElements[0].sprites.IsEmpty() && icon.users == 1);
    rig.connection->Commit(true);
    icon.textureState = TextureRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    const render::RenderSimpleElementSet& drawn = frame.packets[0].simpleElements[0];
    REQUIRE(drawn.triangles.Size() == 1 && drawn.sprites.Size() == 1);
    CHECK(drawn.triangles[0].b == Vec3d(1.0, 0.0, 0.0) && drawn.triangles[0].hitProxy == 2);
    for (const uint32 color : drawn.triangles[0].colors) {
        CHECK(color == render::RenderSimpleColor(0, 192, 48, 64));
    }

    const render::RenderSimpleSprite& sprite = drawn.sprites[0];
    const Color selection = render::ViewDesc().editorSelectionColor.ToSRGB();
    CHECK(sprite.position == Vec3d(0.0, 0.0, 100.0) && sprite.hitProxy == 2);
    CHECK(sprite.sizeX == 125.0f && sprite.sizeY == 125.0f && sprite.maskReference == 0.5f);
    CHECK(sprite.texture.slot == rig.resources.TextureSlot(IconAsset));
    CHECK(sprite.color ==
          render::RenderSimpleColor(selection.r, selection.g, selection.b, selection.a));
    rig.connection->Commit(true);

    // 숨기면 묻지 않는다.
    REQUIRE(world.With<LineDrawingComponent>(
        drawing.Value(), [](LineDrawingComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);
    rig.world.Reset();
    CHECK(rig.types.Unregister(token.Value()).IsOk());
}

} // namespace rocks::test::render_scene_visualizer_tests_file
