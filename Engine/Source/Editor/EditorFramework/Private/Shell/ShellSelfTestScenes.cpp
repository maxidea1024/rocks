#include "ShellSelfTestScenes.h"

#include "ShellCapture.h"
#include "ShellLayout.h"
#include "ShellLevels.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorFramework/Thumbnails/AssetThumbnailService.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Platform/Clock.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Element.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <World/Actor.generated.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Subsystem.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

namespace {

// 처음 타깃 크기와 리사이즈 크기(물리 픽셀)다.
constexpr uint32 SceneCheckSize = 64;
constexpr uint32 SceneCheckResizedWidth = 96;
constexpr uint32 SceneCheckResizedHeight = 48;
constexpr uint32 SceneCheckPixelBytes = 4;
// 프레임마다 바꾸는 안개 색 수다(빨강·초록·파랑 우세 — 채널 번호가 색 번호다).
constexpr uint32 SceneCheckColors = 3;
// 픽셀의 색 채널 수다(R·G·B — 알파는 보지 않는다).
constexpr uint32 SceneCheckChannels = 3;
// 우세 채널 값과 나머지 값(선형)이다.
constexpr double SceneCheckStrong = 0.6;
constexpr double SceneCheckWeak = 0.05;
// 보낼 장면 프레임 수다(색 셋·리사이즈 하나·제거 하나).
constexpr uint64 SceneCheckFrames = SceneCheckColors + 2;
// viewport 색 검사 표본 격자다(가로·세로 4등분의 안쪽 점 3×3 — 축 선 하나가 과반을 가리지 못한다).
constexpr uint32 SceneCheckSampleGrid = 4;
// viewport 장면 연결이 준비되기를 기다리는 상한이다(기본 머티리얼 쿠킹·셰이더 묶음 게시 — 판정은
// 상태로 하고 이 시간은 끝나지 않을 때의 실패 판정만이다).
constexpr double ViewportSceneReadySeconds = 300.0;
// viewport 장면 검사 안개 값이다(진하게 — 화면 가운데가 안개 색이 되게).
constexpr float ViewportSceneFogDensity = 1.0f;
constexpr float ViewportSceneFogFalloff = 0.001f;
// 안개를 바꾼 뒤 viewport가 그 색을 그리기까지의 Step 상한이다. Realtime이면 바로 다음 Step이고,
// Realtime이 꺼진 viewport(원격 세션 기본 — 37.12절 5)는 바뀜 프레임이 받아들여진 다음 Step에
// 바뀜 마커로 다시 그린다(37.13절 4 — 시간이 아니라 프레임 순서로 정해진다).
constexpr uint32 ViewportSceneRedrawSteps = 2;
// 창 캡처에서 장면 색으로 세는 픽셀의 우세 채널 차이다(sRGB byte — 테마 회색·글자 가장자리는 세지
// 않는다).
constexpr uint32 WindowSceneChannelMargin = 24;
// 안개를 그린 viewport가 창 픽셀에서 차지하는 최소 몫의 분모다(1/20 — viewport가 창에서 가장 큰
// 패널이라 넉넉한 하한이다).
constexpr usize WindowSceneMinShare = 20;
// 레벨을 닫은 뒤 남아도 되는 같은 색 픽셀 몫의 분모다(닫기 전의 1/50 — 초록 아이콘 몫).
constexpr usize WindowSceneMaxRemainder = 50;

Vec3d SceneCheckColor(uint32 channel) noexcept {
    return Vec3d(channel == 0 ? SceneCheckStrong : SceneCheckWeak,
                 channel == 1 ? SceneCheckStrong : SceneCheckWeak,
                 channel == 2 ? SceneCheckStrong : SceneCheckWeak);
}

// 가운데 픽셀에서 channel이 나머지 두 채널보다 큰가다(톤 매핑·노출은 값을 바꾸지만 우세 채널은
// 지킨다).
bool CenterDominates(const Array<uint8>& rgba, uint32 width, uint32 height,
                     uint32 channel) noexcept {
    const usize expected = static_cast<usize>(width) * height * SceneCheckPixelBytes;
    if (rgba.Size() != expected) {
        return false;
    }

    const uint8* center =
        rgba.Data() + (static_cast<usize>(height / 2) * width + width / 2) * SceneCheckPixelBytes;
    for (uint32 other = 0; other < SceneCheckChannels; ++other) {
        if (other != channel && center[other] >= center[channel]) {
            return false;
        }
    }

    return true;
}

// 화면 4등분 격자점 9곳 가운데 과반에서 channel이 나머지 두 채널보다 큰가다(viewport는 편집 격자·축
// 선을 함께 그린다 — 가운데 한 점은 화면 가운데를 지나는 축 선 위일 수 있다).
bool MostlyDominates(const Array<uint8>& rgba, uint32 width, uint32 height,
                     uint32 channel) noexcept {
    const usize expected = static_cast<usize>(width) * height * SceneCheckPixelBytes;
    if (rgba.Size() != expected) {
        return false;
    }

    uint32 dominant = 0;
    for (uint32 row = 1; row < SceneCheckSampleGrid; ++row) {
        for (uint32 column = 1; column < SceneCheckSampleGrid; ++column) {
            const usize x = static_cast<usize>(width) * column / SceneCheckSampleGrid;
            const usize y = static_cast<usize>(height) * row / SceneCheckSampleGrid;
            const uint8* pixel = rgba.Data() + (y * width + x) * SceneCheckPixelBytes;
            bool wins = true;
            for (uint32 other = 0; other < SceneCheckChannels; ++other) {
                if (other != channel && pixel[other] >= pixel[channel]) {
                    wins = false;
                }
            }

            dominant += wins ? 1 : 0;
        }
    }

    const uint32 samples = (SceneCheckSampleGrid - 1) * (SceneCheckSampleGrid - 1);
    return dominant * 2 > samples;
}

// 연결이 준비될 때까지 Step한다(상한을 넘으면 거짓).
bool StepUntilSceneReady(ui::UiWindowSet& windows,
                         const RenderSceneConnection& connection) noexcept {
    const uint64 frequency = platform::MonotonicTickFrequency();
    const uint64 start = platform::MonotonicTicks();
    while (!connection.IsReady()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) /
                               static_cast<double>(frequency);
        if (elapsed > ViewportSceneReadySeconds || !windows.Step()) {
            return false;
        }
    }

