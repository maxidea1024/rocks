#pragma once

#include "../Private/Blend/AnimationBlendRegistration.h"
#include "../Private/Blend/Preview/AnimationBlendPreview.h"
#include "../Private/Preview/AnimationPreviewCommands.h"
#include "AnimationBlendEditorTestBench.h"
#include "AnimationPreviewWindowTestBench.h"

#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>

#include <Base/InitializerList.h>

// 블렌드 창의 미리 보기 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 10.10절). 미리 보기
// World는 에셋을 읽지 않으므로 LoadMesh와 LoadBlend가 로드가 끝난 것을 흉내 낸다.
namespace rocks::editor::animation_blend_preview_test_support {

using namespace animation_blend_editor_test_support;
using namespace animation_preview_window_test_support;

// 왼쪽 표본의 클립은 오른쪽 표본의 클립보다 arm이 이만큼 멀다(cm). 섞인 비율이 arm에 나온다.
inline constexpr double LeftArmOffset = 100.0;

// 로드한 블렌드의 모양이다. 가로축은 0–600이고 표본은 0과 300에 있다. 클립은 모두 1초다.
struct PlayedBlendSpec {
    // 클립에 step(0.3초)과 swing(0.5–0.7초) 이벤트가 있다.
    bool hasEvents = false;
    bool hasRootMotion = false;
    // 모든 표본이 한 장이다. 섞인 길이가 0이다.
    bool isSingleFrame = false;
    // 가로축의 완화 시간(초)이다.
    float smoothingTime = 0.0f;
    AdditiveType additiveType = AdditiveType::None;
};

struct BlendPreviewBench : PreviewWindowBench<BlendEditorBench> {
    BlendPreviewBench() noexcept : PreviewWindowBench(BlendId), registration(screen.allocator) {
        ready = ready && Register();
    }

    ~BlendPreviewBench() noexcept override {
        (void)screen.app.SetCommands({}, {});
        CloseContent();
        registration.Release();
    }

    bool Open() noexcept {
        if (!OpenContent(ObjectTypeIdOf<AnimationBlend>())) {
            return false;
        }

        window = registration.FindWindow(content.docks.Get());
        return window && StartWindow(*window);
    }

    // Open 뒤에 메시와 블렌드의 로드까지 끝난 창이다. 재생 중이고 처음에 있다.
    bool OpenPlaying(const PlayedBlendSpec& spec = {}) noexcept {
        return ready && Open() && LoadMesh() && LoadBlend(spec);
    }

    void CloseContent() noexcept {
        ReleaseContent();
        window.Reset();
    }

    AnimationBlendPreview& Preview() const noexcept {
        return *window->Preview();
    }

    AnimationPreview& Shown() const noexcept override {
        return *Preview().Preview();
    }

    AnimationBlendGridView& GridView() const noexcept {
        return window->Grid().View();
    }

