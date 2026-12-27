#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Blend/AnimationBlendEdits.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/AnimationTypeHooks.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/TextContext.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>

// 실제 에셋으로 블렌드 편집 클래스를 시험하는 장면이다(Docs/Design/AnimationBlend 10.6.1절).
namespace rocks::editor::animation_blend_edits_test_support {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

inline constexpr uint64 SkeletonId = 0x9201;
inline constexpr uint64 OtherSkeletonId = 0x9202;
inline constexpr uint64 WalkId = 0x9203;
inline constexpr uint64 RunId = 0x9204;
inline constexpr uint64 JogId = 0x9205;
inline constexpr uint64 BlendId = 0x9206;
// 시험이 더 만드는 클립의 첫 id다.
inline constexpr uint64 ExtraId = 0x9210;

inline bool ShowsAs(const Text& text, StringView expected) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

// 축 하나(Speed, 0–600, 여섯 칸)에 Walk 0, Run 300이다. Jog는 블렌드에 없는 클립이다. 클립은 모두
// 30프레임 1초다. 모두 저장돼 있고 실행 취소 기록은 비어 있다.
struct EditsBench {
    EditsBench() noexcept
        : assets(env, "blend-edits", "blend-edits-engine"), hooks(env.allocator),
          documents(env.allocator), edits(env.allocator) {
        ready = env.Ready() && RegisterAnimationTypes(env.modules).IsOk() &&
                RegisterAnimationTypeHooks(nullptr, assets.hooks, hooks) &&
                assets.Prepare(env, nullptr) && assets.Open(env) && MakeAssets() && StartEdits();
    }

    ~EditsBench() noexcept {
        edits.Release();
        editing.Reset();
    }

    EditorPackageSet& Packages() noexcept {
        return assets.session.Packages();
    }

    ObjectHandle Asset(uint64 id) noexcept {
        return RepresentativeOf(Packages(), id);
    }

    TransactionHistory& History() noexcept {
        return document->History();
    }

    // object를 기록 없이 fn(값)으로 고친다. fn은 bool을 준다.
    template <class T, class Fn>
    bool Change(ObjectHandle object, Fn&& fn) noexcept {
        return WriteObject<T>(Packages().Registry(), Packages().Access(), object,
                              [&](T& value) noexcept {
                                  return fn(value) ? Result<void>::Success()
                                                   : Result<void>::Failure(ErrorCode::OutOfMemory);
                              })
            .IsOk();
    }

    template <class T>
    bool Create(StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        return path && Packages().Create(path.Value(), ObjectTypeIdOf<T>(), FixedId(id)).IsOk();
    }

    bool Save(uint64 id) noexcept {
        auto scope = assets.session.BeginWrite();
        return scope && Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
    }

    // 스켈레톤이 skeleton인 1초짜리 클립을 만든다. fn(클립)이 더 고친다.
    template <class Fn>
    bool MakeClip(StringView path, uint64 id, uint64 skeleton, Fn&& fn) noexcept {
        return Create<AnimationClip>(path, id) &&
               Change<AnimationClip>(Asset(id),
                                     [&](AnimationClip& clip) noexcept {
                                         clip.source.frameCount = 30;
                                         return Packages().Registry().SetReference(
                                                    Packages().Access(), Asset(id), clip.skeleton,
                                                    Asset(skeleton)) &&
                                                fn(clip);
                                     }) &&
               Save(id);
    }

    bool MakeClip(StringView path, uint64 id, uint64 skeleton = SkeletonId) noexcept {
        return MakeClip(path, id, skeleton, [](AnimationClip&) noexcept { return true; });
    }

    bool MakeAssets() noexcept {
        return Create<Skeleton>("/Game/Hero", SkeletonId) && Save(SkeletonId) &&
               Create<Skeleton>("/Game/Horse", OtherSkeletonId) && Save(OtherSkeletonId) &&
               MakeClip("/Game/Walk", WalkId) && MakeClip("/Game/Run", RunId) &&
               MakeClip("/Game/Jog", JogId) && Create<AnimationBlend>("/Game/Move", BlendId) &&
               Change<AnimationBlend>(
                   Asset(BlendId),
                   [&](AnimationBlend& blend) noexcept { return FillBlend(blend); }) &&
               Save(BlendId);
    }

    bool FillBlend(AnimationBlend& blend) noexcept {
        ObjectRegistry& registry = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        const ObjectHandle self = Asset(BlendId);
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
        auto made =
            UniquePtr<AssetEditing>::TryMake(env.allocator, env.allocator, Packages(), documents);
        if (!made || !made.Value()->Start()) {
            return false;
        }

        editing = Move(made.Value());
        auto opened = editing->OpenDocument(FixedId(BlendId));
        if (!opened) {
            return false;
        }

        document = opened.Value();
        return edits
            .Start({.document = document,
                    .packages = &Packages(),
                    .blend = Asset(BlendId),
                    .onFailed = AnimationBlendEdits::FailedHandler::CreateLambda(
                        [this](const Text& reason) noexcept {
                            ++failures;
                            lastFailure = reason.Clone();
                        })})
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

    AssetEnv env;
    SessionScene assets;
    // 클립을 저장할 때 색인의 태그를 쓴다.
    Array<AssetTypeHookRegistration> hooks;
    EditDocuments documents;
    UniquePtr<AssetEditing> editing;
    AssetDocument* document = nullptr;
    AnimationBlendEdits edits;
    Text lastFailure;
    int32 failures = 0;
    bool ready = false;
};

} // namespace rocks::editor::animation_blend_edits_test_support