    return true;
}

// asset의 썸네일이 나올 때까지 Step한다(상한을 넘거나 만들지 못하면 거짓).
bool StepUntilThumbnailReady(ui::UiWindowSet& windows, const AssetThumbnailService& thumbnails,
                             AssetId asset) noexcept {
    const uint64 frequency = platform::MonotonicTickFrequency();
    const uint64 start = platform::MonotonicTicks();
    while (thumbnails.Find(asset).state == AssetThumbnailState::Pending) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) /
                               static_cast<double>(frequency);
        if (elapsed > ViewportSceneReadySeconds || !windows.Step()) {
            return false;
        }
    }

    return thumbnails.Find(asset).state == AssetThumbnailState::Ready;
}

// 안개 Actor의 root 설정을 바꾼다(채널 우세 색).
bool SetViewportSceneFog(World& world, ObjectHandle fog, uint32 channel) noexcept {
    auto root = world.With<HeightFog>(
        fog, [](HeightFog& actor) noexcept { return actor.HeightFogComponentHandle(); });
    if (!root) {
        return false;
    }

    const Vec3d color = SceneCheckColor(channel);
    HeightFogSettings settings;
    settings.fogDensity = ViewportSceneFogDensity;
    settings.fogHeightFalloff = ViewportSceneFogFalloff;
    settings.fogInscatteringLuminance =
        LinearColor(static_cast<float>(color.x), static_cast<float>(color.y),
                    static_cast<float>(color.z), 1.0f);
    auto set = world.With<HeightFogComponent>(root.Value(),
                                              [&settings](HeightFogComponent& component) noexcept {
                                                  return component.SetSettings(settings).IsOk();
                                              });
    return set && set.Value();
}

