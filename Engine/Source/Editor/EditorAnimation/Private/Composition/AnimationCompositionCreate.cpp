#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionCreate.h"

#include "../AnimationClipFacts.h"
#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationCompositionIssueTexts.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AnimationTools/ChildAnimationCompositionTag.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace animation_composition_create {

constexpr TextLiteral CreateFailedText = Loc("AnimationCompositionEditor.Create.Failed",
                                             "The animation composition could not be created");
constexpr TextLiteral ClipSkeletonText =
    Loc("AnimationCompositionEditor.Create.ClipSkeleton", "The animation clip has no skeleton.");
constexpr StringView NameSuffix = "_Composition";
constexpr StringView ChildSuffix = "_Child";

// 새 컴포지션에 넣을 클립이다. clip이 null이면 빈 컴포지션이다.
struct FirstClip {
    ObjectHandle clip{};
    float length = 0.0f;
};

Result<void> FillComposition(const AssetCreateInitArgs& args, ObjectHandle skeleton,
                             const FirstClip& first) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    NamePool* const names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto filled = WriteObject<AnimationComposition>(
        registry, access, args.object, [&](AnimationComposition& composition) noexcept {
            auto ready = InitializeAnimationComposition(composition, *names);
            return ready
                       ? registry.SetReference(access, args.object, composition.skeleton, skeleton)
                       : Move(ready);
        });
    if (!filled || first.clip.IsNull()) {
        return filled;
    }

    const auto number = AddAnimationCompositionClip(registry, access, args.object, first.clip);
    if (!number) {
        return Result<void>::Failure(number.Error());
    }

    return WriteObject<AnimationComposition>(
        registry, access, args.object, [&](AnimationComposition& composition) noexcept {
            AnimationCompositionSegment segment;
            segment.clip = number.Value();
            segment.clipEndTime = first.length;
            return composition.slotTracks[0].segments.TryPushBack(segment);
        });
}

SkeletonAssetKind CompositionKind(const FirstClip& first) noexcept {
    return {.type = ObjectTypeIdOf<AnimationComposition>(),
            .defaultName = NewAnimationCompositionName,
            .failed = CreateFailedText,
            .fill = SkeletonAssetKind::Fill::CreateLambda(
                [first](const AssetCreateInitArgs& args, ObjectHandle skeleton) noexcept {
                    return FillComposition(args, skeleton, first);
                })};
}

