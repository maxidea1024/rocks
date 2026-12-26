#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/PreviewPostProcess.h"
#include "PreviewTestHost.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewAlert.h>
#include <EditorViewport/EditorPreviewAssets.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportView.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 에셋 미리보기 장면·viewport 시험이다(Docs/Design/RocksStrata 48.7절 — 셸 렌더 없이): 재료가
// 없으면 NotReady, 구성요소 다섯과 프로필 값, 하늘·빛 회전 감기와 자르기, 바닥 자리·크기, 잘못된
// 값 거절, 프레임 갱신 등록과 해제, 고른 프로필, 안내 글, 대상 준비 뒤 한 번 맞추기, 가린 탭은
// view를 내지 않음, 바닥·배경 명령, K·L 끌기(세 단추, 화살표), 에셋 끌어 놓기, 아래 글 두 개의
// 자리.

using namespace rocks;

namespace editor_preview_scene_tests_file {

using editor::AssetDragItem;
using editor::AssetDragOperation;
using editor::AssetPreviewProfile;
using editor::AssetPreviewSettings;
using editor::EditorPreviewHint;
using editor::EditorPreviewScene;
using editor::EditorPreviewViewport;
using editor::EditorPreviewViewportArgs;
using editor_viewport_test::PreviewHost;

namespace {

constexpr double PreviewTolerance = 1.0e-6;
constexpr Vec2 PreviewViewSize{320.0f, 240.0f};
constexpr Vec2 PreviewViewCenter{160.0f, 120.0f};
// 조명 끌기 시험이 움직이는 픽셀이다.
constexpr double PreviewSkyStart = 90.0;
constexpr float PreviewDragPixels = 50.0f;
// 빛 방향 화살표의 선 수다(몸통 하나, 촉 넷).
constexpr usize PreviewArrowLines = 5;
constexpr TypeId PreviewDropType{0x5044, 1};
constexpr TypeId PreviewOtherType{0x5044, 2};
// 아래 글 상자의 자식 자리다(그림, 안내 글 다음).
constexpr usize PreviewNoticeChild = 2;
constexpr usize PreviewCornerChild = 3;
constexpr usize PreviewToolBarChild = 4;
constexpr usize PreviewBannerChild = 5;
constexpr usize PreviewAlertChild = 6;

bool Near(double a, double b) noexcept {
    return math::Abs(a - b) <= PreviewTolerance;
}

// component의 상대 Transform이다(읽지 못하면 유한하지 않은 위치).
Transform RelativeOf(World& world, ObjectHandle component) noexcept {
    auto read = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
    if (read) {
        return read.Value();
    }

    Transform invalid;
    invalid.translation = Vec3d::Splat(platform::PlatformMath::QuietNaN<double>());
    return invalid;
}

bool IsShown(World& world, ObjectHandle component) noexcept {
    auto read = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.IsVisible(); });
    return read && read.Value();
}

// 메시 컴포넌트가 mesh와 슬롯 0 material을 쓰는가다.
bool UsesAssets(World& world, ObjectHandle component, AssetId mesh, AssetId material) noexcept {
    auto read =
        world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
            const SoftObjectRef<MaterialBase>* slot = value.OverrideMaterial(0);
            return value.GetStaticMesh().asset == mesh && slot != nullptr &&
                   slot->asset == material;
        });
    return read && read.Value();
}

// 장면 하나와 그것을 그리는 viewport를 창 루트에 둔 시험대다(셸 렌더 없음 — view는 채우지 않지만
// 맞추기까지는 간다).
struct PreviewBench {
    PreviewBench() noexcept
        : views(host.allocator), commands(host.allocator), set(host.allocator),
          app(host.allocator) {
        ok = Make();
    }

    ~PreviewBench() {
        if (viewport) {
            viewport->SetScene(nullptr);
        }

        app.SetRoot({});
        viewport.Reset();
        root.Reset();
        scene.Reset();
        token.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = host.allocator;
        const AssetPreviewProfile profile(allocator);
        auto made = EditorPreviewScene::Create(allocator, host, "Preview", profile);
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!host.registered || !made || !shaper || !overlay ||
            !editor::DefineEditorViewportCommands(set)) {
            return false;
        }

        auto registered = commands.RegisterSet(editor::EditorViewportCommandSetName, set);
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        scene = Move(made.Value());
        text = shaper.Value();
        root = overlay.Value();
        auto element = SharedPtr<EditorPreviewViewport>::TryMake(
            allocator, allocator, shaper.Value(),
            EditorPreviewViewportArgs{.views = &views, .commands = &commands});
        if (!element || !element.Value()->Initialize()) {
            return false;
        }

        viewport = element.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        return root->TryAddChild(viewport).IsOk() && Frame();
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(PreviewViewSize, {}), 1));
    }

    // 장면 프레임 하나를 흉내 낸다(채운 view 수를 돌려준다).
    uint32 SceneFrame() noexcept {
        render::ViewDesc filled[1];
        const uint32 count = views.FillViews(scene->GetWorld(), Span<render::ViewDesc>(filled, 1));
        views.DiscardFrame();
        return count;
    }

    bool Pointer(ui::PointerEventType type, Vec2 position,
                 input::MouseButton button = input::MouseButton::Left) noexcept {
        ui::PointerEvent event{type, position};
        event.button = button;
        const Result<bool> routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    bool Key(input::Key key, bool down) noexcept {
        const Result<bool> routed =
            app.RouteKey(0, down ? input::InputEvent::KeyDown(key) : input::InputEvent::KeyUp(key));
        return routed && routed.Value();
    }

    // 지금 view가 장면에 더하는 선의 수다(격자가 꺼져 있으면 화살표뿐이다).
    usize DrawnLines() noexcept {
        const render::ViewDesc view;
        editor::SceneViewElements elements(host.allocator);
        return viewport->DrawSceneViewElements(view, elements)
                   ? elements.Lines(render::RenderDepthGroup::World).Size() +
                         elements.Lines(render::RenderDepthGroup::Foreground).Size()
                   : NumericLimits<usize>::Max();
    }

    // items를 끄는 event다. drag가 연산을 쥔다.
    ui::DragEvent DragOver(Span<const AssetDragItem> items) noexcept {
        auto made = SharedPtr<AssetDragOperation>::TryMake(host.allocator, host.allocator,
                                                           SharedPtr<ui::TextShaper>(text));
        CHECK(made && made.Value()->Initialize(items, Text::FromValue("Dragged")));
        drag = made ? made.Value() : SharedPtr<AssetDragOperation>();
        return {.pointer = {ui::PointerEventType::Move, PreviewViewCenter},
                .modifiers = {},
                .operation = drag};
    }

    PreviewHost host;
    editor::SceneViewRegistry views;
    editor::EditorCommands commands;
    ui::CommandSet set;
    editor::CommandSetToken token;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::TextShaper> text;
    SharedPtr<AssetDragOperation> drag;
    SharedPtr<ui::Overlay> root;
    SharedPtr<EditorPreviewViewport> viewport;
    UniquePtr<EditorPreviewScene> scene;
    bool ok = false;
};

} // namespace

