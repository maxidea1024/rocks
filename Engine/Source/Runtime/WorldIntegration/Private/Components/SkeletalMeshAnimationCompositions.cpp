#include "SkeletalMeshAnimationCompositions.h"

#include "SkinnedMeshNameText.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationCompositionChange.generated.h>
#include <WorldIntegration/Components/AnimationCompositionChange.h>
#include <WorldIntegration/Components/AnimationCompositionChangeKind.generated.h>
#include <WorldIntegration/Components/AnimationCompositionNotStartedReason.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 컴포지션 재생의 에셋 항목, 로드 대기, 시작과 조작이다(Docs/Design/AnimationComposition 6.9절).
// 이벤트와 통지는 SkeletalMeshAnimationCompositionEvents.cpp다.
namespace rocks {

namespace skeletal_mesh_animation_compositions {

constexpr LogCategory LogSkeletalMeshAnimationCompositions{
    "WorldIntegration.SkeletalMeshAnimationCompositions"};

// 컴포넌트 하나가 쥐는 에셋 수의 한도다(6.9절). 로드 slot 하나는 새 에셋을 로드하는 자리다.
constexpr uint32 MaxEntries = ComponentAnimationCompositionSlotCount - 1;

// lease의 대표 객체를 T로 빌려 fn(registry, access, 값)을 부른다.
template <class T, class Fn>
Result<void> ReadAsset(AssetManager& manager, const AssetLease& lease, Fn&& fn) noexcept {
    Result<void> result = Result<void>::Success();
    auto opened = manager.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        const auto access = registry.OwnerAccess();
        auto borrowed = registry.Resolve<T>(access, object);
        if (!borrowed) {
            result = Result<void>::Failure(borrowed.Error());
            return;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            result = Result<void>::Failure(value.Error());
            return;
        }

        result = fn(registry, access, static_cast<const T&>(*value.Value()));
    });
    return opened ? Move(result) : Result<void>::Failure(opened.Error());
}

// 같은 컴포지션 객체의 재생 자료를 찾고, 없으면 읽어서 나눠 쓰게 넣는다(EngineRuntime 33.5절).
Result<SharedPtr<const AnimationCompositionShared>>
ReadShared(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const AnimationCompositionShared>>;
    auto shared = ready.loader->FindShared<AnimationCompositionShared>(ready);
    if (shared) {
        return ReadResult::Success(Move(shared));
    }

    auto made = SharedPtr<AnimationCompositionShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    AnimationCompositionDiagnostic failure;
    auto read = ReadAsset<AnimationComposition>(
        *ready.manager, *ready.lease,
        [&](ObjectRegistry& registry, const ObjectAccessContext& access,
            const AnimationComposition& composition) noexcept {
            return ReadAnimationCompositionData(registry, access, composition, *made.Value(),
                                                &failure);
        });
    if (!read) {
        Log::Error(LogSkeletalMeshAnimationCompositions,
                   "Animation composition {Asset} could not be read: {Error} ({Issue}, index "
                   "{Index})",
                   ready.asset, ErrorCodeName(read.Error()),
                   AnimationCompositionIssueName(failure.issue), failure.index);
        return ReadResult::Failure(read.Error());
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogSkeletalMeshAnimationCompositions,
                     "Animation composition {Asset} load copy is not shared: {Error}", ready.asset,
                     ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const AnimationCompositionShared>(Move(made.Value())));
}

ComponentAssetLoader* FindLoader(const SkeletalMeshComponent& owner) noexcept {
    return owner.HasWorld() ? owner.GetWorld().GetSubsystem<ComponentAssetLoader>() : nullptr;
}

// 시간을 진행하는 컴포넌트인지다(6.9절).
bool CanPlay(const SkeletalMeshComponent& owner) noexcept {
    return owner.IsRegistered() && owner.EnablesAnimation() && owner.LeaderPoseComponent().IsNull();
}

// 기다리던 재생을 시작하지 못한 오류의 이유다.
AnimationCompositionNotStartedReason StartFailureReason(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::TypeMismatch:
        return AnimationCompositionNotStartedReason::SkeletonMismatch;
    case ErrorCode::InvalidArgument:
    case ErrorCode::NotFound:
        return AnimationCompositionNotStartedReason::InvalidOptions;
    default:
        return AnimationCompositionNotStartedReason::LoadFailed;
    }
}

// 시작하면서 다른 재생을 끊는지다. 블렌드 아웃 중인 재생을 이어받으면 끊지 않는다(6.1절).
bool StartsActive(const AnimationCompositionPlaySettings& settings) noexcept {
    return !settings.resume || settings.resume->phase == AnimationCompositionBlendPhase::In;
}

} // namespace skeletal_mesh_animation_compositions

