#pragma once

#include "ClipTestSupport.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <CurveAssets/FloatCurveAsset.generated.h>

// 애니메이션 컴포지션 시험 공용 도우미다(Docs/Design/AnimationComposition 11.2절): 스켈레톤, 클립
// 둘, 커브 에셋, 모든 필드를 채운 정상 컴포지션을 만든다.
namespace rocks::composition_test {

using namespace rocks::clip_test;

inline constexpr uint64 SkeletonPackageId = 0x8100;
inline constexpr uint64 SwingPackageId = 0x8101;
inline constexpr uint64 RecoverPackageId = 0x8102;
inline constexpr uint64 CurvePackageId = 0x8103;
inline constexpr uint64 CompositionPackageId = 0x8104;
// 가산 시험이 더하는 기준 클립이다(CompositionScene은 만들지 않는다).
inline constexpr uint64 BasePackageId = 0x8105;

// 컴포지션 길이(초)다: DefaultSlot 트랙이 swing 1초 + recover 0.5초 × 2 ÷ |2 × −1| = 1.5초,
// UpperBody 트랙이 0.5초 ÷ 0.5 = 1초.
inline constexpr float CompositionLength = 1.5f;

// allocator를 쓰는 에셋 Registry를 만든다. names가 null이면 이름 pool이 없는 Registry다.
inline Result<UniquePtr<ObjectRegistry>>
MakeRegistry(asset_test::AssetEnv& env, Allocator& allocator, NamePool* names) noexcept {
    constexpr uint64 ContextHigh = 0x414e494d434f4d50ull;
    RegistryOptions options;
    options.names = names;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    return UniquePtr<ObjectRegistry>::TryMake(env.allocator, allocator, env.types,
                                              ContextId{ContextHigh, 1}, options);
}

// 에셋 하나와 그 패키지다.
struct SceneAsset {
    ObjectHandle package{};
    ObjectHandle object{};
};

// 다섯 패키지(스켈레톤, swing, recover, 커브, 컴포지션)를 registry에 만든다.
struct CompositionScene {
    explicit CompositionScene(asset_test::AssetEnv& environment, ObjectRegistry& owner) noexcept
        : env(environment), registry(owner) {
        ready = Build();
    }

    template <class T>
    bool Create(uint64 id, SceneAsset& out) noexcept {
        // 편집기처럼 만든다. 에셋이 자기 id를 갖는다.
        ConstructionContext transaction(registry, registry.OwnerAccess());
        auto package = NewPackage(transaction, asset_test::FixedId(id), PackageKind::Editor);
        if (!package) {
            return false;
        }

        auto object = NewRepresentativeAsset(transaction, package.Value(), GeneratedType<T>::Id());
        if (!object || !transaction.Commit()) {
            return false;
        }

        out.package = package.Value();
        out.object = object.Value();
        return true;
    }

    bool SetSkeleton(ObjectHandle asset, AnimationAsset* value, ObjectHandle target) noexcept {
        return value != nullptr &&
               registry.SetReference(registry.OwnerAccess(), asset, value->skeleton, target).IsOk();
    }

    // frames 프레임(30 fps) 클립을 만든다.
    bool CreateClip(uint64 id, uint32 frames, float rateScale, SceneAsset& out) noexcept {
        if (!Create<AnimationClip>(id, out)) {
            return false;
        }

        AnimationClip* clip = Clip(out);
        if (!SetSkeleton(out.object, clip, skeleton.object)) {
            return false;
        }

        clip->source.frameRate = Rate(30);
        clip->source.frameCount = frames;
        clip->rateScale = rateScale;
        return true;
    }

    // clip을 basePose와 base를 쓰는 가산 클립으로 바꾼다. base는 비어 있어도 된다.
    bool MakeAdditive(const SceneAsset& clip, AdditiveBasePose basePose,
                      ObjectHandle base) noexcept {
        AnimationClip* value = Clip(clip);
        if (value == nullptr) {
            return false;
        }

        value->additive.type = AdditiveType::LocalSpace;
        value->additive.basePose = basePose;
        return registry
            .SetReference(registry.OwnerAccess(), clip.object, value->additive.basePoseClip, base)
            .IsOk();
    }

    AnimationClip* Clip(const SceneAsset& asset) noexcept {
        return asset_test::Pointer<AnimationClip>(registry, asset.object);
    }

    Skeleton* SkeletonValue() noexcept {
        return asset_test::Pointer<Skeleton>(registry, skeleton.object);
    }

    AnimationComposition* Value() noexcept {
        return asset_test::Pointer<AnimationComposition>(registry, composition.object);
    }

    Name N(StringView text) noexcept {
        return Intern(env.names, text);
    }

    Result<void> Validate(AnimationCompositionDiagnostic* failure = nullptr) noexcept {
        return ValidateAnimationComposition(registry, registry.OwnerAccess(), *Value(), failure);
    }