TEST(EditorPreviewScene_FailsWithoutMaterials) {
    PreviewHost host;
    REQUIRE(host.registered);
    const AssetPreviewProfile profile(host.allocator);
    host.ready = false;
    CHECK(EditorPreviewScene::Create(host.allocator, host, "Preview", profile).Error() ==
          ErrorCode::NotReady);

    // 갱신을 받지 못하는 장면은 돌려주지 않는다(World도 놓는다 — 등록 해제가 확인한다).
    host.ready = true;
    host.refuseClient = true;
    CHECK(EditorPreviewScene::Create(host.allocator, host, "Preview", profile).Error() ==
          ErrorCode::OutOfMemory);

    // 비유한 프로필 값은 거절한다.
    host.refuseClient = false;
    AssetPreviewProfile broken(host.allocator);
    broken.skyRotation = platform::PlatformMath::QuietNaN<float>();
    CHECK(EditorPreviewScene::Create(host.allocator, host, "Preview", broken).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(EditorPreviewScene_BuildsRigFromProfile) {
    PreviewHost host;
    REQUIRE(host.registered);
    AssetPreviewProfile profile(host.allocator);
    auto made = EditorPreviewScene::Create(host.allocator, host, "Preview", profile);
    REQUIRE(made);
    EditorPreviewScene& scene = *made.Value();
    World& world = scene.GetWorld();
    CHECK(world.Kind() == WorldKind::Preview);
    REQUIRE(host.clients.Size() == 1);
    CHECK(host.clients[0] == &scene);

    auto directional = world.With<DirectionalLightComponent>(
        scene.DirectionalLight(),
        [](DirectionalLightComponent& light) noexcept { return light.Intensity(); });
    REQUIRE(directional);
    CHECK(directional.Value() == profile.directionalLightIntensity);
    auto sky = world.With<SkyLightComponent>(
        scene.SkyLight(), [&profile](SkyLightComponent& light) noexcept {
            return light.Intensity() == profile.skyLightIntensity &&
                   light.SourceCubemapAngle() == profile.skyRotation &&
                   light.Cubemap().asset == editor::PreviewStudioCubemapId;
        });
    CHECK(sky && sky.Value());
    CHECK(
        UsesAssets(world, scene.Sky(), editor::PreviewSphereMeshId, editor::PreviewSkyMaterialId));
    CHECK(UsesAssets(world, scene.Floor(), editor::PreviewCylinderMeshId,
                     editor::PreviewFloorMaterialId));
    auto post = world.With<PostProcessComponent>(
        scene.PostProcess(), [&profile](PostProcessComponent& volume) noexcept {
            return volume.IsUnbound() &&
                   volume.Settings().autoExposureBias == profile.exposureCompensation;
        });
    CHECK(post && post.Value());
    CHECK(scene.LightPitch() == static_cast<double>(profile.directionalLightPitch));
    CHECK(scene.LightYaw() == static_cast<double>(profile.directionalLightYaw));

    // 프레임 갱신을 받아도 구성이 그대로다.
    host.clients[0]->UpdateFrame(0.1);
    CHECK(IsShown(world, scene.Sky()) && IsShown(world, scene.Floor()));

    // 다른 묶음을 적용한다.
    profile.directionalLightIntensity = 5.0f;
    profile.showEnvironment = false;
    profile.showFloor = false;
    REQUIRE(scene.ApplyProfile(profile));
    CHECK(!scene.IsEnvironmentVisible() && !IsShown(world, scene.Sky()));
    CHECK(!scene.IsFloorVisible() && !IsShown(world, scene.Floor()));
    directional = world.With<DirectionalLightComponent>(
        scene.DirectionalLight(),
        [](DirectionalLightComponent& light) noexcept { return light.Intensity(); });
    CHECK(directional && directional.Value() == 5.0f);

    made.Value().Reset();
    CHECK(host.clients.IsEmpty());
}

TEST(EditorPreviewScene_SkyAndLightAngles) {
    PreviewHost host;
    REQUIRE(host.registered);
    auto made = EditorPreviewScene::Create(host.allocator, host, "Preview",
                                           AssetPreviewProfile(host.allocator));
    REQUIRE(made);
    EditorPreviewScene& scene = *made.Value();
    REQUIRE(scene.SetSkyRotation(-90.0));
    CHECK(Near(scene.SkyRotation(), 270.0));
    REQUIRE(scene.SetSkyRotation(450.0));
    CHECK(Near(scene.SkyRotation(), 90.0));
    // 하늘 구는 그림을 돌려 읽는 하늘빛과 반대 각이다(배경과 빛이 맞는다).
    const Vec3d forward =
        RelativeOf(scene.GetWorld(), scene.Sky()).rotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    CHECK(Near(forward.x, 0.0) && Near(forward.y, -1.0) && Near(forward.z, 0.0));

    REQUIRE(scene.SetLightDirection(-120.0, 270.0));
    CHECK(scene.LightPitch() == -90.0);
    CHECK(Near(scene.LightYaw(), -90.0));
    REQUIRE(scene.SetLightDirection(0.0, -180.0));
    CHECK(Near(scene.LightYaw(), 180.0));

    const double invalid = platform::PlatformMath::QuietNaN<double>();
    CHECK(scene.SetSkyRotation(invalid).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.SetLightDirection(0.0, invalid).Error() == ErrorCode::InvalidArgument);
    CHECK(Near(scene.SkyRotation(), 90.0));
}

// 프로필이 켜면 프레임마다 지난 시간만큼 하늘과 빛이 함께 돈다. 멈춤, 끄기, 다른 값만 바꾼 프로필은
// 지금 각을 지킨다.
TEST(EditorPreviewScene_RotatesLighting) {
    PreviewHost host;
    REQUIRE(host.registered);
    AssetPreviewProfile profile(host.allocator);
    profile.skyRotation = 350.0f;
    profile.directionalLightYaw = 0.0f;
    profile.rotationSpeed = 40.0f;
    auto made = EditorPreviewScene::Create(host.allocator, host, "Preview", profile);
    REQUIRE(made);
    EditorPreviewScene& scene = *made.Value();
    CHECK(!scene.IsLightingRotating());
    scene.UpdateFrame(0.5);
    CHECK(Near(scene.SkyRotation(), 350.0) && Near(scene.LightYaw(), 0.0));

    profile.rotateLighting = true;
    REQUIRE(scene.ApplyProfile(profile));
    CHECK(scene.IsLightingRotating());
    scene.UpdateFrame(0.5);
    // 하늘의 각은 World에서 반대로 돌므로 빛의 yaw는 줄어든다.
    CHECK(Near(scene.SkyRotation(), 10.0) && Near(scene.LightYaw(), -20.0));
    CHECK(scene.LightPitch() == static_cast<double>(profile.directionalLightPitch));

    // 다른 값을 고친 프로필은 도는 각을 잇는다.
    profile.directionalLightIntensity = 5.0f;
    REQUIRE(scene.ApplyProfile(profile));
    CHECK(Near(scene.SkyRotation(), 10.0) && Near(scene.LightYaw(), -20.0));

    scene.SetLightingRotationPaused(true);
    CHECK(!scene.IsLightingRotating());
    scene.UpdateFrame(0.5);
    CHECK(Near(scene.SkyRotation(), 10.0));
    scene.SetLightingRotationPaused(false);

    // 끄면 그 자리에 멈춘다.
    profile.rotateLighting = false;
    REQUIRE(scene.ApplyProfile(profile));
    scene.UpdateFrame(0.5);
    CHECK(Near(scene.SkyRotation(), 10.0) && Near(scene.LightYaw(), -20.0));

    // 각을 고치면 저장된 각이다.
    profile.skyRotation = 100.0f;
    REQUIRE(scene.ApplyProfile(profile));
    CHECK(Near(scene.SkyRotation(), 100.0) && Near(scene.LightYaw(), 0.0));

    profile.rotateLighting = true;
    profile.rotationSpeed = 0.0f;
    REQUIRE(scene.ApplyProfile(profile));
    CHECK(!scene.IsLightingRotating());
    profile.rotationSpeed = platform::PlatformMath::QuietNaN<float>();
    CHECK(scene.ApplyProfile(profile).Error() == ErrorCode::InvalidArgument);
}

// 스스로 도는 동안 하늘빛은 0.05도 넘게 벌어질 때만 따라간다(각이 바뀌면 다시 굽는다). 직접 정한
// 각은 그대로 들어간다.
TEST(EditorPreviewScene_SkyLightFollowsInSteps) {
    PreviewHost host;
    REQUIRE(host.registered);
    AssetPreviewProfile profile(host.allocator);
    profile.rotateLighting = true;
    profile.rotationSpeed = 1.0f;
    auto made = EditorPreviewScene::Create(host.allocator, host, "Preview", profile);
    REQUIRE(made);
    EditorPreviewScene& scene = *made.Value();
    const auto skyLight = [&scene]() noexcept {
        auto read = scene.GetWorld().With<SkyLightComponent>(
            scene.SkyLight(),
            [](SkyLightComponent& light) noexcept { return light.SourceCubemapAngle(); });
        return read ? read.Value() : -1.0f;
    };
    scene.UpdateFrame(0.03);
    CHECK(Near(scene.SkyRotation(), 0.03) && skyLight() == 0.0f);
    scene.UpdateFrame(0.03);
    CHECK(Near(scene.SkyRotation(), 0.06) && skyLight() == static_cast<float>(scene.SkyRotation()));

    // 한 바퀴를 넘는 자리에서도 벌어진 각을 잰다.
    REQUIRE(scene.SetSkyRotation(359.98));
    CHECK(skyLight() == static_cast<float>(scene.SkyRotation()));
    const float before = skyLight();
    scene.UpdateFrame(0.03);
    CHECK(Near(scene.SkyRotation(), 0.01) && skyLight() == before);
    scene.UpdateFrame(0.03);
    CHECK(skyLight() == static_cast<float>(scene.SkyRotation()));

    REQUIRE(scene.SetSkyRotation(scene.SkyRotation() + 0.01));
    CHECK(skyLight() == static_cast<float>(scene.SkyRotation()));
}

// 적용하지 못한 프로필은 앞 프로필의 속도로 돌지 않는다.
TEST(EditorPreviewScene_FailedProfileStopsRotation) {
    PreviewHost host;
    REQUIRE(host.registered);
    AssetPreviewProfile profile(host.allocator);
    profile.rotateLighting = true;
    auto made = EditorPreviewScene::Create(host.allocator, host, "Preview", profile);
    REQUIRE(made);
    EditorPreviewScene& scene = *made.Value();
    CHECK(scene.IsLightingRotating());
    profile.directionalLightIntensity = -1.0f;
    CHECK(scene.ApplyProfile(profile).Error() == ErrorCode::InvalidArgument);
    CHECK(!scene.IsLightingRotating());
    profile.directionalLightIntensity = 1.0f;
    REQUIRE(scene.ApplyProfile(profile));
    CHECK(scene.IsLightingRotating());
}

// Realtime을 꺼도 조명이 도는 동안은 프레임 타이머를 쥐고 프레임마다 다시 그린다. 멈추면 놓는다.
TEST(EditorPreviewViewport_RotationKeepsDrawing) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    viewport.SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda([]() noexcept {
        return Optional<Box<double>>(
            Box<double>{Vec3d(-50.0, -50.0, 0.0), Vec3d(50.0, 50.0, 100.0)});
    }));
    viewport.SetScene(bench.scene.Get());
    viewport.View().SetRealtime(false);
    (void)bench.SceneFrame();
    CHECK(!viewport.View().HasFrameTimer());
    uint64 changes = viewport.View().RedrawChanges();
    (void)bench.SceneFrame();
    CHECK(viewport.View().RedrawChanges() == changes);

    AssetPreviewProfile profile(bench.host.allocator);
    profile.rotateLighting = true;
    REQUIRE(bench.scene->ApplyProfile(profile));
    for (int32 frame = 0; frame < 3; ++frame) {
        changes = viewport.View().RedrawChanges();
        (void)bench.SceneFrame();
        CHECK(viewport.View().RedrawChanges() > changes);
        CHECK(viewport.View().HasFrameTimer() && !viewport.View().IsRealtime());
    }

    profile.rotateLighting = false;
    REQUIRE(bench.scene->ApplyProfile(profile));
    (void)bench.SceneFrame();
    CHECK(!viewport.View().HasFrameTimer());
}

