#include "ShellSelfTestScenes.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <UiWindowHost/Window/UiWindowSet.h>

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

} // namespace rocks::editor