SkeletalMeshAnimationCompositions::SkeletalMeshAnimationCompositions(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), waiting_(allocator), player_(allocator),
      slotLayers_(allocator), random_(SkeletalMeshComponent::ClipEventRandomSeed) {
}

SkeletalMeshAnimationCompositions::~SkeletalMeshAnimationCompositions() noexcept = default;

// --- 에셋 항목 ---

SkeletalMeshAnimationCompositions::Entry*
SkeletalMeshAnimationCompositions::FindEntry(AssetId asset) noexcept {
    for (Entry& entry : entries_) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

const SkeletalMeshAnimationCompositions::Entry*
SkeletalMeshAnimationCompositions::FindEntry(AssetId asset) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

bool SkeletalMeshAnimationCompositions::IsAwaited(AssetId asset) const noexcept {
    for (const Waiting& waiting : waiting_) {
        if (waiting.asset == asset) {
            return true;
        }
    }

    return false;
}

Result<SkeletalMeshAnimationCompositions::EntryPlace>
SkeletalMeshAnimationCompositions::FindPlace() noexcept {
    using PlaceResult = Result<EntryPlace>;
    EntryPlace place;
    bool hasEmpty = false;
    uint32 used = 0;
    Optional<uint32> oldest;
    for (uint32 slot = 0; slot < entries_.Size(); ++slot) {
        const Entry& entry = entries_[slot];
        if (entry.asset.IsNull()) {
            place.slot = hasEmpty ? place.slot : slot;
            hasEmpty = true;
            continue;
        }

        ++used;
        if (!IsAwaited(entry.asset) && (!oldest || entry.lastUse < entries_[*oldest].lastUse)) {
            oldest = slot;
        }
    }

    if (used == skeletal_mesh_animation_compositions::MaxEntries) {
        if (!oldest) {
            return PlaceResult::Failure(ErrorCode::CapacityExceeded);
        }

        place.evicted = oldest;
    }

    if (!hasEmpty) {
        // 쓰는 항목이 MaxEntries 이하이므로 자리 수는 로드 slot 수를 넘지 않는다.
        place.slot = static_cast<uint32>(entries_.Size());
        if (auto added = entries_.TryPushBack(Entry{}); !added) {
            return PlaceResult::Failure(added.Error());
        }
    }

    return PlaceResult::Success(place);
}

SkeletalMeshAnimationCompositions::Entry& SkeletalMeshAnimationCompositions::PutEntry(
    SkeletalMeshComponent& owner, const EntryPlace& place, AssetId asset,
    SharedPtr<const AnimationCompositionShared> data) noexcept {
    Entry& entry = entries_[place.slot];
    entry.asset = asset;
    entry.lastUse = ++useCounter_;
    entry.data = Move(data);
    if (place.evicted) {
        ReleaseEntry(owner, entries_[*place.evicted]);
    }

    return entry;
}

void SkeletalMeshAnimationCompositions::ReleaseEntry(SkeletalMeshComponent& owner,
                                                     Entry& entry) noexcept {
    if (auto* loader = skeletal_mesh_animation_compositions::FindLoader(owner)) {
        const uint32 slot = static_cast<uint32>(&entry - entries_.Data());
        loader->Release(owner.Handle(), ComponentAnimationCompositionSlotFirst + slot);
    }

    entry = Entry{};
}

void SkeletalMeshAnimationCompositions::ReleaseEntries(SkeletalMeshComponent& owner) noexcept {
    for (Entry& entry : entries_) {
        if (!entry.asset.IsNull()) {
            ReleaseEntry(owner, entry);
        }
    }

    // 등록을 해제한 동안 편집기가 설정을 바꿀 수 있다.
    slotLayers_.Invalidate();
}

Result<SkeletalMeshAnimationCompositions::Entry*>
SkeletalMeshAnimationCompositions::Acquire(SkeletalMeshComponent& owner, AssetId asset) noexcept {
    if (Entry* found = FindEntry(asset)) {
        found->lastUse = ++useCounter_;
        return Result<Entry*>::Success(found);
    }

    auto* loader = skeletal_mesh_animation_compositions::FindLoader(owner);
    if (loader == nullptr || loader->Manager() == nullptr) {
        return Result<Entry*>::Failure(ErrorCode::Unsupported);
    }

    const auto place = FindPlace();
    if (!place) {
        return Result<Entry*>::Failure(place.Error());
    }

    const uint32 loadSlot = ComponentAnimationCompositionSlotFirst + place.Value().slot;
    ComponentAssetReady ready;
    auto resident = loader->AcquireResident(owner.Handle(), loadSlot, asset, &OnReady, ready);
    if (!resident) {
        return Result<Entry*>::Failure(resident.Error());
    }

    SharedPtr<const AnimationCompositionShared> data;
    if (resident.Value()) {
        auto read = skeletal_mesh_animation_compositions::ReadShared(ready);
        if (!read) {
            loader->Release(owner.Handle(), loadSlot);
            return Result<Entry*>::Failure(read.Error());
        }

        data = Move(read.Value());
    } else if (auto requested =
                   loader->Request(owner.Handle(), loadSlot, asset,
                                   GeneratedType<AnimationComposition>::Id(), &OnReady);
               !requested) {
        return Result<Entry*>::Failure(requested.Error());
    }

    return Result<Entry*>::Success(&PutEntry(owner, place.Value(), asset, Move(data)));
}

void SkeletalMeshAnimationCompositions::OnReady(const ComponentAssetReady& ready) noexcept {
    // 에셋 범위에서 읽고, 나와서 World 범위에서 넣는다(EngineRuntime 33.4절). 컴포넌트가 이미
    // 사라졌으면 With가 실패하고 할 일이 없다.
    ErrorCode error = ready.error;
    SharedPtr<const AnimationCompositionShared> shared;
    if (error == ErrorCode::None) {
        auto read = skeletal_mesh_animation_compositions::ReadShared(ready);
        if (read) {
            shared = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    (void)ready.world->With<SkeletalMeshComponent>(
        ready.component, [&](SkeletalMeshComponent& component) noexcept {
            // 요청은 이 객체만 하므로 늘 있다.
            ROCKS_ASSERT(component.animationCompositions_);
            SkeletalMeshAnimationCompositions& compositions = *component.animationCompositions_;
            if (error == ErrorCode::None) {
                // 항목이 이미 있어 실패하지 않는다.
                (void)compositions.ApplyLoaded(component, ready.asset, Move(shared));
            } else {
                compositions.OnLoadFailed(component, ready.asset, error);
            }
        });
}

Result<void> SkeletalMeshAnimationCompositions::ApplyLoaded(
    SkeletalMeshComponent& owner, AssetId asset,
    SharedPtr<const AnimationCompositionShared> shared) noexcept {
    if (Entry* entry = FindEntry(asset)) {
        entry->data = Move(shared);
        entry->binding.Reset();
        entry->hasCheckedSlots = false;
    } else {
        const auto place = FindPlace();
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        (void)PutEntry(owner, place.Value(), asset, Move(shared));
    }

    StartReady(owner);
    return Result<void>::Success();
}

void SkeletalMeshAnimationCompositions::OnLoadFailed(SkeletalMeshComponent& owner, AssetId asset,
                                                     ErrorCode error) noexcept {
    Log::Error(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
               "Animation composition {Asset} failed to load: {Error}", asset,
               ErrorCodeName(error));
    // 처리기가 다시 재생하면 새로 로드하도록 항목을 먼저 버린다.
    if (Entry* entry = FindEntry(asset)) {
        ReleaseEntry(owner, *entry);
    }

    for (Waiting& waiting : waiting_) {
        if (waiting.asset == asset) {
            waiting.cancelled = AnimationCompositionNotStartedReason::LoadFailed;
        }
    }

    FlushCancelled(owner);
}

Result<void> SkeletalMeshAnimationCompositions::EnsureBinding(SkeletalMeshComponent& owner,
                                                              Entry& entry) noexcept {
    if (entry.binding) {
        return Result<void>::Success();
    }

    const SkinnedMeshShared* mesh = owner.LoadedSkinnedMesh();
    ROCKS_ASSERT(mesh != nullptr && entry.data);
    const AnimationCompositionShared& data = *entry.data;
    if (data.skeleton.IsNull() || data.skeleton != mesh->skeleton) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto made = SharedPtr<AnimationCompositionBinding>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Array<AnimationCompositionBindingWarning> warnings(allocator_);
    if (auto built = BuildAnimationCompositionBinding(mesh->bones, data, *made.Value(), warnings);
        !built) {
        // 본 수가 다르면 스켈레톤이 다른 것이다.
        return Result<void>::Failure(
            built.Error() == ErrorCode::InvalidArgument ? ErrorCode::TypeMismatch : built.Error());
    }

    for (const AnimationCompositionBindingWarning& warning : warnings) {
        Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                     "Animation composition {Asset} clip {Clip} binding: {Warning} (bone {Bone})",
                     entry.asset, warning.clip, ClipBindingWarningName(warning.warning.kind),
                     warning.warning.index);
    }

    for (uint32 clip = 0; clip < data.clips.Size(); ++clip) {
        if (data.clips[clip].data.additiveType != AdditiveType::None &&
            !IsValidAdditive(AnimationCompositionAdditiveInput(data, *made.Value(), clip))) {
            Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                         "Animation composition {Asset} clip {Clip} is additive but its base pose "
                         "is not available; it does not change the pose",
                         entry.asset, clip);
        }
    }

    entry.binding = Move(made.Value());
    return Result<void>::Success();
}

void SkeletalMeshAnimationCompositions::CheckSlots(SkeletalMeshComponent& owner,
                                                   Entry& entry) noexcept {
    const SkinnedMeshShared* mesh = owner.LoadedSkinnedMesh();
    ROCKS_ASSERT(mesh != nullptr && entry.data);
    // 할당에 실패하면 다음 재생이 다시 본다.
    if (entry.hasCheckedSlots || !slotLayers_.Prepare(*mesh, owner.SlotLayers())) {
        return;
    }

    entry.hasCheckedSlots = true;
    for (const AnimationCompositionTrack& track : entry.data->tracks) {
        if (!track.segments.IsEmpty() && !slotLayers_.Covers(track.slot)) {
            Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                         "Animation composition {Asset} uses slot {Slot}, but skinned mesh {Mesh} "
                         "has no slot layer for it; the pose does not change",
                         entry.asset, MeshNameText(*mesh, track.slot).View(),
                         owner.GetSkinnedAsset().asset);
        }
    }
}