// Realtime이 꺼진 미리보기도 후처리를 켜고 끄면 한 번 다시 그린다(원격 접속이면 꺼진 채 시작한다).
TEST(EditorPreviewViewport_PostProcessingRedraws) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    viewport.SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda([]() noexcept {
        return Optional<Box<double>>(
            Box<double>{Vec3d(-50.0, -50.0, 0.0), Vec3d(50.0, 50.0, 100.0)});
    }));
    viewport.SetScene(bench.scene.Get());
    viewport.View().SetRealtime(false);
    (void)bench.SceneFrame();
    for (const bool enabled : {false, true}) {
        const uint64 changes = viewport.View().RedrawChanges();
        REQUIRE(bench.scene->SetPostProcessingEnabled(enabled));
        (void)bench.SceneFrame();
        const uint64 changed = viewport.View().RedrawChanges();
        CHECK(changed > changes);
        (void)bench.SceneFrame();
        CHECK(viewport.View().RedrawChanges() == changed);
    }
}

// 후처리를 꺼도 노출은 그대로다. 장면은 bloom, SSAO, 화면 공간 반사를, view는 나머지를 끈다.
TEST(EditorPreviewScene_PostProcessing) {
    PreviewHost host;
    REQUIRE(host.registered);
    AssetPreviewProfile profile(host.allocator);
    auto made = EditorPreviewScene::Create(host.allocator, host, "Preview", profile);
    REQUIRE(made);
    EditorPreviewScene& scene = *made.Value();
    const auto settings = [&scene]() noexcept {
        auto read = scene.GetWorld().With<PostProcessComponent>(
            scene.PostProcess(),
            [](PostProcessComponent& volume) noexcept { return volume.Settings(); });
        CHECK(read);
        return read ? read.Value() : PostProcessSettings{};
    };
    CHECK(scene.IsPostProcessingEnabled() && scene.Rig().postProcessing);
    const PostProcessSettings on = settings();
    REQUIRE(scene.SetPostProcessingEnabled(false));
    CHECK(!scene.IsPostProcessingEnabled() && !scene.Rig().postProcessing);
    const PostProcessSettings off = settings();
    CHECK(off.overrideBloomIntensity && off.bloomIntensity == 0.0f);
    CHECK(off.overrideAmbientOcclusionIntensity && off.ambientOcclusionIntensity == 0.0f);
    CHECK(off.overrideScreenSpaceReflectionIntensity && off.screenSpaceReflectionIntensity == 0.0f);
    CHECK(!off.overrideWhiteTemp && !off.overrideColorOffset && !off.overrideVignetteIntensity);
    CHECK(off.autoExposureBias == on.autoExposureBias &&
          off.autoExposureMaxBrightness == on.autoExposureMaxBrightness);

    // 프로필이 다시 켠다.
    REQUIRE(scene.ApplyProfile(profile));
    CHECK(scene.IsPostProcessingEnabled() && settings().overrideWhiteTemp);

    render::ViewDesc view;
    view.lensFlares = view.colorGrading = view.depthOfField = view.motionBlur = true;
    view.vignette = view.filmGrain = view.sceneColorFringe = true;
    editor::TurnOffPreviewPostProcessing(view);
    CHECK(!view.lensFlares && !view.colorGrading && !view.depthOfField && !view.motionBlur);
    CHECK(!view.vignette && !view.filmGrain && !view.sceneColorFringe);
    CHECK(view.eyeAdaptation);
}