// 서비스 타깃 가운데 표본 과반이 channel 우세인 것이 있는지 본다(viewport 타깃 — 미리보기 등
// 다른 타깃은 레벨 안개를 그리지 않는다).
bool SceneTargetShows(ShellSceneRendering& scenes, Array<uint8>& rgba, uint32 channel) noexcept {
    for (const ui::UiTextureId target : scenes.RenderTargets()) {
        const IntVec2 size = scenes.RenderTargetSize(target);
        if (size.x > 0 && size.y > 0 && scenes.CaptureRenderTarget(target, rgba).IsOk() &&
            MostlyDominates(rgba, static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                            channel)) {
            return true;
        }
    }

    return false;
}

// 창 캡처에서 channel이 나머지 두 채널보다 뚜렷이 큰 픽셀 수다(창이 실제로 그린 viewport 그림을
// 본다 — 렌더 타깃이 아니라 요소의 그리기를 확인한다).
usize CountWindowSceneColor(const ShellImage& image, uint32 channel) noexcept {
    usize count = 0;
    const usize pixels = image.rgba.Size() / SceneCheckPixelBytes;
    for (usize index = 0; index < pixels; ++index) {
        const uint8* pixel = image.rgba.Data() + index * SceneCheckPixelBytes;
        bool wins = true;
        for (uint32 other = 0; other < SceneCheckChannels; ++other) {
            if (other != channel &&
                static_cast<uint32>(pixel[channel]) <
                    static_cast<uint32>(pixel[other]) + WindowSceneChannelMargin) {
                wins = false;
            }
        }

        count += wins ? 1 : 0;
    }

    return count;
}

// 상한 Step 안에 viewport가 channel 우세 색을 그리는지 본다(Step마다 캡처).
bool StepUntilViewportShows(ui::UiWindowSet& windows, ShellSceneRendering& scenes,
                            Array<uint8>& rgba, uint32 channel) noexcept {
    for (uint32 step = 0; step < ViewportSceneRedrawSteps; ++step) {
        if (!windows.Step()) {
            return false;
        }

        if (SceneTargetShows(scenes, rgba, channel)) {
            return true;
        }
    }

    return false;
}

StringView LayoutTextOf(const Array<uint8>& layout) noexcept {
    return {reinterpret_cast<const char*>(layout.Data()), layout.Size()};
}

// 레벨 viewport 패널이 든 독 영역의 배치를 JSON byte로 읽는다(닫혀 있으면 거짓).
bool ReadViewportAreaLayout(PanelRegistry& panels, Array<uint8>& layout) noexcept {
    const SharedPtr<ui::Element> viewport = panels.Content(ShellViewportPanelId);
    for (const ui::Element* at = viewport.Get(); at != nullptr; at = at->Parent()) {
        if (const auto* area = ui::ElementCast<ui::DockManager>(at)) {
            return area->SaveLayout(ShellLayoutVersion, layout).IsOk();
        }
    }

    return false;
}

} // namespace