    // 재생하기로 한 블렌드의 로드가 끝났다.
    bool LoadBlend(const PlayedBlendSpec& spec = {}) noexcept {
        const SharedPtr<const AnimationBlendShared> shared = MakePlayed(spec);
        const AssetId asset = Preview().PlayedAsset();
        return shared && With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedAnimationBlend(asset, shared).IsOk();
               }) &&
               Step(0.0);
    }

    SharedPtr<const AnimationBlendShared> MakePlayed(const PlayedBlendSpec& spec) noexcept {
        auto made = SharedPtr<AnimationBlendShared>::TryMake(host.allocator, host.allocator);
        if (!made) {
            return {};
        }

        AnimationBlendShared& blend = *made.Value();
        blend.skeleton = FixedId(SkeletonId);
        blend.hasRootMotion = spec.hasRootMotion;
        blend.additiveType = spec.additiveType;
        AnimationBlendAxis axis;
        axis.max = 600.0f;
        axis.smoothingTime = spec.smoothingTime;
        const bool filled =
            blend.axes.TryPushBack(axis) && AddClip(blend, spec, 0.0f, LeftArmOffset) &&
            AddClip(blend, spec, 300.0f, 0.0) &&
            BuildAnimationBlendLayout(blend.axes.View(), blend.samples.View(), false,
                                      AnimationBlendDiagonal::Tangential, blend.layout) &&
            BuildAnimationBlendMarkers(blend.samples.View(), blend.clips.View(), blend.markers);
        return filled ? SharedPtr<const AnimationBlendShared>(made.Value())
                      : SharedPtr<const AnimationBlendShared>();
    }

    // 오른쪽 표본의 클립이 seconds에 있는 자세인지다. 창을 열면 점이 그 표본 위에 있다.
    bool IsPosedAt(double seconds) noexcept {
        return IsNear(Arm(), ArmStart + ArmSpeed * seconds);
    }

    // 자리와 자세가 모두 seconds인지다. 한 바퀴가 1초라 비율과 초가 같다.
    bool IsAt(double seconds) noexcept {
        return IsNear(Preview().Position(), seconds) && IsPosedAt(seconds);
    }

    // 재생을 멈추고 position으로 간다.
    bool SeekTo(double position) noexcept {
        Preview().Seek(position);
        return Step(0.0);
    }

    static constexpr Guid CommandId(AnimationPreviewCommand command) noexcept {
        return AnimationPreviewCommandId(AnimationBlendEditorCommandDomain, command);
    }

    bool IsEnabled(AnimationPreviewCommand command) const noexcept {
        return content.commands->IsEnabled(CommandId(command));
    }

    bool IsChecked(AnimationPreviewCommand command) const noexcept {
        return content.commands->IsChecked(CommandId(command));
    }

    bool Run(AnimationPreviewCommand command) noexcept {
        return IsEnabled(command) && content.commands->Execute(CommandId(command));
    }

    // 표본의 가로 자리를 바꾼다. 실행 취소 한 단계다.
    bool Place(uint32 sample, float x) noexcept {
        AnimationBlendEdits& edits = window->Edits();
        if (!edits.BeginEdit(Text::FromValue("Move Sample"))) {
            return false;
        }

        const bool isMoved = edits.MoveSample({.sample = sample, .position = Vec2(x, 0.0f)}).IsOk();
        edits.EndEdit(isMoved);
        return isMoved && Settle();
    }

    bool RemoveSamples() noexcept {
        while (!window->Edits().Samples().IsEmpty()) {
            if (!window->Edits().RemoveSample("Remove", 0)) {
                return false;
            }
        }

        return Settle();
    }

    AnimationBlendRegistration registration;
    SharedPtr<AnimationBlendWindow> window;

private:
    bool Register() noexcept {
        return registration
            .Register({.extensions = extensions,
                       .kinds = kinds,
                       .commands = shell.commands,
                       .menus = menus,
                       .notifications = notifications,
                       .skeletons = skeletons,
                       .platform = BlendWindowBench::Clipboard(),
                       .viewports = &viewports},
                      {})
            .IsOk();
    }

    bool AddClip(AnimationBlendShared& blend, const PlayedBlendSpec& spec, float at,
                 double armOffset) noexcept {
        const SharedPtr<const AnimationClipShared> clip =
            MakePlayedClip(spec.hasEvents, spec.hasRootMotion, armOffset);
        if (!clip) {
            return false;
        }

        AnimationBlendSample sample;
        sample.clip = static_cast<uint32>(blend.clips.Size());
        sample.position = Vec2(at, 0.0f);
        sample.useSingleFrame = spec.isSingleFrame;
        return blend.samples.TryPushBack(sample) &&
               blend.clips.TryPushBack(SharedAnimationClip{
                   .data = SharedPtr<const AnimationClipData>(clip, clip.Get())});
    }
};

} // namespace rocks::editor::animation_blend_preview_test_support