TEST(EditorPreviewScene_FloorFitsTarget) {
    PreviewHost host;
    REQUIRE(host.registered);
    auto made = EditorPreviewScene::Create(host.allocator, host, "Preview",
                                           AssetPreviewProfile(host.allocator));
    REQUIRE(made);
    EditorPreviewScene& scene = *made.Value();
    World& world = scene.GetWorld();
    // 기본 원기둥은 지름·높이 100 cm다. 윗면 = 위치 + 두께 절반이다.
    constexpr double shape = 100.0;
    const auto top = [&]() noexcept {
        const Transform floor = RelativeOf(world, scene.Floor());
        return floor.translation.z + floor.scale.z * shape * 0.5;
    };

    // 작은 물체는 최소 지름을 쓰고, 바닥은 물체 아래로 0.1 cm 내려간다.
    REQUIRE(scene.FitToTarget(Box<double>{Vec3d(-10.0, -10.0, 5.0), Vec3d(10.0, 10.0, 25.0)}));
    CHECK(Near(top(), 4.9));
    CHECK(Near(RelativeOf(world, scene.Floor()).scale.x * shape,
               EditorPreviewScene::MinimumFloorDiameter));
    CHECK(Near(RelativeOf(world, scene.Sky()).scale.x * shape,
               EditorPreviewScene::MinimumSkyDiameter));

    // 큰 물체는 반지름의 열두 배다.
    REQUIRE(scene.FitToTarget(Box<double>{Vec3d(-300.0, 0.0, -400.0), Vec3d(300.0, 0.0, 400.0)}));
    CHECK(Near(top(), -400.1));
    CHECK(Near(RelativeOf(world, scene.Floor()).scale.x * shape,
               500.0 * EditorPreviewScene::FloorDiameterPerRadius));

    // 하늘 구는 아주 큰 물체도 안에 두게 큰다(반지름 1 km — 최소 구의 반지름과 같다).
    constexpr double huge = 100000.0;
    REQUIRE(scene.FitToTarget(Box<double>{Vec3d(-huge, 0.0, -400.0), Vec3d(huge, 0.0, 400.0)}));
    CHECK(RelativeOf(world, scene.Sky()).scale.x * shape >=
          huge * EditorPreviewScene::SkyDiameterPerRadius);

    const double invalid = platform::PlatformMath::QuietNaN<double>();
    CHECK(scene.FitToTarget(Box<double>{Vec3d(0.0, 0.0, invalid), Vec3d(1.0, 1.0, 1.0)}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.FitToTarget(Box<double>{Vec3d(1.0, 1.0, 1.0), Vec3d(0.0, 0.0, 0.0)}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(Near(top(), -400.1));
}

TEST(AssetPreviewSettings_SelectsProfile) {
    SystemAllocator allocator;
    AssetPreviewSettings settings(allocator);
    CHECK(editor::SelectedPreviewProfile(nullptr) == nullptr);
    // 처음부터 고칠 묶음 하나가 있다.
    REQUIRE(settings.profiles.Size() == 1);
    CHECK(settings.profiles[0].name.View() == editor::DefaultPreviewProfileName);
    CHECK(editor::SelectedPreviewProfile(&settings) == &settings.profiles[0]);
    REQUIRE(settings.profiles.TryEmplaceBack(allocator));
    settings.selectedProfile = 1;
    CHECK(editor::SelectedPreviewProfile(&settings) == &settings.profiles[1]);
    settings.selectedProfile = 2;
    CHECK(editor::SelectedPreviewProfile(&settings) == &settings.profiles[0]);
    settings.selectedProfile = -1;
    CHECK(editor::SelectedPreviewProfile(&settings) == &settings.profiles[0]);
    settings.profiles.Clear();
    CHECK(editor::SelectedPreviewProfile(&settings) == nullptr);
}

TEST(EditorPreviewViewport_FramesTargetOnce) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    CHECK(viewport.Initialize().Error() == ErrorCode::AlreadyExists);
    CHECK(viewport.Hint() == EditorPreviewHint::Unavailable);

    // 대상 로드 전에는 준비 글이고 카메라가 그대로다.
    bool loaded = false;
    int32 asked = 0;
    viewport.SetTargetBounds(
        EditorPreviewViewport::TargetBounds::CreateLambda([&loaded, &asked]() noexcept {
            ++asked;
            return loaded ? Optional<Box<double>>(
                                Box<double>{Vec3d(-50.0, -50.0, 0.0), Vec3d(50.0, 50.0, 100.0)})
                          : Optional<Box<double>>();
        }));
    viewport.SetScene(bench.scene.Get());
    CHECK(viewport.IsFramePending());
    CHECK(viewport.Hint() == EditorPreviewHint::Preparing);
    CHECK(bench.views.ViewCount(bench.scene->GetWorld()) == 1);
    const Vec3d before = viewport.View().Navigation().Camera().perspective.location;
    CHECK(bench.SceneFrame() == 0);
    CHECK(asked == 1 && viewport.IsFramePending());
    CHECK(viewport.View().Navigation().Camera().perspective.location == before);

    // 로드가 끝난 프레임에 한 번 맞추고 바닥도 맞춘다.
    loaded = true;
    (void)bench.SceneFrame();
    CHECK(!viewport.IsFramePending());
    CHECK(viewport.View().Navigation().Camera().perspective.lookAt == Vec3d(0.0, 0.0, 50.0));
    (void)bench.SceneFrame();
    CHECK(asked == 2);

    // F는 다시 맞춘다.
    REQUIRE(viewport.Commands() != nullptr);
    CHECK(viewport.Commands()->Execute(editor::EditorViewportFrameSelectedCommand));
    CHECK(viewport.IsFramePending());

    // 실패 글이 앞선다. 지우면 돌아온다.
    viewport.SetProblem(Invariant("Broken"));
    CHECK(viewport.Hint() == EditorPreviewHint::Problem);
    // 알림 글은 가운데 글이 없을 때만 보인다.
    viewport.SetNotice(Invariant("Old version"));
    CHECK(!viewport.IsNoticeShown());
    viewport.SetProblem(Text());
    CHECK(viewport.Hint() == EditorPreviewHint::Preparing);
    CHECK(!viewport.IsNoticeShown());

    viewport.SetScene(nullptr);
    CHECK(viewport.Hint() == EditorPreviewHint::Unavailable);
    CHECK(bench.views.Size() == 0);
}

// 알림 글은 장면이 보이는 동안 왼쪽 아래에 있고 viewport를 넘지 않는다.
TEST(EditorPreviewViewport_ShowsNoticeOverScene) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    viewport.SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda([]() noexcept {
        return Optional<Box<double>>(
            Box<double>{Vec3d(-50.0, -50.0, 0.0), Vec3d(50.0, 50.0, 100.0)});
    }));
    viewport.SetScene(bench.scene.Get());
    // 대상에 맞춘 프레임부터 안내 글이 없다.
    (void)bench.SceneFrame();
    REQUIRE(viewport.Hint() == EditorPreviewHint::None);
    CHECK(!viewport.IsNoticeShown());
    viewport.SetNotice(Invariant("Old version"));
    CHECK(viewport.IsNoticeShown());
    // 보여 줄 것이 준비 중이면 앞 그림이 있어도 준비 글이 먼저다.
    viewport.SetPreparing(true);
    CHECK(viewport.Hint() == EditorPreviewHint::Preparing && !viewport.IsNoticeShown());
    viewport.SetPreparing(false);
    CHECK(viewport.Hint() == EditorPreviewHint::None && viewport.IsNoticeShown());
    viewport.SetNotice(Text());
    CHECK(!viewport.IsNoticeShown());

    // 오른쪽 아래 글도 규칙이 같고 알림 글과 따로다.
    CHECK(!viewport.IsCornerTextShown());
    viewport.SetCornerText(Invariant("Shaders: 12"));
    CHECK(viewport.IsCornerTextShown() && !viewport.IsNoticeShown());
    viewport.SetPreparing(true);
    CHECK(!viewport.IsCornerTextShown());
    viewport.SetPreparing(false);
    CHECK(viewport.IsCornerTextShown());
    viewport.SetCornerText(Text());
    CHECK(!viewport.IsCornerTextShown());
}

