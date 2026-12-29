#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"

#include <Animation/AnimationClip.generated.h>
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
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/TextContext.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>

// 실제 에셋을 만들고 여는 시험 장면의 공통 부분이다. 블렌드와 컴포지션의 편집 클래스 시험이
// 상속해 쓴다.
namespace rocks::editor::animation_edits_test_support {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor_session_test::SessionScene;
using editor_set_test::RepresentativeOf;

inline constexpr uint64 SkeletonId = 0x9201;
inline constexpr uint64 OtherSkeletonId = 0x9202;
inline constexpr uint64 WalkId = 0x9203;
inline constexpr uint64 RunId = 0x9204;
inline constexpr uint64 JogId = 0x9205;
// 시험이 더 만드는 클립의 첫 id다.
inline constexpr uint64 ExtraId = 0x9210;

// text가 expected로 보이는지다. 빈 Text는 ResolveText가 받지 않으므로 빈 글로 본다.
inline bool ShowsAs(const Text& text, StringView expected) noexcept {
    if (text.IsEmpty()) {
        return expected.IsEmpty();
    }

    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

// 스켈레톤 Hero·Horse와 Hero의 클립 Walk·Run·Jog다. 클립은 모두 30프레임 1초다. 모두 저장돼 있다.
struct AssetEditsScene {
    // 이름은 임시 폴더의 이름이다.
    AssetEditsScene(const char* project, const char* engine) noexcept
        : assets(env, project, engine), hooks(env.allocator), documents(env.allocator),
          fieldEdits(env.allocator, documents) {
        areClipsReady = env.Ready() && RegisterAnimationTypes(env.modules).IsOk() &&
                        RegisterAnimationTypeHooks(nullptr, assets.hooks, hooks) &&
                        assets.Prepare(env, nullptr) && assets.Open(env) && MakeClips();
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

    bool MakeClips() noexcept {
        return Create<Skeleton>("/Game/Hero", SkeletonId) && Save(SkeletonId) &&
               Create<Skeleton>("/Game/Horse", OtherSkeletonId) && Save(OtherSkeletonId) &&
               MakeClip("/Game/Walk", WalkId) && MakeClip("/Game/Run", RunId) &&
               MakeClip("/Game/Jog", JogId);
    }

    // id의 문서를 연다. 실행 취소 기록은 비어 있다.
    bool OpenDocument(uint64 id) noexcept {
        auto made =
            UniquePtr<AssetEditing>::TryMake(env.allocator, env.allocator, Packages(), documents);
        if (!made || !made.Value()->Start()) {
            return false;
        }

        editing = Move(made.Value());
        auto opened = editing->OpenDocument(FixedId(id));
        if (!opened) {
            return false;
        }

        document = opened.Value();
        return true;
    }

    // 편집이 알린 까닭을 센다.
    void CountFailure(const Text& reason) noexcept {
        ++failures;
        lastFailure = reason.Clone();
    }

    AssetEnv env;
    SessionScene assets;
    // 클립을 저장할 때 색인의 태그를 쓴다.
    Array<AssetTypeHookRegistration> hooks;
    EditDocuments documents;
    // 속성 화면이 쓰는 명령이다.
    EditCommands fieldEdits;
    UniquePtr<AssetEditing> editing;
    AssetDocument* document = nullptr;
    Text lastFailure;
    int32 failures = 0;
    bool areClipsReady = false;
};

} // namespace rocks::editor::animation_edits_test_support