bool RunSceneRenderingSelfTest(Allocator& allocator, ui::UiWindowSet& windows,
                               ShellSceneRendering& scenes) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell scene rendering check failed: {Check}", what);
            passed = false;
        }
    };

    const uint64 framesBefore = scenes.FramesSubmitted();
    const usize targetsBefore = scenes.LiveRenderTargets();
    auto target = scenes.CreateRenderTarget(SceneCheckSize, SceneCheckSize);
    expect(target.IsOk(), "a scene render target is created");
    if (!target) {
        return false;
    }

    Array<uint8> rgba(allocator);
    // 프레임마다 색을 바꾸고, 그 Step 바로 뒤 캡처가 이번 색이다(지연 0).
    for (uint32 channel = 0; channel < SceneCheckColors; ++channel) {
        const bool submitted =
            scenes.SubmitTestFrame({.target = target.Value(), .fogColor = SceneCheckColor(channel)})
                .IsOk();
        const bool stepped = submitted && windows.Step().IsOk();
        const bool captured = stepped && scenes.CaptureRenderTarget(target.Value(), rgba).IsOk();
        expect(captured && CenterDominates(rgba, SceneCheckSize, SceneCheckSize, channel),
               "the scene target shows this frame's fog color");
    }

    // 리사이즈한 프레임도 새 크기·이번 색이다(STD198·STD199 — 같은 Step에 다시 읽은 handle).
    const bool resized =
        scenes.ResizeRenderTarget(target.Value(), SceneCheckResizedWidth, SceneCheckResizedHeight)
            .IsOk();
    const bool resubmitted =
        resized &&
        scenes.SubmitTestFrame({.target = target.Value(), .fogColor = SceneCheckColor(0)}).IsOk();
    const bool restepped = resubmitted && windows.Step().IsOk();
    const bool recaptured = restepped && scenes.CaptureRenderTarget(target.Value(), rgba).IsOk();
    expect(recaptured && CenterDominates(rgba, SceneCheckResizedWidth, SceneCheckResizedHeight, 0),
           "the resized scene target shows the new size and this frame's fog color");

    // 시험 장면을 빼고 타깃을 놓는다.
    scenes.RemoveTestScene();
    expect(windows.Step().IsOk(), "the frame that removes the test scene is drawn");
    expect(scenes.FramesSubmitted() - framesBefore == SceneCheckFrames,
           "every test frame and the removal are submitted once");
    scenes.ReleaseRenderTarget(target.Value());
    expect(scenes.LiveRenderTargets() == targetsBefore, "the scene render target is released");
    return passed;
}