void SkeletalMeshAnimationCompositions::OnSlotLayersChanged() noexcept {
    slotLayers_.Invalidate();
    for (Entry& entry : entries_) {
        entry.hasCheckedSlots = false;
    }
}

void SkeletalMeshAnimationCompositions::EvaluateLayers(SkeletalMeshComponent& owner,
                                                       const SkinnedMeshShared& mesh,
                                                       const RequiredBones& required,
                                                       Span<Transform3f> local,
                                                       CurveSet& curves) noexcept {
    auto evaluated = slotLayers_.Prepare(mesh, owner.SlotLayers());
    if (evaluated) {
        evaluated = slotLayers_.Evaluate(mesh, required, player_, local, curves);
    }

    if (!evaluated) {
        Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                     "Animation compositions on skinned mesh {Mesh} could not be applied to the "
                     "pose: {Error}",
                     owner.GetSkinnedAsset().asset, ErrorCodeName(evaluated.Error()));
    }
}

// --- 설정 ---

Result<AnimationCompositionPlayBlend> SkeletalMeshAnimationCompositions::ResolveBlend(
    SkeletalMeshComponent& owner, const AnimationCompositionBlendOverride& blend) noexcept {
    using BlendResult = Result<AnimationCompositionPlayBlend>;
    AnimationCompositionPlayBlend resolved;
    resolved.time = blend.time;
    resolved.easing = blend.easing;
    if (blend.easing != BlendEasing::Custom || blend.customCurve.IsNull()) {
        return BlendResult::Success(Move(resolved));
    }

    auto* loader = skeletal_mesh_animation_compositions::FindLoader(owner);
    if (loader == nullptr || loader->Manager() == nullptr) {
        return BlendResult::Failure(ErrorCode::NotReady);
    }

    auto lease = loader->Manager()->AcquireResidentLease(blend.customCurve);
    if (!lease) {
        return BlendResult::Failure(lease.Error());
    }

    auto curve = SharedPtr<TangentCurve>::TryMake(allocator_, allocator_);
    if (!curve) {
        return BlendResult::Failure(curve.Error());
    }

    auto read = skeletal_mesh_animation_compositions::ReadAsset<FloatCurveAsset>(
        *loader->Manager(), lease.Value(),
        [&](ObjectRegistry&, const ObjectAccessContext&, const FloatCurveAsset& asset) noexcept {
            return curve.Value()->TryCopyFrom(asset.curve);
        });
    if (!read) {
        return BlendResult::Failure(read.Error());
    }

    resolved.customCurve = Move(curve.Value());
    return BlendResult::Success(Move(resolved));
}

