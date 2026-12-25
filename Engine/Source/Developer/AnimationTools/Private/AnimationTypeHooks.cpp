#include <AnimationTools/AnimationTypeHooks.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/AnimationNameEditing.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 에셋 타입 hook이다(Docs/Design/MeshAnimationAssets 7.6.1절 2).
namespace rocks {
namespace {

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

    // 참조 대상의 바깥 끝 패키지 id다(writer의 import 판정과 같다 — 대표 에셋이 아니어도 된다).
    // 패키지 밖 객체(Transient 등)·자기 패키지면 Build 의존이 아니다.
    auto outermost = context.registry.GetOutermost(context.access, skeleton);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    auto type = context.registry.AcquireType(context.access, outermost.Value());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!type.Value().IsA(TypeIdOf<Package>())) {
        return Result<void>::Success();
    }

    auto package = context.registry.Resolve<Package>(context.access, outermost.Value());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto packageValue = package.Value().Get();
    if (!packageValue) {
        return Result<void>::Failure(packageValue.Error());
    }

    const AssetId id = packageValue.Value()->Id();
    return id == context.asset || id.IsNull() ? Result<void>::Success() : sink.Add(id);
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

// 커브 정보의 이름을 색인에 남긴다(Docs/Design/MeshEditor 17.12절 MX9h1 2).
Result<void> SkeletonTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<Skeleton>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? AddCurveInfoTags(context.registry.Names(), value.Value()->curves, sink)
                 : Result<void>::Failure(value.Error());
}

#if ROCKS_WITH_EDITOR_DATA
// 클립의 커브·이벤트·동기 마커 이름이다.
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

    for (const AnimationNameKind kind :
         {AnimationNameKind::Curve, AnimationNameKind::Notify, AnimationNameKind::SyncMarker}) {
        Array<Name> names(context.registry.ObjectAllocator());
        auto done = CollectClipNames(*value.Value(), kind, names);
        if (done) {
            done = AddNameTags(context.registry.Names(), names.View(), kind, sink);
        }

        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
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
    AssetTypeHooks animation;
    animation.buildDependencies = &AnimationBuildDependencies;
    AssetTypeHooks skeleton;
    skeleton.tags = &SkeletonTags;
#if ROCKS_WITH_EDITOR_DATA
    AssetTypeHooks clip;
    clip.tags = &ClipTags;
#endif
    const struct {
        TypeId type;
        const AssetTypeHooks& hooks;
    } entries[] = {
        {TypeIdOf<AnimationAsset>(), animation},
        {TypeIdOf<Skeleton>(), skeleton},
#if ROCKS_WITH_EDITOR_DATA
        {TypeIdOf<AnimationClip>(), clip},
#endif
    };
    const usize first = tokens.Size();
    for (const auto& entry : entries) {
        auto registered = table.Register(entry.type, entry.hooks);
        auto kept = registered ? tokens.TryPushBack(Move(registered.Value()))
                               : Result<void>::Failure(registered.Error());
        if (!kept) {
            // 앞에서 건 것을 놓아 표를 그대로 둔다.
            while (tokens.Size() > first) {
                (void)tokens.TryPopBack();
            }

            return kept;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