    Result<void> Collect(Array<AnimationCompositionDiagnostic>& issues) noexcept {
        return CollectAnimationCompositionIssues(registry, registry.OwnerAccess(), *Value(),
                                                 issues);
    }

    bool SetCurve(AnimationCompositionBlend& blend, ObjectHandle target) noexcept {
        return registry
            .SetReference(registry.OwnerAccess(), composition.object, blend.customCurve, target)
            .IsOk();
    }

    static AnimationCompositionSegment Segment(uint32 clip, float start, float end, float rate,
                                               uint32 loops) noexcept {
        AnimationCompositionSegment segment;
        segment.clip = clip;
        segment.clipStartTime = start;
        segment.clipEndTime = end;
        segment.playRate = rate;
        segment.loopCount = loops;
        return segment;
    }

    AnimationCompositionSection Section(StringView name, float start, StringView next) noexcept {
        AnimationCompositionSection section;
        section.name = N(name);
        section.startTime = start;
        section.nextSection = next.IsEmpty() ? Name{} : N(next);
        return section;
    }

    bool Build() noexcept {
        if (!Create<Skeleton>(SkeletonPackageId, skeleton) ||
            !FillSkeleton(env.names, *SkeletonValue()) ||
            !CreateClip(SwingPackageId, 30, 1.0f, swing) ||
            !CreateClip(RecoverPackageId, 15, 2.0f, recover) ||
            !Create<FloatCurveAsset>(CurvePackageId, curve) ||
            !Create<AnimationComposition>(CompositionPackageId, composition) ||
            !SetSkeleton(composition.object, Value(), skeleton.object)) {
            return false;
        }

        FloatCurveAsset* blendCurve = asset_test::Pointer<FloatCurveAsset>(registry, curve.object);
        const ObjectAccessContext access = registry.OwnerAccess();
        if (blendCurve == nullptr || !blendCurve->curve.TryAddKey(0.0f, 0.0f) ||
            !blendCurve->curve.TryAddKey(1.0f, 1.0f) ||
            !InitializeAnimationComposition(*Value(), env.names) ||
            !AddAnimationCompositionClip(registry, access, composition.object, swing.object) ||
            !AddAnimationCompositionClip(registry, access, composition.object, recover.object)) {
            return false;
        }

        AnimationComposition& value = *Value();
        Allocator& allocator = value.clips.GetAllocator();
        AnimationCompositionSlotTrack upper(allocator);
        upper.slot = N("UpperBody");
        if (!value.slotTracks[0].segments.TryPushBack(Segment(0, 0.0f, 1.0f, 1.0f, 1)) ||
            !value.slotTracks[0].segments.TryPushBack(Segment(1, 0.0f, 0.5f, -1.0f, 2)) ||
            !upper.segments.TryPushBack(Segment(0, 0.25f, 0.75f, 0.5f, 1)) ||
            !value.slotTracks.TryPushBack(Move(upper))) {
            return false;
        }

        value.sections[0].nextSection = N("Loop");
        if (!value.sections.TryPushBack(Section("Loop", 0.5f, "Loop")) ||
            !value.sections.TryPushBack(Section("End", 1.25f, ""))) {
            return false;
        }

        ClipEvent combo;
        combo.time = 0.5f;
        combo.name = N("Combo");
        combo.type = N("ComboWindow");
        combo.immediate = true;
        // 끝이 컴포지션 길이와 같은 구간 이벤트다.
        ClipEvent trail;
        trail.type = combo.type;
        trail.time = 1.0f;
        trail.duration = 0.5f;
        trail.track = 1;
        trail.name = N("Trail");
        trail.immediate = false;
        ClipCurve glow(allocator);
        ClipCurve heat(allocator);
        if (!value.events.TryPushBack(Move(combo)) || !value.events.TryPushBack(Move(trail)) ||
            !MakeCurve(env.names, "Glow", glow) || !MakeCurve(env.names, "Heat", heat) ||
            !value.curves.TryPushBack(Move(glow)) || !value.curves.TryPushBack(Move(heat))) {
            return false;
        }

        value.blendIn.time = 0.125f;
        value.blendIn.easing = BlendEasing::Linear;
        value.blendOut.time = 0.5f;
        value.blendOut.easing = BlendEasing::Custom;
        value.blendOutTriggerTime = 0.75f;
        value.autoBlendOut = false;
        value.rateScale = 1.5f;
        return SetCurve(value.blendOut, curve.object);
    }

    asset_test::AssetEnv& env;
    ObjectRegistry& registry;
    SceneAsset skeleton;
    SceneAsset swing;
    SceneAsset recover;
    SceneAsset curve;
    SceneAsset composition;
    bool ready = false;
};

} // namespace rocks::composition_test