Result<Optional<AnimationCompositionPlayBlend>> SkeletalMeshAnimationCompositions::ResolveBlend(
    SkeletalMeshComponent& owner,
    const Optional<AnimationCompositionBlendOverride>& blend) noexcept {
    using BlendResult = Result<Optional<AnimationCompositionPlayBlend>>;
    if (!blend) {
        return BlendResult::Success(NullOpt);
    }

    auto resolved = ResolveBlend(owner, *blend);
    if (!resolved) {
        return BlendResult::Failure(resolved.Error());
    }

    return BlendResult::Success(Move(resolved.Value()));
}

Result<AnimationCompositionPlaySettings> SkeletalMeshAnimationCompositions::ResolveSettings(
    SkeletalMeshComponent& owner, const AnimationCompositionPlayOptions& options) noexcept {
    using SettingsResult = Result<AnimationCompositionPlaySettings>;
    if (!math::IsFinite(options.playRate) || (options.blendIn && options.resume)) {
        return SettingsResult::Failure(ErrorCode::InvalidArgument);
    }

    AnimationCompositionPlaySettings settings;
    settings.playRate = options.playRate;
    settings.startSection = options.startSection;
    settings.startPosition = options.startPosition;
    settings.stopOthersInGroup = options.stopOthersInGroup;
    auto blendIn = ResolveBlend(owner, options.blendIn);
    if (!blendIn) {
        return SettingsResult::Failure(blendIn.Error());
    }

    settings.blendIn = Move(blendIn.Value());
    if (options.resume) {
        auto blend = ResolveBlend(owner, options.resume->blend);
        if (!blend) {
            return SettingsResult::Failure(blend.Error());
        }

        AnimationCompositionPlayResume resume;
        resume.paused = options.resume->paused;
        resume.phase = options.resume->phase;
        resume.blend = Move(blend.Value());
        resume.blendFrom = options.resume->blendFrom;
        resume.blendElapsed = options.resume->blendElapsed;
        resume.linkOverrides = options.resume->linkOverrides;
        settings.resume = Move(resume);
    }

    return SettingsResult::Success(Move(settings));
}