// 클립을 열어 스켈레톤과 넣을 것을 읽는다. 놓을 수 없으면 reason이 까닭이다.
Result<AssetId> ReadFirstClip(EditorPackageSet& packages, AssetId clip, FirstClip& out,
                              Text& reason) noexcept {
    using Read = Result<AssetId>;
    const auto opened = OpenAssetObject(packages, clip);
    if (!opened) {
        reason = AnimationCompositionClipNotOpenedText();
        return Read::Failure(opened.Error());
    }

    AnimationClipFacts facts;
    if (auto read = ReadAnimationClipFacts(packages, opened.Value(), facts); !read) {
        reason = AnimationCompositionClipProblemText(AnimationClipProblem::NotClip);
        return Read::Failure(read.Error());
    }

    const auto skeleton = AssetOfObject(packages, facts.skeleton);
    if (!skeleton) {
        reason = Text(ClipSkeletonText);
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    if (const AnimationClipProblem problem =
            FindAnimationClipProblem(packages, facts, facts.skeleton);
        problem != AnimationClipProblem::None) {
        reason = AnimationCompositionClipProblemText(problem);
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    // 재생은 길이를 float로 쓴다.
    const float length = static_cast<float>(facts.length);
    if (!(length > 0.0f && math::IsFinite(length))) {
        reason = AnimationCompositionEmptyClipText();
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    out = {.clip = opened.Value(), .length = length};
    return Read::Success(skeleton.Value());
}

// 부모의 스켈레톤과 열린 객체를 읽는다. 부모로 쓸 수 없으면 reason이 까닭이다.
Result<AssetId> ReadParent(EditorPackageSet& packages, AssetId parent, ObjectHandle& out,
                           Text& reason) noexcept {
    using Read = Result<AssetId>;
    const auto opened = OpenAssetObject(packages, parent);
    if (!opened) {
        return Read::Failure(opened.Error());
    }

    ObjectHandle skeleton;
    bool isChild = false;
    if (auto read =
            ReadObject<AnimationComposition>(packages.Registry(), packages.Access(), opened.Value(),
                                             [&](const AnimationComposition& composition) noexcept {
                                                 skeleton = composition.skeleton.Handle();
                                                 isChild = IsChildAnimationComposition(composition);
                                                 return Result<void>::Success();
                                             });
        !read) {
        return Read::Failure(read.Error());
    }

    const auto asset = AssetOfObject(packages, skeleton);
    if (isChild || !asset) {
        reason = AnimationCompositionIssueText({.issue = AnimationCompositionIssue::Parent});
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    out = opened.Value();
    return Read::Success(asset.Value());
}

SkeletonAssetKind ChildKind(ObjectHandle parent) noexcept {
    return {.type = ObjectTypeIdOf<AnimationComposition>(),
            .defaultName = NewAnimationCompositionName,
            .failed = CreateFailedText,
            .fill = SkeletonAssetKind::Fill::CreateLambda([parent](const AssetCreateInitArgs& args,
                                                                   ObjectHandle skeleton) noexcept {
                ObjectRegistry& registry = args.packages.Registry();
                const ObjectAccessContext access = args.packages.Access();
                // 구성은 부모의 것이다. 줄과 섹션을 넣지 않는다.
                return WriteObject<AnimationComposition>(
                    registry, access, args.object, [&](AnimationComposition& child) noexcept {
                        auto done =
                            registry.SetReference(access, args.object, child.skeleton, skeleton);
                        return done ? registry.SetReference(access, args.object, child.parent,
                                                            parent)
                                    : Move(done);
                    });
            })};
}

// 에셋 하나에서 컴포지션을 만드는 방법이다.
struct SourceKind {
    Result<AssetId> (*create)(const SkeletonAssetCreateServices& services,
                              const AssetCreateArgs& args, AssetId source) noexcept = nullptr;
    StringView suffix{};
};

// 이름을 짓는 동안 기억하는 것이다.
struct SourceNaming {
    SkeletonAssetCreateServices services;
    SourceKind kind;
    AssetId source;
};

// Asset Browser에서 source로 만들 컴포지션의 이름을 짓게 한다.
Result<void> BeginNaming(const SkeletonAssetCreateServices& services, ShellAssetBrowsing& browsing,
                         const SourceKind& kind, AssetId source, StringView folder, StringView name,
                         AssetBrowsingToken& pending) noexcept {
    auto asked =
        SharedPtr<SourceNaming>::TryMake(services.allocator, SourceNaming{services, kind, source});
    if (!asked) {
        return Result<void>::Failure(asked.Error());
    }

    auto begun =
        browsing.BeginCreate({.folder = folder,
                              .name = name,
                              .type = ObjectTypeIdOf<AnimationComposition>(),
                              .create = AssetCreator::CreateLambda(
                                  [kept = asked.Value()](const AssetCreateArgs& args) noexcept {
                                      return kept->kind.create(kept->services, args, kept->source);
                                  })});
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    pending = Move(begun.Value());
    return Result<void>::Success();
}

EditorAssetSession* FindSession(const SkeletonAssetCreateServices& services) noexcept {
    EditorAssetSession* const session = services.extensions.AssetSession();
    return session != nullptr && session->IsOpen() ? session : nullptr;
}

// sources마다 하나씩 만든다.
void CreateFromSources(const SkeletonAssetCreateServices& services, const SourceKind& kind,
                       Span<const AssetId> sources, ShellAssetBrowsing* browsing) noexcept {
    const SharedPtr<AssetBrowsingToken> pending = services.pending.Lock();
    if (!pending) {
        // 등록이 끝난 뒤에 남은 메뉴가 불렀다.
        Log::Warning(LogEditorAnimation,
                     "Animation compositions are not created because their editor has ended");
        return;
    }

    EditorAssetSession* const session = FindSession(services);
    if (session == nullptr) {
        Log::Error(LogEditorAnimation,
                   "Animation compositions could not be created without an open editor asset "
                   "session");
        NotifySkeletonAssetCreateFailed(services, CreateFailedText, ErrorCode::NotReady, {});
        return;
    }

    Array<AssetId> made(services.allocator);
    String folder(services.allocator);
    String name(services.allocator);
    for (const AssetId source : sources) {
        auto done =
            SuggestSiblingAssetPath(*session, source, {.suffix = kind.suffix}, folder, name);
        if (done && sources.Size() == 1 && browsing != nullptr) {
            done = BeginNaming(services, *browsing, kind, source, folder.View(), name.View(),
                               *pending);
        } else if (done) {
            done = folder.TryAppend("/");
            if (done) {
                done = folder.TryAppend(name.View());
            }

            // 만들기의 실패는 만드는 쪽이 알린다.
            const auto created = done ? kind.create(services, {.path = folder.View()}, source)
                                      : Result<AssetId>::Failure(done.Error());
            if (created) {
                (void)made.TryPushBack(created.Value());
            }
        }

        if (!done) {
            Log::Error(LogEditorAnimation,
                       "An animation composition of the asset {Asset} could not be named ({Error})",
                       source, ErrorCodeName(done.Error()));
            NotifySkeletonAssetCreateFailed(services, CreateFailedText, done.Error(), {});
        }
    }

    if (!made.IsEmpty() && browsing != nullptr) {
        (void)browsing->ShowAssets(made.View());
    }
}

} // namespace animation_composition_create

SkeletonAssetKind AnimationCompositionAssetKind() noexcept {
    return animation_composition_create::CompositionKind({});
}

void BeginAnimationCompositionCreate(const SkeletonAssetCreateServices& services,
                                     const AssetCreationStart& start) noexcept {
    BeginSkeletonAssetCreate(services, start, AnimationCompositionAssetKind());
}

Result<AssetId> CreateAnimationComposition(const SkeletonAssetCreateServices& services,
                                           const AssetCreateArgs& args, AssetId skeleton) noexcept {
    return CreateSkeletonAsset(services, args, skeleton, AnimationCompositionAssetKind());
}

Result<AssetId> CreateAnimationCompositionFromClip(const SkeletonAssetCreateServices& services,
                                                   const AssetCreateArgs& args,
                                                   AssetId clip) noexcept {
    using namespace animation_composition_create;
    EditorAssetSession* const session = FindSession(services);
    FirstClip first;
    Text reason;
    const auto skeleton = session != nullptr
                              ? ReadFirstClip(session->Packages(), clip, first, reason)
                              : Result<AssetId>::Failure(ErrorCode::NotReady);
    if (!skeleton) {
        Log::Error(LogEditorAnimation,
                   "'{Path}' could not be created from the clip {Clip} ({Error})", args.path, clip,
                   ErrorCodeName(skeleton.Error()));
        NotifySkeletonAssetCreateFailed(services, CreateFailedText, skeleton.Error(), Move(reason));
        return Result<AssetId>::Failure(skeleton.Error());
    }

    return CreateSkeletonAsset(services, args, skeleton.Value(), CompositionKind(first));
}

void CreateAnimationCompositionsFromClips(const SkeletonAssetCreateServices& services,
                                          Span<const AssetId> clips,
                                          ShellAssetBrowsing* browsing) noexcept {
    using namespace animation_composition_create;
    CreateFromSources(services,
                      {.create = &CreateAnimationCompositionFromClip, .suffix = NameSuffix}, clips,
                      browsing);
}

Result<AssetId> CreateChildAnimationComposition(const SkeletonAssetCreateServices& services,
                                                const AssetCreateArgs& args,
                                                AssetId parent) noexcept {
    using namespace animation_composition_create;
    EditorAssetSession* const session = FindSession(services);
    ObjectHandle opened;
    Text reason;
    const auto skeleton = session != nullptr
                              ? ReadParent(session->Packages(), parent, opened, reason)
                              : Result<AssetId>::Failure(ErrorCode::NotReady);
    if (!skeleton) {
        Log::Error(LogEditorAnimation,
                   "'{Path}' could not be created from the parent {Parent} ({Error})", args.path,
                   parent, ErrorCodeName(skeleton.Error()));
        NotifySkeletonAssetCreateFailed(services, CreateFailedText, skeleton.Error(), Move(reason));
        return Result<AssetId>::Failure(skeleton.Error());
    }

    return CreateSkeletonAsset(services, args, skeleton.Value(), ChildKind(opened));
}

void CreateChildAnimationCompositions(const SkeletonAssetCreateServices& services,
                                      Span<const AssetId> parents,
                                      ShellAssetBrowsing* browsing) noexcept {
    using namespace animation_composition_create;
    CreateFromSources(services, {.create = &CreateChildAnimationComposition, .suffix = ChildSuffix},
                      parents, browsing);
}

bool IsIndexedChildComposition(const SkeletonAssetCreateServices& services,
                               AssetId asset) noexcept {
    EditorAssetSession* const session = animation_composition_create::FindSession(services);
    const AssetIndex* const index = session != nullptr ? session->Packages().Index() : nullptr;
    const auto entry = index != nullptr
                           ? index->FindById(asset)
                           : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    bool isChild = false;
    if (entry) {
        for (const PackageTag& tag : entry.Value()->tags) {
            isChild = isChild || tag.key.View() == ChildCompositionParentTagKey;
        }
    }

    return isChild;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