TEST(EditorPreviewViewport_HiddenTabSkipsFrames) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    int32 asked = 0;
    bench.viewport->SetTargetBounds(
        EditorPreviewViewport::TargetBounds::CreateLambda([&asked]() noexcept {
            ++asked;
            return Optional<Box<double>>();
        }));
    bench.viewport->SetScene(bench.scene.Get());
    REQUIRE(bench.root->RemoveChild(*bench.viewport));
    CHECK(bench.SceneFrame() == 0);
    CHECK(asked == 0);
    CHECK(bench.viewport->IsFramePending());
}

TEST(EditorPreviewViewport_FloorAndEnvironmentCommands) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    const ui::CommandList* commands = bench.viewport->Commands();
    REQUIRE(commands != nullptr);
    CHECK(!commands->IsEnabled(editor::EditorViewportToggleFloorCommand));
    CHECK(!commands->IsEnabled(editor::EditorViewportToggleEnvironmentCommand));
    bench.viewport->SetScene(bench.scene.Get());
    CHECK(commands->IsChecked(editor::EditorViewportToggleFloorCommand));
    CHECK(commands->Execute(editor::EditorViewportToggleFloorCommand));
    CHECK(!bench.scene->IsFloorVisible());
    CHECK(!commands->IsChecked(editor::EditorViewportToggleFloorCommand));
    CHECK(commands->Execute(editor::EditorViewportToggleEnvironmentCommand));
    CHECK(!bench.scene->IsEnvironmentVisible());
    CHECK(commands->IsChecked(editor::EditorViewportTogglePostProcessingCommand));
    CHECK(commands->Execute(editor::EditorViewportTogglePostProcessingCommand));
    CHECK(!bench.scene->IsPostProcessingEnabled());
    // 설정을 따라가지 않으면 넘길 프로필이 없다.
    CHECK(!commands->IsEnabled(editor::EditorViewportNextProfileCommand));
    CHECK(!commands->IsEnabled(editor::EditorViewportPreviousProfileCommand));
    // 격자는 꺼진 채 시작한다(바닥이 격자다).
    CHECK(!commands->IsChecked(editor::EditorViewportToggleGridCommand));
}