// --- 시작과 대기 ---

Result<AnimationCompositionHandle>
SkeletalMeshAnimationCompositions::Play(SkeletalMeshComponent& owner, AssetId asset,
                                        const AnimationCompositionPlayOptions& options) noexcept {
    using PlayResult = Result<AnimationCompositionHandle>;
    if (!skeletal_mesh_animation_compositions::CanPlay(owner)) {
        return PlayResult::Failure(ErrorCode::Unsupported);
    }

    // 오지 않을 메시를 기다리지 않는다.
    if (owner.LoadedSkinnedMesh() == nullptr && !owner.IsMeshLoadPending()) {
        return PlayResult::Failure(ErrorCode::NotReady);
    }

    auto settings = ResolveSettings(owner, options);
    if (!settings) {
        return PlayResult::Failure(settings.Error());
    }

    auto entry = Acquire(owner, asset);
    if (!entry) {
        return PlayResult::Failure(entry.Error());
    }

    const AnimationCompositionHandle handle = AnimationCompositionHandle::Create();
    const bool ready = entry.Value()->data && owner.LoadedSkinnedMesh() != nullptr;
    const auto begun = ready ? Start(owner, *entry.Value(), handle, settings.Value(), false)
                             : Enqueue(handle, asset, settings.Value());
    return begun ? PlayResult::Success(handle) : PlayResult::Failure(begun.Error());
}