bool RunViewportSceneSelfTest(Allocator& allocator, ui::UiWindowSet& windows, PanelRegistry& panels,
                              ShellLevels& shellLevels, ShellSceneRendering& scenes,
                              AssetThumbnailService* thumbnails,
                              const ViewportPanelCheck& panelCheck) noexcept {
    EditorLevelSession& levels = shellLevels.Session();
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell viewport scene check failed: {Check}", what);
            passed = false;
        }
    };

    RenderSceneConnection* connection = scenes.SceneConnection();
    World* world = levels.GetWorld();
    expect(connection != nullptr, "the shell has the render scene connection");
    expect(world != nullptr, "the self-test level has an editor World");
    if (connection == nullptr || world == nullptr) {
        return false;
    }

    // 썸네일 무대도 World 하나를 연결에 붙여 두므로 World 수가 아니라 이 World가 붙었는지를 본다.
    const auto* renderScene = world->GetSubsystem<RenderSceneSubsystem>();
    expect(renderScene != nullptr && !(renderScene->SceneId() == render::RenderSceneId{}),
           "the editor World is attached to the scene connection");
    const auto* loader = world->GetSubsystem<ComponentAssetLoader>();
    const auto* outerManager =
        static_cast<AssetManager*>(world->FindOuterSubsystem(SubsystemKeyOf<AssetManager>()));
    expect(loader != nullptr && outerManager != nullptr && loader->Manager() == outerManager,
           "the editor World component loader uses the viewport asset manager");
    expect(scenes.Views().ViewCount(*world) == 1, "the level viewport puts one view on the World");
    expect(StepUntilSceneReady(windows, *connection),
           "the scene connection becomes ready (default material and shaders)");
    expect(panelCheck.IsBound() && panelCheck.Execute(),
           "the level viewport panel checks pass with an open level");

    // 진한 안개를 놓고 패널을 닫았다 연다: 타깃·view가 하나로 돌아오고(37.5절 — 남은 UI 텍스처 0),
    // 새 view의 첫 프레임이 안개 색이다. 새 view는 노출을 바로 목표로 맞춘다(37.16절). 쓰던 view는
    // 어두운 장면에 맞춘 노출이 실제 시간으로 천천히 내려와(37.18절) 안개가 몇 초 동안 하얗게
    // 날아간다.
    Array<uint8> rgba(allocator);
    auto fog = world->SpawnActor<HeightFog>();
    expect(fog && SetViewportSceneFog(*world, fog.Value(), 0), "a dense height fog is placed");
    // 닫았다 연 패널은 제자리로 돌아온다(UiToolkit 33.19절 1). 닫기 바로 앞의 배치와 견준다: 앞의
    // 패널 검사가 처음 연 탭(Modes 패널)은 닫힌 뒤에도 자리를 배치에 남긴다.
    Array<uint8> layoutBefore(allocator);
    Array<uint8> layoutAfter(allocator);
    expect(ReadViewportAreaLayout(panels, layoutBefore),
           "the panel layout is read before the level viewport closes");
    const usize targets = scenes.LiveRenderTargets();
    const bool closed = panels.Close(ShellViewportPanelId).IsOk() && windows.Step().IsOk();
    expect(closed && scenes.Views().ViewCount(*world) == 0,
           "closing the level viewport releases its view");
    const bool reopened = panels.Open(ShellViewportPanelId).IsOk() && windows.Step().IsOk();
    expect(reopened && scenes.LiveRenderTargets() == targets &&
               scenes.Views().ViewCount(*world) == 1,
           "reopening the level viewport makes one target and one view again");
    expect(ReadViewportAreaLayout(panels, layoutAfter) &&
               LayoutTextOf(layoutBefore) == LayoutTextOf(layoutAfter),
           "the reopened level viewport returns to its place in the panel layout");
    expect(StepUntilViewportShows(windows, scenes, rgba, 0),
           "the reopened level viewport shows the height fog color");
    // 안개 색을 바꾸면 viewport 타깃이 따라온다(Realtime은 다음 Step, 꺼져 있으면 바뀜 마커로 그
    // 다음 Step). 밝기가 비슷해 노출은 그대로 맞는다.
    expect(fog && SetViewportSceneFog(*world, fog.Value(), 1) &&
               StepUntilViewportShows(windows, scenes, rgba, 1),
           "the level viewport shows the changed fog color");

    expect(thumbnails != nullptr && shellLevels.SaveLevel() &&
               StepUntilThumbnailReady(windows, *thumbnails, levels.LevelId()),
           "saving the level takes its thumbnail from the viewport");
    expect(!levels.IsDirty() && shellLevels.CanSave(), "a saved level can be saved again");

    ui::UiWindow* primary = windows.Primary();
    ShellImage shown(allocator);
    const bool shownCaptured = primary != nullptr && CaptureShellWindow(windows, *primary, shown);
    const usize shownPixels = shownCaptured ? CountWindowSceneColor(shown, 1) : 0;
    expect(shownCaptured &&
               shownPixels * WindowSceneMinShare >= static_cast<usize>(shown.width) * shown.height,
           "the window shows the level viewport's fog color");

    // 레벨을 닫으면 편집 World가 연결에서 빠지고 view가 없다. 창에는 닫은 레벨의 그림이 남지
    // 않는다(37.13절 4 STD299).
    expect(levels.Close(true).IsOk() && windows.Step().IsOk(), "the self-test level closes");
    // 썸네일 무대가 떠 있으면 그 World 하나와 view 하나는 남는다.
    const usize stages = thumbnails != nullptr && thumbnails->HasStage() ? 1 : 0;
    expect(connection->WorldCount() == stages && scenes.Views().Size() <= stages,
           "closing the level detaches its World and views");
    ShellImage closedImage(allocator);
    const bool closedCaptured =
        primary != nullptr && CaptureShellWindow(windows, *primary, closedImage);
    expect(closedCaptured &&
               CountWindowSceneColor(closedImage, 1) * WindowSceneMaxRemainder <= shownPixels,
           "the closed level's picture is gone from the window");
    return passed;
}

} // namespace rocks::editor