TEST(EditorPreviewViewport_RotatesSkyAndLight) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    bench.viewport->SetScene(bench.scene.Get());
    REQUIRE(bench.Frame());
    const Vec2 moved{PreviewViewCenter.x + PreviewDragPixels, PreviewViewCenter.y};
    const double turn =
        static_cast<double>(PreviewDragPixels) * EditorPreviewViewport::RigDegreesPerPixel;
    // 클릭이 viewport에 초점을 준다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, PreviewViewCenter));

    // 회전은 [0, 360)으로 감긴다. 끌기가 그 경계를 넘지 않는 각도에서 시작한다.
    REQUIRE(bench.scene->SetSkyRotation(PreviewSkyStart));
    const double sky = bench.scene->SkyRotation();
    const double yaw = bench.scene->LightYaw();
    CHECK(bench.Key(input::Key::K, true));
    CHECK(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    CHECK(bench.Pointer(ui::PointerEventType::Move, moved));
    CHECK(bench.Pointer(ui::PointerEventType::Up, moved));
    CHECK(bench.Key(input::Key::K, false));
    CHECK(Near(bench.scene->SkyRotation(), sky - turn));
    CHECK(bench.scene->LightYaw() == yaw);

    CHECK(bench.Key(input::Key::L, true));
    CHECK(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    CHECK(bench.Pointer(ui::PointerEventType::Move, moved));
    CHECK(bench.Pointer(ui::PointerEventType::Up, moved));
    CHECK(bench.Key(input::Key::L, false));
    CHECK(Near(bench.scene->LightYaw(), yaw - turn));
    CHECK(Near(bench.scene->SkyRotation(), sky - turn));
}

// 어느 단추로 끌어도 조명이 돈다. 빛을 돌리는 동안만 방향 화살표가 보인다.
TEST(EditorPreviewViewport_RotatesWithEveryButton) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    bench.viewport->SetScene(bench.scene.Get());
    REQUIRE(bench.Frame());
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, PreviewViewCenter));
    const Vec2 moved{PreviewViewCenter.x, PreviewViewCenter.y + PreviewDragPixels};
    const double turn =
        static_cast<double>(PreviewDragPixels) * EditorPreviewViewport::RigDegreesPerPixel;
    const Rotator<double> camera =
        bench.viewport->View().Navigation().Camera().perspective.rotation;
    for (const input::MouseButton button :
         {input::MouseButton::Left, input::MouseButton::Right, input::MouseButton::Middle}) {
        REQUIRE(bench.scene->SetLightDirection(-40.0, 0.0));
        CHECK(bench.DrawnLines() == 0);
        CHECK(bench.Key(input::Key::L, true));
        CHECK(bench.DrawnLines() == 0);
        CHECK(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter, button));
        CHECK(bench.DrawnLines() == PreviewArrowLines);
        CHECK(bench.Pointer(ui::PointerEventType::Move, moved, button));
        CHECK(Near(bench.scene->LightPitch(), -40.0 + turn));
        CHECK(bench.Pointer(ui::PointerEventType::Up, moved, button));
        CHECK(bench.DrawnLines() == 0);
        CHECK(bench.Key(input::Key::L, false));
    }

    // 하늘을 돌릴 때는 화살표가 없다.
    CHECK(bench.Key(input::Key::K, true));
    CHECK(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter, input::MouseButton::Right));
    CHECK(bench.DrawnLines() == 0);
    CHECK(bench.Pointer(ui::PointerEventType::Up, PreviewViewCenter, input::MouseButton::Right));
    CHECK(bench.Key(input::Key::K, false));
    // 카메라는 움직이지 않았다.
    CHECK(bench.viewport->View().Navigation().Camera().perspective.rotation.yaw == camera.yaw);
    CHECK(bench.viewport->View().Navigation().Camera().perspective.rotation.pitch == camera.pitch);
}

// 끄는 도중에 키를 먼저 떼면 거기서 끝난다. 남은 움직임은 카메라도 조명도 바꾸지 않는다.
TEST(EditorPreviewViewport_KeyUpEndsLightDrag) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    bench.viewport->SetScene(bench.scene.Get());
    REQUIRE(bench.Frame());
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, PreviewViewCenter));
    REQUIRE(bench.Key(input::Key::L, true));
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    CHECK(bench.DrawnLines() == PreviewArrowLines);
    CHECK(bench.Key(input::Key::L, false));
    CHECK(bench.DrawnLines() == 0);
    const double yaw = bench.scene->LightYaw();
    const Vec3d camera = bench.viewport->View().Navigation().Camera().perspective.location;
    const Vec2 moved{PreviewViewCenter.x + PreviewDragPixels, PreviewViewCenter.y};
    CHECK(bench.Pointer(ui::PointerEventType::Move, moved));
    CHECK(bench.scene->LightYaw() == yaw);
    CHECK(bench.viewport->View().Navigation().Camera().perspective.location == camera);
    CHECK(bench.Pointer(ui::PointerEventType::Up, moved));
}

// 끌어 놓은 에셋 가운데 처음 받는 것을 편집기에 준다. 받을 것이 없으면 거절하고, 받지 않는
// viewport는 끌기를 모른 척한다.
TEST(EditorPreviewViewport_AssetDrop) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    const AssetId first{Guid{0x5044, 11}};
    const AssetId second{Guid{0x5044, 12}};
    const AssetDragItem items[] = {{.path = "/Game/A", .asset = first, .type = PreviewOtherType},
                                   {.path = "/Game/B", .asset = {}, .type = PreviewDropType},
                                   {.path = "/Game/C", .asset = second, .type = PreviewDropType},
                                   {.path = "/Game/D", .asset = first, .type = PreviewDropType}};
    ui::DragEvent event = bench.DragOver(items);
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Unhandled);
    CHECK(!viewport.OnDrop(event));

    AssetId dropped{};
    int32 drops = 0;
    viewport.SetAssetDrop(
        {.accepts = Delegate<bool(const AssetDragItem&)>::CreateLambda(
             [](const AssetDragItem& item) noexcept { return item.type == PreviewDropType; }),
         .drop = Delegate<void(const AssetDragItem&)>::CreateLambda(
             [&dropped, &drops](const AssetDragItem& item) noexcept {
                 dropped = item.asset;
                 ++drops;
             })});
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(bench.drag->Verdict() == ui::DragOverReply::Accept);
    viewport.OnDragLeave(event);
    CHECK(bench.drag->Verdict() == ui::DragOverReply::Unhandled);
    CHECK(viewport.OnDrop(event));
    CHECK(drops == 1 && dropped == second);

    event = bench.DragOver(Span<const AssetDragItem>(items, 2));
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Reject);
    CHECK(bench.drag->Verdict() == ui::DragOverReply::Reject);
    CHECK(!viewport.OnDrop(event) && drops == 1);
    // 에셋이 아닌 끌기는 모른다.
    event.operation = {};
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Unhandled);
    viewport.SetAssetDrop({});
    event = bench.DragOver(items);
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Unhandled);
}