Result<void> SkeletalMeshAnimationCompositions::Preload(SkeletalMeshComponent& owner,
                                                        AssetId asset) noexcept {
    // 항목은 등록을 해제할 때 놓으므로 등록된 동안만 만든다.
    if (!owner.IsRegistered()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto entry = Acquire(owner, asset);
    return entry ? Result<void>::Success() : Result<void>::Failure(entry.Error());
}

Result<void> SkeletalMeshAnimationCompositions::Start(
    SkeletalMeshComponent& owner, Entry& entry, AnimationCompositionHandle handle,
    const AnimationCompositionPlaySettings& settings, bool paused) noexcept {
    if (auto bound = EnsureBinding(owner, entry); !bound) {
        return bound;
    }

    const bool startsActive = skeletal_mesh_animation_compositions::StartsActive(settings);
    const auto isReplaced = [&](const Waiting& waiting) noexcept {
        return startsActive && settings.stopOthersInGroup && waiting.handle.id < handle.id;
    };
    for (Waiting& waiting : waiting_) {
        if (isReplaced(waiting)) {
            if (auto reserved = waiting.cancels.TryEnsureCapacity(waiting.cancels.Size() + 1);
                !reserved) {
                return reserved;
            }
        }
    }

    AnimationCompositionPlaySource source;
    source.asset = entry.asset;
    source.data = entry.data;
    source.binding = entry.binding;
    if (auto played = player_.Play(source, settings, handle); !played) {
        return Result<void>::Failure(played.Error());
    }

    for (Waiting& waiting : waiting_) {
        if (isReplaced(waiting)) {
            const auto added = waiting.cancels.TryPushBack(
                {source.data->slotGroup, AnimationCompositionNotStartedReason::Replaced});
            ROCKS_ASSERT(added.IsOk());
        }

        if (startsActive && source.data->hasRootMotion && waiting.handle.id < handle.id) {
            waiting.isMotionReplaced = true;
        }
    }

    if (paused) {
        const auto held = player_.SetPaused(handle, true);
        ROCKS_ASSERT(held.IsOk());
    }

    CheckSlots(owner, entry);
    AnimationCompositionChange change;
    change.kind = AnimationCompositionChangeKind::Started;
    change.handle = handle;
    change.composition = source.asset;
    // 받는 쪽 하나가 조작 함수를 불러도 그 결과는 모두가 Started를 받은 뒤에 낸다.
    const bool wasDraining = draining_;
    draining_ = true;
    Notify(owner, change);
    draining_ = wasDraining;
    Drain(owner);
    return Result<void>::Success();
}

Result<void> SkeletalMeshAnimationCompositions::Enqueue(
    AnimationCompositionHandle handle, AssetId asset,
    const AnimationCompositionPlaySettings& settings) noexcept {
    Waiting waiting(allocator_);
    waiting.handle = handle;
    waiting.asset = asset;
    waiting.settings = settings;
    if (settings.resume) {
        waiting.paused = settings.resume->paused;
        waiting.settings.resume->linkOverrides = {};
        if (auto copied = waiting.links.TryAppend(settings.resume->linkOverrides); !copied) {
            return copied;
        }
    }

    return waiting_.TryPushBack(Move(waiting));
}

void SkeletalMeshAnimationCompositions::StartReady(SkeletalMeshComponent& owner) noexcept {
    // 처리기가 목록과 메시를 바꿀 수 있어 하나를 시작할 때마다 다시 찾는다.
    while (owner.LoadedSkinnedMesh() != nullptr) {
        usize index = 0;
        for (; index < waiting_.Size(); ++index) {
            // 취소한 것은 FlushCancelled가 곧 끝낸다.
            const Entry* entry = FindEntry(waiting_[index].asset);
            if (entry != nullptr && entry->data &&
                waiting_[index].cancelled == AnimationCompositionNotStartedReason::None) {
                break;
            }
        }

        if (index == waiting_.Size()) {
            return;
        }

        Waiting waiting = Move(waiting_[index]);
        // 원소를 지우는 일은 실패하지 않는다.
        (void)waiting_.TryRemoveAt(index);
        StartWaiting(owner, waiting);
    }
}

void SkeletalMeshAnimationCompositions::StartWaiting(SkeletalMeshComponent& owner,
                                                     Waiting& waiting) noexcept {
    Entry& entry = *FindEntry(waiting.asset);
    AnimationCompositionNotStartedReason reason = CancelReason(waiting, *entry.data);
    if (reason == AnimationCompositionNotStartedReason::None) {
        if (waiting.settings.resume) {
            waiting.settings.resume->paused = waiting.paused;
            waiting.settings.resume->linkOverrides = waiting.links.View();
        }

        const auto started = Start(owner, entry, waiting.handle, waiting.settings, waiting.paused);
        if (started) {
            return;
        }

        reason = skeletal_mesh_animation_compositions::StartFailureReason(started.Error());
        Log::Error(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                   "Animation composition {Asset} could not start on skinned mesh {Mesh} after "
                   "loading: {Error}",
                   waiting.asset, owner.GetSkinnedAsset().asset, ErrorCodeName(started.Error()));
    }

    NotifyNotStarted(owner, waiting.handle, waiting.asset, reason);
}

AnimationCompositionNotStartedReason
SkeletalMeshAnimationCompositions::FindGroupCancel(const Waiting& waiting,
                                                   Name slotGroup) noexcept {
    for (const GroupCancel& cancel : waiting.cancels) {
        if (cancel.slotGroup == slotGroup) {
            return cancel.reason;
        }
    }

    return AnimationCompositionNotStartedReason::None;
}

AnimationCompositionNotStartedReason SkeletalMeshAnimationCompositions::CancelReason(
    const Waiting& waiting, const AnimationCompositionShared& data) const noexcept {
    if (const auto cancelled = FindGroupCancel(waiting, data.slotGroup);
        cancelled != AnimationCompositionNotStartedReason::None) {
        return cancelled;
    }

    if (waiting.isMotionReplaced && data.hasRootMotion) {
        return AnimationCompositionNotStartedReason::Replaced;
    }

    for (const Waiting& other : waiting_) {
        const Entry* entry = FindEntry(other.asset);
        if (other.handle.id < waiting.handle.id || entry == nullptr || !entry->data ||
            !skeletal_mesh_animation_compositions::StartsActive(other.settings)) {
            continue;
        }

        // 정지한 재생은 시작하지 않으므로 아무것도 대신하지 않는다.
        if (other.cancelled != AnimationCompositionNotStartedReason::None ||
            FindGroupCancel(other, entry->data->slotGroup) !=
                AnimationCompositionNotStartedReason::None) {
            continue;
        }

        const bool sameGroup =
            other.settings.stopOthersInGroup && entry->data->slotGroup == data.slotGroup;
        const bool bothMove = entry->data->hasRootMotion && data.hasRootMotion;
        if (sameGroup || bothMove) {
            return AnimationCompositionNotStartedReason::Replaced;
        }
    }

    return AnimationCompositionNotStartedReason::None;
}

const SkeletalMeshAnimationCompositions::Waiting*
SkeletalMeshAnimationCompositions::FindWaiting(AnimationCompositionHandle handle) const noexcept {
    for (const Waiting& waiting : waiting_) {
        if (waiting.handle == handle) {
            return &waiting;
        }
    }

    return nullptr;
}

SkeletalMeshAnimationCompositions::Waiting*
SkeletalMeshAnimationCompositions::FindWaiting(AnimationCompositionHandle handle) noexcept {
    for (Waiting& waiting : waiting_) {
        if (waiting.handle == handle) {
            return &waiting;
        }
    }

    return nullptr;
}

void SkeletalMeshAnimationCompositions::CancelAll(
    SkeletalMeshComponent& owner, AnimationCompositionNotStartedReason reason) noexcept {
    for (Waiting& waiting : waiting_) {
        waiting.cancelled = reason;
    }

    FlushCancelled(owner);
}

void SkeletalMeshAnimationCompositions::FlushCancelled(SkeletalMeshComponent& owner) noexcept {
    // 처리기가 새로 요청한 재생은 표시가 없어 남는다.
    usize index = 0;
    while (index < waiting_.Size()) {
        const AnimationCompositionNotStartedReason reason = waiting_[index].cancelled;
        if (reason == AnimationCompositionNotStartedReason::None) {
            ++index;
            continue;
        }

        const AnimationCompositionHandle handle = waiting_[index].handle;
        const AssetId asset = waiting_[index].asset;
        (void)waiting_.TryRemoveAt(index);
        NotifyNotStarted(owner, handle, asset, reason);
        index = 0;
    }
}

void SkeletalMeshAnimationCompositions::OnMeshChanged() noexcept {
    for (Entry& entry : entries_) {
        entry.binding.Reset();
    }

    player_.EndAll();
}

void SkeletalMeshAnimationCompositions::OnMeshSettled(SkeletalMeshComponent& owner) noexcept {
    Drain(owner);
    StartReady(owner);
}

void SkeletalMeshAnimationCompositions::OnMeshLoadFailed(SkeletalMeshComponent& owner) noexcept {
    CancelAll(owner, AnimationCompositionNotStartedReason::LoadFailed);
}

void SkeletalMeshAnimationCompositions::Reset(SkeletalMeshComponent& owner, bool silent) noexcept {
    const bool wasSilent = silent_;
    silent_ = silent;
    // 처리기가 새로 요청한 재생까지 취소하지 않게 지금 있는 것만 먼저 표시한다.
    for (Waiting& waiting : waiting_) {
        waiting.cancelled = AnimationCompositionNotStartedReason::ComponentReset;
    }

    player_.EndAll();
    DrainNow(owner);
    FlushCancelled(owner);
    silent_ = wasSilent;
}

// --- 조작 ---

Result<void> SkeletalMeshAnimationCompositions::Stop(
    SkeletalMeshComponent& owner, AnimationCompositionHandle handle,
    const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept {
    if (Waiting* waiting = FindWaiting(handle)) {
        waiting->cancelled = AnimationCompositionNotStartedReason::Stopped;
        FlushCancelled(owner);
        return Result<void>::Success();
    }

    auto blend = ResolveBlend(owner, blendOut);
    if (!blend) {
        return Result<void>::Failure(blend.Error());
    }

    auto stopped = player_.Stop(handle, blend.Value());
    Drain(owner);
    return stopped;
}

Result<void> SkeletalMeshAnimationCompositions::StopGroup(
    SkeletalMeshComponent& owner, Name slotGroup,
    const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept {
    auto blend = ResolveBlend(owner, blendOut);
    if (!blend) {
        return Result<void>::Failure(blend.Error());
    }

    for (Waiting& waiting : waiting_) {
        if (auto reserved = waiting.cancels.TryEnsureCapacity(waiting.cancels.Size() + 1);
            !reserved) {
            return reserved;
        }
    }

    if (auto stopped = player_.StopGroup(slotGroup, blend.Value()); !stopped) {
        return stopped;
    }

    for (Waiting& waiting : waiting_) {
        const Entry* entry = FindEntry(waiting.asset);
        if (entry == nullptr || !entry->data) {
            const auto added = waiting.cancels.TryPushBack(
                {slotGroup, AnimationCompositionNotStartedReason::Stopped});
            ROCKS_ASSERT(added.IsOk());
        } else if (entry->data->slotGroup == slotGroup) {
            waiting.cancelled = AnimationCompositionNotStartedReason::Stopped;
        }
    }

    FlushCancelled(owner);
    Drain(owner);
    return Result<void>::Success();
}

Result<void> SkeletalMeshAnimationCompositions::StopAll(
    SkeletalMeshComponent& owner,
    const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept {
    auto blend = ResolveBlend(owner, blendOut);
    if (!blend) {
        return Result<void>::Failure(blend.Error());
    }

    if (auto stopped = player_.StopAll(blend.Value()); !stopped) {
        return stopped;
    }

    CancelAll(owner, AnimationCompositionNotStartedReason::Stopped);
    Drain(owner);
    return Result<void>::Success();
}

Result<void> SkeletalMeshAnimationCompositions::JumpToSection(SkeletalMeshComponent& owner,
                                                              AnimationCompositionHandle handle,
                                                              Name section) noexcept {
    if (FindWaiting(handle) != nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto jumped = player_.JumpToSection(handle, section);
    Drain(owner);
    return jumped;
}

Result<void> SkeletalMeshAnimationCompositions::SetNextSection(SkeletalMeshComponent& owner,
                                                               AnimationCompositionHandle handle,
                                                               Name section, Name next) noexcept {
    if (FindWaiting(handle) != nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto linked = player_.SetNextSection(handle, section, next);
    Drain(owner);
    return linked;
}

Result<void> SkeletalMeshAnimationCompositions::SetPosition(SkeletalMeshComponent& owner,
                                                            AnimationCompositionHandle handle,
                                                            float seconds,
                                                            bool fireEvents) noexcept {
    if (FindWaiting(handle) != nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto moved = player_.SetPosition(handle, seconds, fireEvents);
    Drain(owner);
    return moved;
}

Result<void> SkeletalMeshAnimationCompositions::SetPlayRate(SkeletalMeshComponent& owner,
                                                            AnimationCompositionHandle handle,
                                                            float rate) noexcept {
    if (Waiting* waiting = FindWaiting(handle)) {
        // 에셋의 배율을 아직 모르면 시작할 때 곱을 검사한다.
        const Entry* entry = FindEntry(waiting->asset);
        const float assetRate = entry != nullptr && entry->data ? entry->data->rateScale : 1.0f;
        if (!math::IsFinite(rate) || !math::IsFinite(rate * assetRate)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        waiting->settings.playRate = rate;
        return Result<void>::Success();
    }

    auto changed = player_.SetPlayRate(handle, rate);
    Drain(owner);
    return changed;
}

Result<void> SkeletalMeshAnimationCompositions::SetPaused(SkeletalMeshComponent& owner,
                                                          AnimationCompositionHandle handle,
                                                          bool paused) noexcept {
    if (Waiting* waiting = FindWaiting(handle)) {
        waiting->paused = paused;
        return Result<void>::Success();
    }

    auto changed = player_.SetPaused(handle, paused);
    Drain(owner);
    return changed;
}

Optional<AnimationCompositionStatus>
SkeletalMeshAnimationCompositions::Find(AnimationCompositionHandle handle) const noexcept {
    AnimationCompositionStatus status;
    if (const Waiting* waiting = FindWaiting(handle)) {
        status.asset = waiting->asset;
        status.playRate = waiting->settings.playRate;
        status.paused = waiting->paused;
        status.loading = true;
        return status;
    }

    const auto playing = player_.Find(handle);
    if (!playing) {
        return NullOpt;
    }

    static_cast<AnimationCompositionPlayStatus&>(status) = *playing;
    return status;
}

Result<void> SkeletalMeshAnimationCompositions::CopyLinkOverrides(
    AnimationCompositionHandle handle, Array<AnimationCompositionLink>& out) const noexcept {
    return FindWaiting(handle) != nullptr ? Result<void>::Failure(ErrorCode::NotReady)
                                          : player_.CopyLinkOverrides(handle, out);
}

AnimationCompositionHandle
SkeletalMeshAnimationCompositions::Active(Name slotGroup) const noexcept {
    return player_.Active(slotGroup);
}

} // namespace rocks
