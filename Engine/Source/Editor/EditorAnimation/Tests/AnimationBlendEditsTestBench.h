#pragma once

#include "../Private/Blend/AnimationBlendEdits.h"
#include "AnimationEditsTestSupport.h"

#include <Animation/Blend/AnimationBlend.generated.h>

// 실제 에셋으로 블렌드 편집 클래스를 시험하는 장면이다(Docs/Design/AnimationBlend 10.6.1절).
namespace rocks::editor::animation_blend_edits_test_support {

using namespace animation_edits_test_support;

inline constexpr uint64 BlendId = 0x9206;

// 축 하나(Speed, 0–600, 여섯 칸)에 Walk 0, Run 300이다. Jog는 블렌드에 없는 클립이다. 클립은 모두
// 30프레임 1초다. 모두 저장돼 있고 실행 취소 기록은 비어 있다.
struct EditsBench : AssetEditsScene {
    EditsBench() noexcept
        : AssetEditsScene("blend-edits", "blend-edits-engine"), edits(env.allocator) {
        ready = areClipsReady && MakeAssets() && StartEdits();
    }

    ~EditsBench() noexcept {
        edits.Release();
        editing.Reset();
    }

    bool MakeAssets() noexcept {
        return Create<AnimationBlend>("/Game/Move", BlendId) &&
               Change<AnimationBlend>(
                   Asset(BlendId),
                   [&](AnimationBlend& blend) noexcept { return FillBlend(blend); }) &&
               Save(BlendId);
    }

    bool FillBlend(AnimationBlend& blend, uint64 id = BlendId) noexcept {
        ObjectRegistry& registry = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        const ObjectHandle self = Asset(id);
        auto speed = env.names.TryIntern("Speed");
        if (!speed || !InitializeAnimationBlend(blend, 1) ||
            !registry.SetReference(access, self, blend.skeleton, Asset(SkeletonId)) ||
            !AddAnimationBlendClip(registry, access, self, Asset(WalkId)) ||
            !AddAnimationBlendClip(registry, access, self, Asset(RunId))) {
            return false;
        }

        blend.axes[0].name = speed.Value();
        blend.axes[0].max = 600.0f;
        blend.axes[0].gridDivisions = 6;
        AnimationBlendSample walk;
        AnimationBlendSample run;
        run.clip = 1;
        run.position = Vec2(300.0f, 0.0f);
        return blend.samples.TryPushBack(walk) && blend.samples.TryPushBack(run);
    }

    bool StartEdits() noexcept {
        return OpenDocument(BlendId) &&
               edits
                   .Start({.document = document,
                           .packages = &Packages(),
                           .blend = Asset(BlendId),
                           .onFailed = AnimationBlendEdits::FailedHandler::CreateLambda(
                               [this](const Text& reason) noexcept { CountFailure(reason); })})
                   .IsOk();
    }

    // 에셋에 저장된 표본의 가로 자리다. 표본이 없으면 -1이다.
    float Stored(usize sample) noexcept {
        float value = -1.0f;
        CHECK(ReadObject<AnimationBlend>(Packages().Registry(), Packages().Access(), Asset(BlendId),
                                         [&](const AnimationBlend& blend) noexcept {
                                             value = sample < blend.samples.Size()
                                                         ? blend.samples[sample].position.x
                                                         : value;
                                             return Result<void>::Success();
                                         }));
        return value;
    }

    // 에셋이 쓰는 클립의 수다.
    usize StoredClips() noexcept {
        usize count = 0;
        CHECK(ReadObject<AnimationBlend>(Packages().Registry(), Packages().Access(), Asset(BlendId),
                                         [&](const AnimationBlend& blend) noexcept {
                                             count = blend.clips.Size();
                                             return Result<void>::Success();
                                         }));
        return count;
    }

    Result<void> Drag(uint32 sample, float x) noexcept {
        return edits.MoveSample({.sample = sample, .position = Vec2(x, 0.0f)});
    }

    AnimationBlendEdits edits;
    bool ready = false;
};

} // namespace rocks::editor::animation_blend_edits_test_support