// 끼운 화면을 보이는 동안 3D 장면을 그리지 않고 단축키와 끌어 놓기를 받지 않는다. 두 화면은 같은
// 자리를 쓰고 안내 글과 띠를 함께 쓴다.
TEST(EditorPreviewViewport_Replacement) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    Allocator& allocator = bench.host.allocator;
    viewport.SetScene(bench.scene.Get());
    viewport.SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda([]() noexcept {
        return Optional<Box<double>>(Box<double>{Vec3d::Splat(-50.0), Vec3d::Splat(50.0)});
    }));
    auto view = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    auto bar = ui::MakePlainLabel(allocator, bench.text, Invariant("Bar"), ui::NormalFontSize);
    REQUIRE(view && bar);
    const usize children = viewport.ChildCount();
    CHECK(viewport.SetReplacement(view.Value(), {}).Error() == ErrorCode::InvalidArgument);
    viewport.ShowReplacement(true);
    CHECK(!viewport.IsReplacementShown());
    REQUIRE(viewport.SetReplacement(view.Value(), bar.Value()));
    CHECK(viewport.ChildCount() == children + 2 && !viewport.IsReplacementShown());

    // 장면이 쥐던 초점은 가려지면 놓인다.
    REQUIRE(bench.app.SetFocus(0, viewport.View()));
    viewport.ShowReplacement(true);
    viewport.SetBanner(Invariant("Previewing: Add"));
    REQUIRE(bench.Frame());
    CHECK(viewport.IsReplacementShown() && viewport.Hint() == EditorPreviewHint::None);
    const Box2<float> shown = view.Value()->GetGeometry().WindowBounds().Value();
    CHECK(shown.min.y == bar.Value()->GetGeometry().size.y && shown.max.y == PreviewViewSize.y);
    CHECK(viewport.IsBannerShown());
    CHECK(bench.SceneFrame() == 0 && viewport.IsFramePending());
    viewport.SetPreparing(true);
    CHECK(viewport.Hint() == EditorPreviewHint::Preparing);
    viewport.SetProblem(Invariant("Problem"));
    CHECK(viewport.Hint() == EditorPreviewHint::Problem);
    viewport.SetProblem(Text());
    viewport.SetPreparing(false);

    // K를 누르고 끌어도 조명이 돌지 않는다.
    CHECK(!bench.Key(input::Key::K, true));
    const AssetDragItem items[] = {
        {.path = "/Game/A", .asset = AssetId{Guid{0x5044, 11}}, .type = PreviewDropType}};
    viewport.SetAssetDrop({.accepts = Delegate<bool(const AssetDragItem&)>::CreateLambda(
                               [](const AssetDragItem&) noexcept { return true; }),
                           .drop = Delegate<void(const AssetDragItem&)>::CreateLambda(
                               [](const AssetDragItem&) noexcept { CHECK(false); })});
    const ui::DragEvent event = bench.DragOver(items);
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Unhandled && !viewport.OnDrop(event));

    viewport.ShowReplacement(false);
    REQUIRE(bench.Frame());
    (void)bench.SceneFrame();
    CHECK(!viewport.IsFramePending());
    CHECK(viewport.OnDragOver(event) == ui::DragOverReply::Accept);
    viewport.OnDragLeave(event);

    // 보이는 채로 빼면 3D로 돌아간다.
    viewport.ShowReplacement(true);
    REQUIRE(viewport.SetReplacement({}, {}));
    CHECK(!viewport.IsReplacementShown() && viewport.ChildCount() == children);
    REQUIRE(bench.Frame());
}

// 왼쪽 아래 알림 글과 오른쪽 아래 글은 자리가 있으면 한 줄이고, 겹치면 알림 글이 위로 간다.
TEST(EditorPreviewViewport_CornerTextsDoNotOverlap) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    viewport.SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda([]() noexcept {
        return Optional<Box<double>>(
            Box<double>{Vec3d(-50.0, -50.0, 0.0), Vec3d(50.0, 50.0, 100.0)});
    }));
    viewport.SetScene(bench.scene.Get());
    (void)bench.SceneFrame();
    const auto boxOf = [&viewport](usize child) noexcept {
        auto bounds = viewport.ChildAt(child)->GetGeometry().WindowBounds();
        CHECK(bounds);
        return bounds ? bounds.Value() : Box2<float>{};
    };
    viewport.SetNotice(Invariant("Old"));
    viewport.SetCornerText(Invariant("Shaders"));
    REQUIRE(bench.Frame());
    REQUIRE(viewport.IsNoticeShown() && viewport.IsCornerTextShown());
    Box2<float> notice = boxOf(PreviewNoticeChild);
    Box2<float> corner = boxOf(PreviewCornerChild);
    CHECK(notice.max.y == corner.max.y);
    CHECK(notice.max.x < corner.min.x);
    CHECK(notice.min.x > 0.0f && corner.max.x < PreviewViewSize.x);

    // 폭이 모자라면 위아래로 나뉘고 viewport 안에 남는다.
    viewport.SetNotice(Invariant("A notice that needs almost the whole width of the viewport"));
    REQUIRE(bench.Frame());
    notice = boxOf(PreviewNoticeChild);
    corner = boxOf(PreviewCornerChild);
    CHECK(notice.max.y < corner.min.y);
    CHECK(notice.min.x > 0.0f && notice.max.x < PreviewViewSize.x);
    CHECK(corner.max.y < PreviewViewSize.y);

    // 오른쪽 글이 없으면 알림 글이 바닥 줄로 돌아온다.
    viewport.SetCornerText(Text());
    REQUIRE(bench.Frame());
    CHECK(boxOf(PreviewNoticeChild).max.y == corner.max.y);
}

