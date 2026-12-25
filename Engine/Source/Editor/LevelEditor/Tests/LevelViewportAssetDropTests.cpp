#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Viewport/LevelViewportAssetDrop.h"
#include "../Private/Viewport/LevelViewportDropLocation.h"
#include "../Private/Viewport/LevelViewportFocus.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportViewFill.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 레벨 viewport 에셋 끌어 놓기 시험이다(Docs/Design/RocksStrata 42.10절 8): 자리(원근 가운데와
// 가장자리, 직교, 닿은 것 없음, 투영할 수 없는 view), 판정과 까닭 글, 놓기(결과 도착, 카메라를
// 움직인 뒤 온 결과, 거부, 한 번 잃음과 두 번 잃음, 받아들여지지 않은 프레임 뒤 다시 싣기, 레벨이
// 바뀜, 클릭 번호, 여러 에셋, 장면 없음, 기다리는 사이 종류가 빠짐).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_viewport_asset_drop_tests_file {

using editor::AssetDragItem;
using editor::AssetDragOperation;
using editor::AssetKindRegistry;
using editor::AssetKindToken;
using editor::EditCommands;
using editor::EditDocuments;
using editor::EditorViewportCamera;
using editor::EditorViewportProjection;
using editor::EditorViewportType;
using editor::LevelViewportAssetDrop;
using editor::LevelViewportDropLocation;
using editor::OutlinerActions;
using editor::OutlinerEditTarget;
using editor::WorldCommands;
using editor::WorldDocument;

namespace {

constexpr double DropFrameSeconds = 1.0 / 60.0;
constexpr IntVec2 DropViewSize(800, 400);
constexpr IntVec2 DropPixel(600, 100);
constexpr float DropDepth = 500.0f;
// 위치 비교 허용치(cm)다.
constexpr double DropTolerance = 1.0e-6;
constexpr AssetId CubeAsset{Guid{0xC195DD6C2E09400Cull, 0x83B1218178B627D1ull}};
constexpr AssetId BallAsset{Guid{0x9F2DAAB65B0C4E2Eull, 0x8FCB8653934FEC46ull}};

struct DropTryout final : editor::ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return inProgress;
    }

    bool inProgress = false;
};

bool Near(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() <= DropTolerance;
}

// 에셋 형식 자리에는 이 모듈이 아는 아무 타입이나 쓴다(판정은 id만 본다). 놓을 수 있는
// 형식(PlaceableType)과 놓을 수 없는 형식(OtherType)이다.
TypeId PlaceableType() noexcept {
    return ObjectTypeIdOf<TriggerBox>();
}

TypeId OtherType() noexcept {
    return ObjectTypeIdOf<PointLight>();
}

