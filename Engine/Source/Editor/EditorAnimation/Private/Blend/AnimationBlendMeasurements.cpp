#include "AnimationBlendMeasurements.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/AnimationClipAnalysis.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>

namespace rocks::editor {

namespace animation_blend_measurements {

// 에셋을 풀 수 없으면 분석이 없는 것으로 본다.
const AnimationBlendAnalysis* FindAnalysis(const AnimationBlend& blend, uint32 axis) noexcept {
    for (const AnimationBlendSample& sample : blend.samples) {
        if (sample.useSingleFrame) {
            return nullptr;
        }
    }

    return axis < blend.axes.Size() && axis < blend.analysis.Size() &&
                   blend.analysis[axis].function != AnimationBlendAnalysisFunction::None
               ? &blend.analysis[axis]
               : nullptr;
}

// 다음에 물으면 달라질 수 있는 오류인지다.
bool IsTransient(ErrorCode error) noexcept {
    return error == ErrorCode::Busy || error == ErrorCode::OutOfMemory;
}

// 재료를 만들지 못한 오류를 분석 설정의 오류와 헷갈리지 않게 바꾼다.
ErrorCode SourceError(ErrorCode error) noexcept {
    return IsTransient(error) ? error : ErrorCode::CorruptData;
}

} // namespace animation_blend_measurements

AnimationBlendMeasurements::AnimationBlendMeasurements(Allocator& allocator) noexcept
    : allocator_(allocator), clips_(allocator) {
}

AnimationBlendMeasurements::~AnimationBlendMeasurements() noexcept = default;

void AnimationBlendMeasurements::Start(EditorPackageSet& packages, ObjectHandle blend) noexcept {
    Release();
    packages_ = &packages;
    blend_ = blend;
}

void AnimationBlendMeasurements::Release() noexcept {
    clips_.Clear();
    packages_ = nullptr;
    blend_ = {};
    blendStamp_ = 0;
    skeleton_ = {};
    skeletonStamp_ = 0;
    skeletonError_ = ErrorCode::None;
}

bool AnimationBlendMeasurements::UsesAnalysis(uint32 axis) const noexcept {
    bool isUsed = false;
    if (packages_ != nullptr) {
        (void)ReadObject<AnimationBlend>(packages_->Registry(), packages_->Access(), blend_,
                                         [&](const AnimationBlend& blend) noexcept {
                                             isUsed = animation_blend_measurements::FindAnalysis(
                                                          blend, axis) != nullptr;
                                             return Result<void>::Success();
                                         });
    }

    return isUsed;
}

Result<ObjectHandle> AnimationBlendMeasurements::Refresh() noexcept {
    using namespace animation_blend_measurements;
    using Refreshed = Result<ObjectHandle>;
    ObjectRegistry& registry = packages_->Registry();
    const ObjectAccessContext access = packages_->Access();
    const auto blendStamp = registry.MutationStamp(access, blend_);
    if (!blendStamp) {
        return Refreshed::Failure(blendStamp.Error());
    }

    if (blendStamp.Value() != blendStamp_) {
        // 설정이 블렌드에 있다. 재생 자료는 그대로 쓸 수 있다.
        for (const UniquePtr<Clip>& clip : clips_) {
            clip->values.Clear();
        }

        blendStamp_ = blendStamp.Value();
    }

    ObjectHandle skeleton;
    if (auto read = ReadObject<AnimationBlend>(registry, access, blend_,
                                               [&](const AnimationBlend& blend) noexcept {
                                                   skeleton = blend.skeleton.Handle();
                                                   return Result<void>::Success();
                                               });
        !read) {
        return Refreshed::Failure(read.Error());
    }

    const auto skeletonStamp = registry.MutationStamp(access, skeleton);
    if (!skeletonStamp) {
        return Refreshed::Failure(skeletonStamp.Error());
    }

    if (skeleton != skeleton_ || skeletonStamp.Value() != skeletonStamp_) {
        clips_.Clear();
        const auto valid =
            ReadObject<Skeleton>(registry, access, skeleton, [&](const Skeleton& value) noexcept {
                return ValidateSkeleton(value, *registry.Names(), allocator_);
            });
        skeletonError_ = valid ? ErrorCode::None : SourceError(valid.Error());
        if (IsTransient(skeletonError_)) {
            skeleton_ = {};
            return Refreshed::Failure(skeletonError_);
        }

        skeleton_ = skeleton;
        skeletonStamp_ = skeletonStamp.Value();
    }

    return skeletonError_ == ErrorCode::None ? Refreshed::Success(skeleton)
                                             : Refreshed::Failure(skeletonError_);
}

Result<void> AnimationBlendMeasurements::BuildPlayback(ObjectHandle clip, ObjectHandle skeleton,
                                                       ClipPlayback& out) const noexcept {
    ObjectRegistry& registry = packages_->Registry();
    const ObjectAccessContext access = packages_->Access();
    const auto package = registry.GetOutermost(access, clip);
    const EditorPackageInfo* const info =
        package ? packages_->FindByPackage(package.Value()) : nullptr;
    if (info == nullptr || info->store == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ReadObject<AnimationClip>(
        registry, access, clip, [&](const AnimationClip& value) noexcept {
            ClipSource source(allocator_);
            if (auto loaded = LoadClipSource(value.source, *info->store, *registry.Names(), source);
                !loaded) {
                return loaded;
            }

            return ReadObject<Skeleton>(
                registry, access, skeleton, [&](const Skeleton& bones) noexcept {
                    return BuildClipAnalysisPlayback(source, bones, value.interpolation, out);
                });
        });
}

Result<AnimationBlendMeasurements::Clip*>
AnimationBlendMeasurements::FindClip(ObjectHandle clip, ObjectHandle skeleton) noexcept {
    using namespace animation_blend_measurements;
    using Found = Result<Clip*>;
    const auto stamp = packages_->Registry().MutationStamp(packages_->Access(), clip);
    if (!stamp) {
        return Found::Failure(stamp.Error());
    }

    for (usize index = 0; index < clips_.Size(); ++index) {
        if (clips_[index]->object != clip) {
            continue;
        }

        if (clips_[index]->stamp == stamp.Value()) {
            return Found::Success(clips_[index].Get());
        }

        (void)clips_.TryRemoveAt(index);
        break;
    }

    auto made = UniquePtr<Clip>::TryMake(allocator_, allocator_);
    if (!made) {
        return Found::Failure(made.Error());
    }

    Clip& entry = *made.Value();
    entry.object = clip;
    entry.stamp = stamp.Value();
    const auto built = BuildPlayback(clip, skeleton, entry.playback);
    entry.error = built ? ErrorCode::None : SourceError(built.Error());
    if (IsTransient(entry.error)) {
        return Found::Failure(entry.error);
    }

    if (auto added = clips_.TryPushBack(Move(made.Value())); !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(&entry);
}

Result<float> AnimationBlendMeasurements::Analyze(const Clip& clip, ObjectHandle skeleton,
                                                  uint32 axis, float rateScale) const noexcept {
    ObjectRegistry& registry = packages_->Registry();
    const ObjectAccessContext access = packages_->Access();
    float value = 0.0f;
    const auto measured = ReadObject<AnimationBlend>(
        registry, access, blend_, [&](const AnimationBlend& blend) noexcept {
            const AnimationBlendAnalysis* const analysis =
                animation_blend_measurements::FindAnalysis(blend, axis);
            if (analysis == nullptr) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            return ReadObject<AnimationClip>(
                registry, access, clip.object, [&](const AnimationClip& source) noexcept {
                    return ReadObject<Skeleton>(
                        registry, access, skeleton, [&](const Skeleton& bones) noexcept {
                            const auto result =
                                AnalyzeAnimationClip({.skeleton = &bones,
                                                      .playback = &clip.playback,
                                                      .interpolation = source.interpolation,
                                                      .retargetSource = source.retargetSource,
                                                      .clipRateScale = source.rateScale,
                                                      .sampleRateScale = rateScale},
                                                     *analysis);
                            value = result ? result.Value() : 0.0f;
                            return result ? Result<void>::Success()
                                          : Result<void>::Failure(result.Error());
                        });
                });
        });
    return measured ? Result<float>::Success(value) : Result<float>::Failure(measured.Error());
}

Result<float> AnimationBlendMeasurements::Measure(ObjectHandle clip, uint32 axis,
                                                  float rateScale) noexcept {
    using Measured = Result<float>;
    if (packages_ == nullptr || !UsesAnalysis(axis)) {
        return Measured::Failure(ErrorCode::NotReady);
    }

    const auto skeleton = Refresh();
    if (!skeleton) {
        return Measured::Failure(skeleton.Error());
    }

    const auto found = FindClip(clip, skeleton.Value());
    if (!found) {
        return Measured::Failure(found.Error());
    }

    Clip& entry = *found.Value();
    if (entry.error != ErrorCode::None) {
        return Measured::Failure(entry.error);
    }

    for (const Value& value : entry.values) {
        // 비트로 비교한다. NaN인 배율도 한 번만 잰다.
        if (value.axis == axis &&
            platform::BitCast<uint32>(value.rateScale) == platform::BitCast<uint32>(rateScale)) {
            return value.error == ErrorCode::None ? Measured::Success(value.value)
                                                  : Measured::Failure(value.error);
        }
    }

    auto measured = Analyze(entry, skeleton.Value(), axis, rateScale);
    if (measured || !animation_blend_measurements::IsTransient(measured.Error())) {
        // 적지 못하면 다음에 다시 잰다.
        (void)entry.values.TryPushBack({.axis = axis,
                                        .rateScale = rateScale,
                                        .value = measured ? measured.Value() : 0.0f,
                                        .error = measured ? ErrorCode::None : measured.Error()});
    }

    return measured;
}

} // namespace rocks::editor