// 띠는 툴바 바로 아래에 가로로 꽉 차고 글은 그 안에 있다. 안내 글이 있어도 남고, 빈 글이면
// 사라진다.
TEST(EditorPreviewViewport_Banner) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    const auto boxOf = [&viewport](usize child) noexcept {
        auto bounds = viewport.ChildAt(child)->GetGeometry().WindowBounds();
        CHECK(bounds);
        return bounds ? bounds.Value() : Box2<float>{};
    };
    CHECK(!viewport.IsBannerShown());
    viewport.SetProblem(Invariant("Problem"));
    viewport.SetBanner(Invariant("Previewing: Add"));
    REQUIRE(bench.Frame());
    REQUIRE(viewport.IsBannerShown());
    const Box2<float> toolBar = boxOf(PreviewToolBarChild);
    Box2<float> banner = boxOf(PreviewBannerChild);
    CHECK(banner.min.x == 0.0f && banner.max.x == PreviewViewSize.x);
    CHECK(banner.min.y == toolBar.max.y && banner.max.y > banner.min.y);

    // 넘치는 글은 줄이고 띠의 높이는 그대로다.
    const float height = banner.max.y - banner.min.y;
    viewport.SetBanner(Invariant("Previewing: a node with a title that is much longer than the "
                                 "whole width of this small preview viewport"));
    REQUIRE(bench.Frame());
    banner = boxOf(PreviewBannerChild);
    CHECK(banner.max.x == PreviewViewSize.x && banner.max.y - banner.min.y == height);
    auto label = viewport.ChildAt(PreviewBannerChild)->ChildAt(0)->GetGeometry().WindowBounds();
    REQUIRE(label);
    CHECK(label.Value().min.x > 0.0f && label.Value().max.x < PreviewViewSize.x);

    viewport.SetBanner(Text());
    REQUIRE(bench.Frame());
    CHECK(!viewport.IsBannerShown());
}

// 경고 띠는 툴바와 이름 띠 아래에 가로로 꽉 찬다. 글이 넘쳐도 링크는 안에 있고 누르면 부른다.
TEST(EditorPreviewViewport_Alert) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    const auto boxOf = [](const ui::Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        CHECK(bounds);
        return bounds ? bounds.Value() : Box2<float>{};
    };
    const auto findLink = [](ui::Element& root, const auto& self) noexcept -> ui::Hyperlink* {
        if (auto* link = ui::ElementCast<ui::Hyperlink>(&root)) {
            return link;
        }

        for (usize index = 0; index < root.ChildCount(); ++index) {
            if (ui::Hyperlink* found = self(*root.ChildAt(index), self)) {
                return found;
            }
        }

        return nullptr;
    };
    CHECK(!viewport.IsAlertShown());
    uint32 opened = 0;
    viewport.SetAlert(
        {.message = Invariant("The parent material has errors."),
         .detail = Invariant("Custom: a compile error that is much longer than the whole width of "
                             "this small preview viewport"),
         .link = Invariant("Open M_Rock"),
         .onLink = Delegate<void()>::CreateLambda([&opened]() noexcept { ++opened; })});
    REQUIRE(bench.Frame());
    REQUIRE(viewport.IsAlertShown());
    ui::Element& strip = *viewport.ChildAt(PreviewAlertChild);
    const float toolBarEnd = boxOf(*viewport.ChildAt(PreviewToolBarChild)).max.y;
    const Box2<float> alone = boxOf(strip);
    CHECK(alone.min.x == 0.0f && alone.max.x == PreviewViewSize.x);
    CHECK(alone.min.y == toolBarEnd && alone.max.y > alone.min.y);
    ui::Hyperlink* link = findLink(strip, findLink);
    REQUIRE(link != nullptr);
    const Box2<float> linkBox = boxOf(*link);
    CHECK(linkBox.min.x > 0.0f && linkBox.max.x < PreviewViewSize.x);
    CHECK(linkBox.max.x > linkBox.min.x && linkBox.max.y <= alone.max.y);
    CHECK(link->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    CHECK(opened == 1);

    viewport.SetBanner(Invariant("Previewing: Add"));
    REQUIRE(bench.Frame());
    CHECK(boxOf(strip).min.y == boxOf(*viewport.ChildAt(PreviewBannerChild)).max.y);

    // 둘째 줄과 링크가 없으면 낮아진다.
    viewport.SetAlert({.message = Invariant("This material instance has errors.")});
    REQUIRE(bench.Frame());
    const Box2<float> plain = boxOf(strip);
    CHECK(plain.max.y - plain.min.y < alone.max.y - alone.min.y);
    CHECK(link->GetVisibility() == ui::Visibility::Collapsed);

    viewport.SetAlert({});
    REQUIRE(bench.Frame());
    CHECK(!viewport.IsAlertShown());
}

// K를 누른 채 초점이 떠나면 뗌이 오지 않는다. 돌아온 뒤의 왼쪽 끌기는 카메라 조작이다.
TEST(EditorPreviewViewport_ForgetsRigKeysWithoutFocus) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    bench.viewport->SetScene(bench.scene.Get());
    REQUIRE(bench.Frame());
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, PreviewViewCenter));
    CHECK(bench.Key(input::Key::K, true));
    REQUIRE(bench.app.SetFocus(0, SharedPtr<ui::Element>()));

    const double sky = bench.scene->SkyRotation();
    const Vec2 moved{PreviewViewCenter.x + PreviewDragPixels, PreviewViewCenter.y};
    CHECK(bench.Pointer(ui::PointerEventType::Down, PreviewViewCenter));
    CHECK(bench.Pointer(ui::PointerEventType::Move, moved));
    CHECK(bench.Pointer(ui::PointerEventType::Up, moved));
    CHECK(bench.scene->SkyRotation() == sky);
}

// 격자를 켜면 그 view가 격자 선을 낸다. 편집 view가 아니면 셸이 선을 묻지 않는다.
TEST(EditorPreviewViewport_GridAddsLines) {
    PreviewBench bench;
    REQUIRE(bench.ok);
    EditorPreviewViewport& viewport = *bench.viewport;
    viewport.SetScene(bench.scene.Get());
    const render::ViewDesc view;
    editor::SceneViewElements elements(bench.host.allocator);
    REQUIRE(viewport.DrawSceneViewElements(view, elements));
    CHECK(elements.IsEmpty());
    REQUIRE(viewport.Commands() != nullptr);
    CHECK(viewport.Commands()->Execute(editor::EditorViewportToggleGridCommand));
    REQUIRE(viewport.DrawSceneViewElements(view, elements));
    CHECK(!elements.IsEmpty());
}

} // namespace editor_preview_scene_tests_file