// 편집 World 하나와 그 문서·명령, 에셋 종류 둘, 끌어 놓기다.
struct DropFixture {
    DropFixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents),
          kinds(allocator, nullptr),
          drop(allocator, {.kinds = &kinds,
                           .tryout = &tryout,
                           .target = Delegate<OutlinerEditTarget()>::CreateLambda(
                               [this]() noexcept { return Target(); })}) {
        registered =
            RegisterWorldTypes(modules).IsOk() && RegisterWorldIntegrationTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelViewportAssetDrop";
        desc.context = {0x4C5641445231ull, 1u};
        desc.timeStep = {DropFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~DropFixture() {
        if (document && started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk() || !documents.Register(*document).IsOk()) {
            return false;
        }

        started = true;
        open = true;
        auto placeableKind = kinds.Register(
            {.type = PlaceableType(),
             .displayName = Text::FromValue("Mesh"),
             .placement = {.actor = ObjectTypeIdOf<StaticMeshActor>(), .rootField = "staticMesh"}});
        auto otherKind =
            kinds.Register({.type = OtherType(), .displayName = Text::FromValue("Material")});
        if (!placeableKind || !otherKind) {
            return false;
        }

        placeable = Move(placeableKind.Value());
        other = Move(otherKind.Value());
        return true;
    }

    OutlinerEditTarget Target() noexcept {
        return open ? OutlinerEditTarget{.allocator = &allocator,
                                         .world = world.Get(),
                                         .document = document.Get(),
                                         .commands = &commands,
                                         .structure = &structure}
                    : OutlinerEditTarget{};
    }

    SharedPtr<AssetDragOperation> Drag(Span<const AssetDragItem> items) noexcept {
        auto made = SharedPtr<AssetDragOperation>::TryMake(allocator, allocator,
                                                           SharedPtr<ui::TextShaper>());
        CHECK(made.IsOk());
        if (!made) {
            return {};
        }

        CHECK(made.Value()->Initialize(items, Text::FromValue("Assets")).IsOk());
        return Move(made.Value());
    }

    SharedPtr<AssetDragOperation> CubeDrag() noexcept {
        const AssetDragItem items[] = {
            {.path = "/Game/Meshes/Cube", .asset = CubeAsset, .type = PlaceableType()}};
        return Drag(items);
    }

    // 다음 프레임에 싣고 받아들여진 뒤 요청 번호를 돌려준다(실은 것이 하나가 아니면 0).
    uint64 Send() noexcept {
        Array<render::EditorPickRequest> out(allocator);
        CHECK(drop.Collect(camera, DropViewSize, out));
        if (out.Size() != 1) {
            return 0;
        }

        CHECK(out[0].kind == render::EditorPickKind::Point);
        CHECK(out[0].point == DropPixel);
        drop.NoteDrawn();
        return out[0].request;
    }

    bool Apply(uint64 request, bool hit = true,
               render::EditorPickStatus status = render::EditorPickStatus::Ok) noexcept {
        render::EditorPickResult result(allocator);
        result.request = request;
        result.status = status;
        result.depthValid = hit;
        result.sceneDepth = DropDepth;
        return drop.ApplyResult(result);
    }

    usize Records() const noexcept {
        return document->History().UndoCount();
    }

    // 고른 Actor 하나의 위치다(하나가 아니면 유한하지 않은 자리 대신 먼 자리).
    Vec3d SelectedLocation() noexcept {
        const Vec3d none(-1.0e9, 0.0, 0.0);
        if (document->Selection().Count() != 1) {
            return none;
        }

        auto root = world->With<Actor>(document->Selection().Elements()[0],
                                       [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return none;
        }

        auto at = world->With<SceneComponent>(
            root.Value(), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return at ? at.Value() : none;
    }

    AssetId MeshOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return {};
        }

        auto mesh =
            world->With<StaticMeshComponent>(root.Value(), [](StaticMeshComponent& value) noexcept {
                return value.GetStaticMesh().asset;
            });
        return mesh ? mesh.Value() : AssetId{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    AssetKindRegistry kinds;
    AssetKindToken placeable;
    AssetKindToken other;
    DropTryout tryout;
    EditorViewportCamera camera;
    LevelViewportAssetDrop drop;
    bool registered = false;
    bool started = false;
    bool open = false;
};

Vec3d HitAt(const EditorViewportCamera& camera) noexcept {
    return LevelViewportDropLocation(camera, DropViewSize, DropPixel, Optional<float>(DropDepth));
}

Vec3d MissAt(const EditorViewportCamera& camera) noexcept {
    return LevelViewportDropLocation(camera, DropViewSize, DropPixel, Optional<float>());
}

} // namespace

// 깊이가 있으면 그 픽셀 아래 앞 방향 거리만큼 앞이고, 없으면 원근은 광선 길이로 배치 거리만큼,
// 직교는 카메라 위치를 지나는 평면이다.
TEST(LevelViewportDropLocation_ProjectsThePixel) {
    const IntVec2 pixels[] = {{400, 200}, {0, 0}, {799, 399}, {600, 100}};
    EditorViewportCamera camera;
    const EditorViewportType cameraTypes[] = {EditorViewportType::Perspective,
                                              EditorViewportType::Top, EditorViewportType::Front};
    for (const EditorViewportType type : cameraTypes) {
        camera.type = type;
        camera.ortho.location = Vec3d(30.0, -20.0, 10.0);
        const auto projection = EditorViewportProjection::Make(camera, DropViewSize);
        REQUIRE(projection.HasValue());
        const Vec3d forward = projection.Value().Axes().forward;
        const bool perspective = type == EditorViewportType::Perspective;
        for (const IntVec2 pixel : pixels) {
            // 직교 깊이는 광선 시작점에서 잰다.
            const float depth =
                perspective
                    ? DropDepth
                    : static_cast<float>(editor::EditorViewportOrthoDepthHalfRange) + DropDepth;
            const Vec3d hit =
                LevelViewportDropLocation(camera, DropViewSize, pixel, Optional<float>(depth));
            const Optional<Vec2d> back = projection.Value().WorldToPixel(hit);
            REQUIRE(back.HasValue());
            CHECK(math::Abs(back.Value().x - static_cast<double>(pixel.x) - 0.5) <= 1.0e-6);
            CHECK(math::Abs(back.Value().y - static_cast<double>(pixel.y) - 0.5) <= 1.0e-6);
            CHECK(math::Abs(Dot(hit - camera.ViewLocation(), forward) -
                            static_cast<double>(DropDepth)) <= 1.0e-6);

            const Vec3d miss =
                LevelViewportDropLocation(camera, DropViewSize, pixel, Optional<float>());
            const Vec3d away = miss - camera.ViewLocation();
            if (perspective) {
                CHECK(math::Abs(away.Length() - editor::LevelViewportPlacementDistance) <= 1.0e-6);
            } else {
                CHECK(math::Abs(Dot(away, forward)) <= 1.0e-6);
            }
        }
    }

    // 크기가 없으면 투영할 수 없어 화면 가운데 자리다.
    camera.type = EditorViewportType::Perspective;
    CHECK(LevelViewportDropLocation(camera, IntVec2(), IntVec2(), Optional<float>(DropDepth)) ==
          editor::LevelViewportPlacementLocation(camera));
}

TEST(LevelViewportAssetDrop_JudgesEveryItem) {
    DropFixture fixture;
    REQUIRE(fixture.Start());
    const AssetDragItem cube{
        .path = "/Game/Meshes/Cube", .asset = CubeAsset, .type = PlaceableType()};
    const AssetDragItem material{
        .path = "/Game/Materials/Red", .asset = BallAsset, .type = OtherType()};
    const AssetDragItem unknown{
        .path = "/Game/Other/Thing", .asset = BallAsset, .type = ObjectTypeIdOf<Actor>()};
    const AssetDragItem folder{.path = "/Game/Meshes"};
    struct Row {
        AssetDragItem second;
        StringView reason;
    };
    const Row rows[] = {{material, "{Kind} assets cannot be placed in a level."},
                        {unknown, "This asset cannot be placed in a level."},
                        {folder, "Folders cannot be placed in a level."}};
    const auto reasonOf = [](const AssetDragOperation& drag) noexcept {
        return drag.ShownText().SourcePattern();
    };

    // 놓을 수 있는 것과 섞여도 거부하고, 놓아도 아무것도 생기지 않는다.
    for (const Row& row : rows) {
        const AssetDragItem items[] = {cube, row.second};
        const auto drag = fixture.Drag(items);
        CHECK(fixture.drop.Judge(*drag) == ui::DragOverReply::Reject);
        CHECK(drag->Verdict() == ui::DragOverReply::Reject);
        CHECK(reasonOf(*drag) == row.reason);
        CHECK(!fixture.drop.Drop(*drag, DropPixel));
        CHECK(!fixture.drop.HasPending());
    }

    const auto drag = fixture.CubeDrag();
    CHECK(fixture.drop.Judge(*drag) == ui::DragOverReply::Accept);
    CHECK(reasonOf(*drag) == "Assets");
    fixture.tryout.inProgress = true;
    CHECK(fixture.drop.Judge(*drag) == ui::DragOverReply::Reject);
    CHECK(reasonOf(*drag) == "Stop the tryout to place assets.");
    fixture.tryout.inProgress = false;
    fixture.open = false;
    CHECK(fixture.drop.Judge(*drag) == ui::DragOverReply::Reject);
    CHECK(reasonOf(*drag) == "Open a level to place assets.");
    CHECK(!fixture.drop.Drop(*drag, DropPixel));
    CHECK(fixture.Records() == 0);
}

// 놓은 것은 결과가 와야 생기고, 자리는 요청을 실은 프레임의 카메라로 푼다. 기록은 하나다.
TEST(LevelViewportAssetDrop_PlacesWhereTheResultHit) {
    DropFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    CHECK(fixture.drop.HasPending());
    CHECK(fixture.Records() == 0);

    const EditorViewportCamera sent = fixture.camera;
    const uint64 request = fixture.Send();
    REQUIRE(request >= LevelViewportAssetDrop::FirstRequest);
    // 보낸 것은 다시 싣지 않는다. 그 사이 카메라가 움직인다.
    fixture.camera.perspective.location = Vec3d(9000.0, 0.0, 0.0);
    Array<render::EditorPickRequest> again(fixture.allocator);
    REQUIRE(fixture.drop.Collect(fixture.camera, DropViewSize, again));
    CHECK(again.IsEmpty());

    // 클릭 picking의 번호는 이쪽 것이 아니다.
    CHECK(!fixture.Apply(1));
    CHECK(fixture.drop.HasPending());

    CHECK(fixture.Apply(request));
    CHECK(!fixture.drop.HasPending());
    CHECK(fixture.drop.FinishedDrops() == 1);
    CHECK(Near(fixture.SelectedLocation(), HitAt(sent)));
    CHECK(fixture.MeshOf(fixture.document->Selection().Elements()[0]) == CubeAsset);
    CHECK(fixture.Records() == 1);
    CHECK(fixture.document->History().NextUndoTitle() == OutlinerActions::DropTitle);

    // 같은 결과가 또 와도 이쪽 번호라 클릭으로 넘기지 않고, 다시 놓지 않는다.
    CHECK(fixture.Apply(request));
    CHECK(fixture.Records() == 1);

    // 닿은 것이 없으면 커서 쪽 배치 거리다.
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    CHECK(fixture.Apply(fixture.Send(), false));
    CHECK(Near(fixture.SelectedLocation(), MissAt(fixture.camera)));
}

TEST(LevelViewportAssetDrop_KeepsTheDropWhenPickingFails) {
    DropFixture fixture;
    REQUIRE(fixture.Start());

    // 렌더러가 거부하면 닿은 것이 없는 자리에 놓는다.
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    CHECK(fixture.Apply(fixture.Send(), true, render::EditorPickStatus::Rejected));
    CHECK(Near(fixture.SelectedLocation(), MissAt(fixture.camera)));
    CHECK(fixture.Records() == 1);

    // 한 번 잃으면 새 번호로 다시 묻고, 앞 번호의 늦은 결과는 버린다.
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    // 아직 보내지 않은 것은 잃은 결과의 것이 아니다.
    fixture.drop.OnResultLost();
    const uint64 lost = fixture.Send();
    fixture.drop.OnResultLost();
    CHECK(fixture.Records() == 1);
    const uint64 retry = fixture.Send();
    CHECK(retry != 0 && retry != lost);
    CHECK(fixture.Apply(lost, false));
    CHECK(fixture.drop.HasPending());
    CHECK(fixture.Apply(retry));
    CHECK(Near(fixture.SelectedLocation(), HitAt(fixture.camera)));
    CHECK(fixture.Records() == 2);

    // 두 번 잃으면 닿은 것이 없는 자리에 놓는다.
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    CHECK(fixture.Send() != 0);
    fixture.drop.OnResultLost();
    CHECK(fixture.Send() != 0);
    fixture.drop.OnResultLost();
    CHECK(!fixture.drop.HasPending());
    CHECK(Near(fixture.SelectedLocation(), MissAt(fixture.camera)));
    CHECK(fixture.Records() == 3);
}

// 받아들여지지 않은 프레임의 요청은 다음 프레임에 그 프레임의 카메라로 다시 싣는다. 싣지 못한
// 프레임이 그려져도 보냄이 되지 않는다.
TEST(LevelViewportAssetDrop_CollectsAgainAfterADroppedFrame) {
    DropFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    Array<render::EditorPickRequest> skipped(fixture.allocator);
    REQUIRE(fixture.drop.Collect(fixture.camera, DropViewSize, skipped));
    REQUIRE(skipped.Size() == 1);
    fixture.drop.ReleaseLoaded();
    fixture.drop.NoteDrawn();

    // 요청 배열을 늘리지 못하면 아무것도 더하지 않는다.
    test::NFailAllocator failing(fixture.allocator);
    failing.FailFromAttempt(1);
    Array<render::EditorPickRequest> none(failing);
    CHECK(!fixture.drop.Collect(fixture.camera, DropViewSize, none));
    CHECK(none.IsEmpty());
    fixture.drop.NoteDrawn();

    fixture.camera.perspective.location = Vec3d(100.0, 200.0, 300.0);
    const uint64 request = fixture.Send();
    CHECK(request == skipped[0].request);
    CHECK(fixture.Apply(request));
    CHECK(Near(fixture.SelectedLocation(), HitAt(fixture.camera)));
}

TEST(LevelViewportAssetDrop_CancelsWithTheLevelAndTheKind) {
    DropFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    const uint64 old = fixture.Send();
    fixture.drop.Clear();
    CHECK(!fixture.drop.HasPending());
    CHECK(fixture.Apply(old));
    CHECK(fixture.Records() == 0);

    // 기다리는 사이 Tryout이 시작되면 놓지 않는다.
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    fixture.tryout.inProgress = true;
    CHECK(fixture.Apply(fixture.Send()));
    CHECK(fixture.Records() == 0);
    fixture.tryout.inProgress = false;

    // 종류를 등록한 모듈이 내려가면 놓지 않는다.
    REQUIRE(fixture.drop.Drop(*fixture.CubeDrag(), DropPixel));
    fixture.placeable.Reset();
    CHECK(fixture.Apply(fixture.Send()));
    CHECK(fixture.Records() == 0);
    CHECK(fixture.drop.FinishedDrops() == 2);
}

// 여러 에셋은 같은 자리에 하나씩 생기고 모두 골라진다. 장면을 그릴 수 없으면 바로 놓는다.
TEST(LevelViewportAssetDrop_PlacesManyAtOnce) {
    DropFixture fixture;
    REQUIRE(fixture.Start());
    const AssetDragItem items[] = {
        {.path = "/Game/Meshes/Cube", .asset = CubeAsset, .type = PlaceableType()},
        {.path = "/Game/Meshes/Ball", .asset = BallAsset, .type = PlaceableType()}};
    REQUIRE(fixture.drop.Drop(*fixture.Drag(items), DropPixel));
    fixture.drop.PlaceWithoutScene(fixture.camera, DropViewSize);
    CHECK(!fixture.drop.HasPending());
    REQUIRE(fixture.document->Selection().Count() == 2);
    const Span<const ObjectHandle> selected = fixture.document->Selection().Elements();
    CHECK(fixture.MeshOf(selected[0]) == CubeAsset);
    CHECK(fixture.MeshOf(selected[1]) == BallAsset);
    CHECK(fixture.Records() == 1);
}

} // namespace level_viewport_asset_drop_tests_file

#endif
