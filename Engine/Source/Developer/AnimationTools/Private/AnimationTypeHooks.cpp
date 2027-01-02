#include <AnimationTools/AnimationTypeHooks.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/AnimationAdditiveTag.h>
#include <AnimationTools/AnimationNameEditing.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AnimationTools/ChildAnimationCompositionTag.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 에셋 타입 hook이다(Docs/Design/MeshAnimationAssets 7.6.1절 2).
namespace rocks {
namespace {

// target이 속한 패키지의 AssetId다(writer의 import 판정과 같다 — 대표 에셋이 아니어도 된다). 패키지
// 밖 객체(Transient 등)면 null이다.
Result<AssetId> FindPackageId(const AssetTypeHookContext& context, ObjectHandle target) noexcept {
    using Found = Result<AssetId>;
    auto outermost = context.registry.GetOutermost(context.access, target);
    if (!outermost) {
        return Found::Failure(outermost.Error());
    }

    auto type = context.registry.AcquireType(context.access, outermost.Value());
    if (!type) {
        return Found::Failure(type.Error());
    }

    if (!type.Value().IsA(TypeIdOf<Package>())) {
        return Found::Success(AssetId{});
    }

    auto package = context.registry.Resolve<Package>(context.access, outermost.Value());
    if (!package) {
        return Found::Failure(package.Error());
    }

    auto packageValue = package.Value().Get();
    return packageValue ? Found::Success(packageValue.Value()->Id())
                        : Found::Failure(packageValue.Error());
}

// target이 속한 패키지를 Build 의존으로 더한다. 자기 패키지는 Build 의존이 아니다.
Result<void> AddPackageDependency(const AssetTypeHookContext& context, ObjectHandle target,
                                  AssetDependencySink& sink) noexcept {
    const auto id = FindPackageId(context, target);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    return id.Value() == context.asset || id.Value().IsNull() ? Result<void>::Success()
                                                              : sink.Add(id.Value());
}

#if ROCKS_WITH_EDITOR_DATA
// target이 속한 패키지의 id를 key의 태그로 쓴다. 패키지 밖 객체는 쓰지 않는다.
Result<void> AddAssetTag(const AssetTypeHookContext& context, StringView key, ObjectHandle target,
                         AssetTagSink& sink) noexcept {
    const auto id = FindPackageId(context, target);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    return id.Value().IsNull() ? Result<void>::Success() : sink.AddAsset(key, id.Value());
}
#endif

// skeleton이 비어 있지 않으면 그 AssetId를 Build 의존으로 더한다(부모 hook도 부른다).
Result<void> AnimationBuildDependencies(const AssetTypeHookContext& context,
                                        AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AnimationAsset>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const ObjectHandle skeleton = value.Value()->skeleton.Handle();
    if (skeleton.IsNull()) {
        return Result<void>::Success();
    }

    return AddPackageDependency(context, skeleton, sink);
}

// 가산 기준 pose를 내는 클립을 Build 의존으로 더한다(스켈레톤은 부모 hook이 더한다). 이 클립을 쓰는
// 컴포지션이 기준 클립의 스켈레톤을 검증하고, build key는 Build 의존을 따라 이어진다. 참조를 가진
// 클립이 선언해야 기준을 바꿔 클립만 저장해도 맞는다. 스펙: Docs/Design/AnimationComposition 4.3절.
Result<void> AnimationClipBuildDependencies(const AssetTypeHookContext& context,
                                            AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AnimationClip>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const ObjectHandle baseClip = AnimationClipBaseClip(*value.Value());
    return baseClip.IsNull() ? Result<void>::Success()
                             : AddPackageDependency(context, baseClip, sink);
}

// 비어 있지 않은 클립을 모두 Build 의존으로 더한다.
Result<void> AddClipDependencies(const AssetTypeHookContext& context,
                                 const ObjectRefArray<AnimationClip>& clips,
                                 AssetDependencySink& sink) noexcept {
    for (ObjectHandle clip : clips.View()) {
        if (clip.IsNull()) {
            continue;
        }

        if (auto added = AddPackageDependency(context, clip, sink); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
// 파생 컴포지션의 부모와 대신 쓰는 클립이다(14.3절). 부모의 클립은 부모의 Build 의존이라 따로
// 더하지 않는다. 부모가 없으면 남은 바꾸기는 쓰지 않는다.
Result<void> AddChildDependencies(const AssetTypeHookContext& context,
                                  const AnimationComposition& composition,
                                  AssetDependencySink& sink) noexcept {
    const ObjectHandle parent = composition.parent.Handle();
    if (parent.IsNull()) {
        return Result<void>::Success();
    }

    auto added = AddPackageDependency(context, parent, sink);
    for (usize at = 0; added && at < composition.substitutions.Size(); ++at) {
        const ObjectHandle target = composition.substitutions[at].target.Handle();
        added =
            target.IsNull() ? Result<void>::Success() : AddPackageDependency(context, target, sink);
    }

    return added;
}

// 파생 컴포지션의 부모와 바꾸기를 태그로 쓴다(ChildAnimationCompositionTag.h).
Result<void> AddChildTags(const AssetTypeHookContext& context,
                          const AnimationComposition& composition, AssetTagSink& sink) noexcept {
    const ObjectHandle parent = composition.parent.Handle();
    if (parent.IsNull()) {
        return Result<void>::Success();
    }

    Allocator& allocator = context.registry.ObjectAllocator();
    auto added = AddAssetTag(context, ChildCompositionParentTagKey, parent, sink);
    for (usize at = 0; added && at < composition.substitutions.Size(); ++at) {
        const AnimationCompositionSubstitution& item = composition.substitutions[at];
        if (item.source.asset.IsNull() || item.target.Handle().IsNull()) {
            continue;
        }

        const auto source = TryFormat(allocator, "{}{}", ChildCompositionSourceTagPrefix, at);
        const auto target = TryFormat(allocator, "{}{}", ChildCompositionTargetTagPrefix, at);
        if (!source || !target) {
            return Result<void>::Failure(source ? target.Error() : source.Error());
        }

        added = sink.AddAsset(source.Value().View(), item.source.asset);
        added = added ? AddAssetTag(context, target.Value().View(), item.target.Handle(), sink)
                      : Move(added);
    }

    return added;
}
#endif

// 검증이 읽는 에셋을 Build 의존으로 더한다(스켈레톤은 부모 hook이 더한다): 클립(길이·배율·가산
// 종류), Custom 블렌드 커브(키 수). 이것들이 바뀌면 다시 쿠킹해야 한다. 비어 있으면 건너뛴다.
// 스펙: Docs/Design/AnimationComposition 4.3절.
Result<void> AnimationCompositionBuildDependencies(const AssetTypeHookContext& context,
                                                   AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AnimationComposition>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (auto added = AddClipDependencies(context, value.Value()->clips, sink); !added) {
        return added;
    }

    const AnimationCompositionBlend* const blends[] = {&value.Value()->blendIn,
                                                       &value.Value()->blendOut};
    for (const AnimationCompositionBlend* blend : blends) {
        const ObjectHandle curve = blend->customCurve.Handle();
        if (blend->easing != BlendEasing::Custom || curve.IsNull()) {
            continue;
        }

        if (auto added = AddPackageDependency(context, curve, sink); !added) {
            return added;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    return AddChildDependencies(context, *value.Value(), sink);
#else
    return Result<void>::Success();
#endif
}

// 검증이 읽는 클립(길이·배율·가산 종류)을 Build 의존으로 더한다(스켈레톤은 부모 hook이 더한다).
// 스펙: Docs/Design/AnimationBlend 3.3절.
Result<void> AnimationBlendBuildDependencies(const AssetTypeHookContext& context,
                                             AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AnimationBlend>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return AddClipDependencies(context, value.Value()->clips, sink);
}

// names의 글마다 태그 하나를 쓴다.
Result<void> AddNameTags(NamePool* pool, Span<const Name> names, AnimationNameKind kind,
                         AssetTagSink& sink) noexcept {
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Name name : names) {
        const auto text = pool->Acquire(name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = sink.Add(AnimationNameTagKey(kind), text.Value().View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 슬롯의 이름을 태그로 쓴다. 하나도 없어도 태그 하나를 쓴다(AnimationSlotTag.h).
Result<void> AddSlotTags(NamePool* pool, Span<const Name> slots, AssetTagSink& sink) noexcept {
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool isEmpty = true;
    for (const Name slot : slots) {
        if (slot.IsNone()) {
            continue;
        }

        const auto text = pool->Acquire(slot);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = sink.Add(AnimationSlotTagKey, text.Value().View()); !added) {
            return added;
        }

        isEmpty = false;
    }

    return isEmpty ? sink.Add(AnimationSlotTagKey, NoAnimationSlotTagValue)
                   : Result<void>::Success();
}

// 스켈레톤이 가진 커브 정보(Docs/Design/MeshEditor 17.12절 MX9h1 2)와 슬롯의 이름이다.
Result<void> SkeletonTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<Skeleton>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const Skeleton& skeleton = *value.Value();
    if (auto added = AddCurveInfoTags(context.registry.Names(), skeleton.curves, sink); !added) {
        return added;
    }

    Array<Name> slots(context.registry.ObjectAllocator());
    for (const AnimationSlotGroup& group : skeleton.slotGroups) {
        if (auto added = slots.TryAppend(group.slots.View()); !added) {
            return added;
        }
    }

    return AddSlotTags(context.registry.Names(), slots.View(), sink);
}

// 종류마다 collect(kind, names)가 모은 이름의 태그를 쓴다.
template <class Collect>
Result<void> AddKindTags(const AssetTypeHookContext& context, AssetTagSink& sink,
                         const Collect& collect) noexcept {
    for (const AnimationNameKind kind :
         {AnimationNameKind::Curve, AnimationNameKind::Notify, AnimationNameKind::SyncMarker}) {
        Array<Name> names(context.registry.ObjectAllocator());
        auto done = collect(kind, names);
        if (done) {
            done = AddNameTags(context.registry.Names(), names.View(), kind, sink);
        }

        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

// 컴포지션의 커브와 이벤트와 슬롯의 이름이다.
Result<void> CompositionTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AnimationComposition>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const AnimationComposition& composition = *value.Value();
#if ROCKS_WITH_EDITOR_DATA
    if (auto added = AddChildTags(context, composition, sink); !added) {
        return added;
    }
#endif

    Array<Name> slots(context.registry.ObjectAllocator());
    for (const AnimationCompositionSlotTrack& track : composition.slotTracks) {
        if (auto added = slots.TryPushBack(track.slot); !added) {
            return added;
        }
    }

    if (auto added = AddSlotTags(context.registry.Names(), slots.View(), sink); !added) {
        return added;
    }

    return AddKindTags(context, sink,
                       [&composition](AnimationNameKind kind, Array<Name>& names) noexcept {
                           return CollectCompositionNames(composition, kind, names);
                       });
}

#if ROCKS_WITH_EDITOR_DATA
// 클립의 가산 종류와 커브·이벤트·동기 마커 이름이다.
Result<void> ClipTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<AnimationClip>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const AnimationClip& clip = *value.Value();
    if (auto added =
            sink.Add(AnimationAdditiveTagKey, AnimationAdditiveTagValue(clip.additive.type));
        !added) {
        return added;
    }

    return AddKindTags(context, sink, [&clip](AnimationNameKind kind, Array<Name>& names) noexcept {
        return CollectClipNames(clip, kind, names);
    });
}
#endif

} // namespace

Result<void> AddCurveInfoTags(NamePool* pool, const Array<SkeletonCurveInfo>& curves,
                              AssetTagSink& sink) noexcept {
    Array<Name> names(curves.GetAllocator());
    if (auto collected = CollectCurveInfoNames(curves.View(), names); !collected) {
        return collected;
    }

    return AddNameTags(pool, names.View(), AnimationNameKind::Curve, sink);
}

Result<void> RegisterAnimationTypeHooks(void* state, AssetTypeHookTable& table,
                                        Array<AssetTypeHookRegistration>& tokens) noexcept {
    (void)state;
    struct TypeHooks {
        TypeId type;
        AssetBuildDependencyHook buildDependencies = nullptr;
        AssetTagHook tags = nullptr;
    };
#if ROCKS_WITH_EDITOR_DATA
    constexpr AssetTagHook clipTags = &ClipTags;
#else
    constexpr AssetTagHook clipTags = nullptr;
#endif
    const TypeHooks types[] = {
        {TypeIdOf<AnimationAsset>(), &AnimationBuildDependencies, nullptr},
        {TypeIdOf<Skeleton>(), nullptr, &SkeletonTags},
        {TypeIdOf<AnimationClip>(), &AnimationClipBuildDependencies, clipTags},
        {TypeIdOf<AnimationComposition>(), &AnimationCompositionBuildDependencies,
         &CompositionTags},
        {TypeIdOf<AnimationBlend>(), &AnimationBlendBuildDependencies, nullptr}};
    constexpr usize TypeCount = sizeof(types) / sizeof(types[0]);
    if (auto reserved = tokens.TryReserve(tokens.Size() + TypeCount); !reserved) {
        return reserved;
    }

    // 하나라도 실패하면 registered가 소멸하며 앞의 등록도 지운다.
    AssetTypeHookRegistration registered[TypeCount];
    for (usize index = 0; index < TypeCount; ++index) {
        AssetTypeHooks hooks;
        hooks.buildDependencies = types[index].buildDependencies;
        hooks.tags = types[index].tags;
        auto token = table.Register(types[index].type, hooks);
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        registered[index] = Move(token.Value());
    }

    for (AssetTypeHookRegistration& token : registered) {
        (void)tokens.TryPushBack(Move(token));
    }

    return Result<void>::Success();
}

} // namespace rocks
