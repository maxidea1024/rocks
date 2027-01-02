#include "SkeletalMeshAnimationCompositions.h"

#include "SkeletalMeshGraphPlayback.h"
#include "SkinnedMeshNameText.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Composition/CompositionBlendMode.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/Composition/AnimationSlotOptions.h>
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

// 같은 클립 객체의 슬롯 재생 자료를 찾고, 없으면 읽어서 나눠 쓰게 넣는다.
Result<SharedPtr<const AnimationSlotClipShared>>
ReadSharedClip(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const AnimationSlotClipShared>>;
    auto shared = ready.loader->FindShared<AnimationSlotClipShared>(ready);
    if (shared) {
        return ReadResult::Success(Move(shared));
    }

    auto made = SharedPtr<AnimationSlotClipShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    AnimationCompositionDiagnostic failure;
    Result<void> read = Result<void>::Success();
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        read = ReadAnimationSlotClipData(registry, registry.OwnerAccess(), object, *made.Value(),
                                         &failure);
    });
    if (!opened || !read) {
        const ErrorCode error = opened ? read.Error() : opened.Error();
        Log::Error(LogSkeletalMeshAnimationCompositions,
                   "Animation clip {Asset} could not be read for playing in a slot: {Error} "
                   "({Issue})",
                   ready.asset, ErrorCodeName(error), AnimationCompositionIssueName(failure.issue));
        return ReadResult::Failure(error);
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogSkeletalMeshAnimationCompositions,
                     "Animation clip {Asset} slot load copy is not shared: {Error}", ready.asset,
                     ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const AnimationSlotClipShared>(Move(made.Value())));
}

ComponentAssetLoader* FindLoader(const SkeletalMeshComponent& owner) noexcept {
    return owner.HasWorld() ? owner.GetWorld().GetSubsystem<ComponentAssetLoader>() : nullptr;
}

// 파괴를 기다리는 컴포넌트인지다. 시작해도 Started를 내지 못한다(6.9절).
bool IsBeingDestroyed(const SkeletalMeshComponent& owner) noexcept {
    if (!owner.HasWorld()) {
        return false;
    }

    auto state = owner.GetWorld().GetComponentState(owner.Handle());
    return !state || state.Value() == ComponentState::PendingDestroy;
}

// 시간을 진행하는 컴포넌트인지다(6.9절).
bool CanPlay(const SkeletalMeshComponent& owner) noexcept {
    return owner.IsRegistered() && owner.EnablesAnimation() &&
           owner.LeaderPoseComponent().IsNull() && owner.PoseSource().IsNull() &&
           !IsBeingDestroyed(owner);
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

// 메시에 본별 블렌드 프로필 name이 있는지다. 빈 이름은 프로필을 쓰지 않는 것이라 참이다.
bool HasBoneProfile(const SkinnedMeshShared& mesh, Name name) noexcept {
    return name.IsNone() || mesh.bones.FindBlendProfile(name) != nullptr;
}

// 재생이 쓰는 프로필이 모두 메시에 있는지다. 에셋의 프로필은 로드할 때 검증했지만 클립 재생의
// 블렌드는 설정에서 온다.
bool HasBoneProfiles(const SkinnedMeshShared& mesh, const AnimationCompositionData& data,
                     const AnimationCompositionPlaySettings& settings) noexcept {
    return HasBoneProfile(mesh, data.blendIn.boneProfile) &&
           HasBoneProfile(mesh, data.blendOut.boneProfile) &&
           (!settings.blendIn || HasBoneProfile(mesh, settings.blendIn->boneProfile)) &&
           (!settings.resume || HasBoneProfile(mesh, settings.resume->blend.boneProfile));
}

} // namespace skeletal_mesh_animation_compositions

SkeletalMeshAnimationCompositions::SkeletalMeshAnimationCompositions(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), waiting_(allocator), missingLayers_(allocator),
      follows_(allocator), timingEdges_(allocator), player_(allocator), slotLayers_(allocator),
      slotPlaybacks_(allocator), random_(SkeletalMeshComponent::ClipEventRandomSeed) {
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

SkeletalMeshAnimationCompositions::Entry&
SkeletalMeshAnimationCompositions::PutEntry(SkeletalMeshComponent& owner, const EntryPlace& place,
                                            AssetId asset, AssetKind kind,
                                            LoadedAsset loaded) noexcept {
    Entry& entry = entries_[place.slot];
    entry.asset = asset;
    entry.kind = kind;
    entry.lastUse = ++useCounter_;
    entry.loaded = Move(loaded);
    PrepareInertialPose(owner, entry.loaded);
    if (place.evicted) {
        ReleaseEntry(owner, entries_[*place.evicted]);
    }

    return entry;
}

void SkeletalMeshAnimationCompositions::PrepareInertialPose(SkeletalMeshComponent& owner,
                                                            const LoadedAsset& loaded) noexcept {
    const AnimationCompositionShared* data = loaded.composition.Get();
    if (data != nullptr && (data->blendIn.mode == CompositionBlendMode::Inertial ||
                            data->blendOut.mode == CompositionBlendMode::Inertial)) {
        // 실패해도 재생할 때 다시 만든다. 처음 관성 블렌드가 속도 없이 시작할 뿐이다.
        (void)owner.EnsureInertialPose();
    }
}

void SkeletalMeshAnimationCompositions::ReleaseEntry(SkeletalMeshComponent& owner,
                                                     Entry& entry) noexcept {
    if (auto* loader = skeletal_mesh_animation_compositions::FindLoader(owner)) {
        const uint32 slot = static_cast<uint32>(&entry - entries_.Data());
        loader->Release(owner.Handle(), ComponentAnimationCompositionSlotFirst + slot);
    }

    ForgetMissingLayers(entry.asset);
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
SkeletalMeshAnimationCompositions::Acquire(SkeletalMeshComponent& owner, AssetId asset,
                                           AssetKind kind) noexcept {
    if (Entry* found = FindEntry(asset)) {
        if (found->kind != kind) {
            return Result<Entry*>::Failure(ErrorCode::TypeMismatch);
        }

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
    const bool isClip = kind == AssetKind::SlotClip;
    const auto onReady = isClip ? &OnClipReady : &OnCompositionReady;
    ComponentAssetReady ready;
    auto resident = loader->AcquireResident(owner.Handle(), loadSlot, asset, onReady, ready);
    if (!resident) {
        return Result<Entry*>::Failure(resident.Error());
    }

    LoadedAsset loaded;
    if (resident.Value()) {
        auto read = ReadLoaded(ready, kind);
        if (!read) {
            loader->Release(owner.Handle(), loadSlot);
            return Result<Entry*>::Failure(read.Error());
        }

        loaded = Move(read.Value());
    } else {
        const auto type =
            isClip ? GeneratedType<AnimationClip>::Id() : GeneratedType<AnimationComposition>::Id();
        if (auto requested = loader->Request(owner.Handle(), loadSlot, asset, type, onReady);
            !requested) {
            return Result<Entry*>::Failure(requested.Error());
        }
    }

    return Result<Entry*>::Success(&PutEntry(owner, place.Value(), asset, kind, Move(loaded)));
}

Result<SkeletalMeshAnimationCompositions::LoadedAsset>
SkeletalMeshAnimationCompositions::ReadLoaded(const ComponentAssetReady& ready,
                                              AssetKind kind) noexcept {
    using LoadResult = Result<LoadedAsset>;
    LoadedAsset loaded;
    if (kind == AssetKind::SlotClip) {
        auto read = skeletal_mesh_animation_compositions::ReadSharedClip(ready);
        if (!read) {
            return LoadResult::Failure(read.Error());
        }

        loaded.clip = Move(read.Value());
        return LoadResult::Success(Move(loaded));
    }

    auto read = skeletal_mesh_animation_compositions::ReadShared(ready);
    if (!read) {
        return LoadResult::Failure(read.Error());
    }

    loaded.composition = Move(read.Value());
    return LoadResult::Success(Move(loaded));
}

const char* SkeletalMeshAnimationCompositions::KindName(AssetKind kind) noexcept {
    return kind == AssetKind::SlotClip ? "Animation clip" : "Animation composition";
}

void SkeletalMeshAnimationCompositions::OnCompositionReady(
    const ComponentAssetReady& ready) noexcept {
    // 에셋 범위에서 읽고, 나와서 World 범위에서 넣는다(EngineRuntime 33.4절).
    Deliver(ready, ready.error == ErrorCode::None ? ReadLoaded(ready, AssetKind::Composition)
                                                  : Result<LoadedAsset>::Failure(ready.error));
}

void SkeletalMeshAnimationCompositions::OnClipReady(const ComponentAssetReady& ready) noexcept {
    Deliver(ready, ready.error == ErrorCode::None ? ReadLoaded(ready, AssetKind::SlotClip)
                                                  : Result<LoadedAsset>::Failure(ready.error));
}

void SkeletalMeshAnimationCompositions::Deliver(const ComponentAssetReady& ready,
                                                Result<LoadedAsset> loaded) noexcept {
    if (!loaded && ready.refreshed) {
        // 새 판을 읽지 못했다. 읽어 둔 판으로 계속 재생한다.
        ready.loader->KeepCurrentVersion(ready, loaded.Error());
        return;
    }

    // 컴포넌트가 이미 사라졌으면 With가 실패하고 할 일이 없다.
    (void)ready.world->With<SkeletalMeshComponent>(
        ready.component, [&](SkeletalMeshComponent& component) noexcept {
            // 요청은 이 객체만 하므로 늘 있다.
            ROCKS_ASSERT(component.animationCompositions_);
            SkeletalMeshAnimationCompositions& compositions = *component.animationCompositions_;
            if (!loaded) {
                compositions.OnLoadFailed(component, ready.asset, loaded.Error());
                return;
            }

            const AssetKind kind =
                loaded.Value().clip ? AssetKind::SlotClip : AssetKind::Composition;
            // 같은 종류의 항목이 이미 있어 실패하지 않는다.
            (void)compositions.Apply(component, ready.asset, kind, Move(loaded.Value()));
        });
}

Result<void> SkeletalMeshAnimationCompositions::ApplyLoaded(
    SkeletalMeshComponent& owner, AssetId asset,
    SharedPtr<const AnimationCompositionShared> shared) noexcept {
    LoadedAsset loaded;
    loaded.composition = Move(shared);
    return Apply(owner, asset, AssetKind::Composition, Move(loaded));
}

Result<void> SkeletalMeshAnimationCompositions::ApplyLoadedClip(
    SkeletalMeshComponent& owner, AssetId clip,
    SharedPtr<const AnimationSlotClipShared> shared) noexcept {
    LoadedAsset loaded;
    loaded.clip = Move(shared);
    return Apply(owner, clip, AssetKind::SlotClip, Move(loaded));
}

Result<void> SkeletalMeshAnimationCompositions::Apply(SkeletalMeshComponent& owner, AssetId asset,
                                                      AssetKind kind, LoadedAsset loaded) noexcept {
    Entry* entry = FindEntry(asset);
    if (entry == nullptr) {
        const auto place = FindPlace();
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        entry = &PutEntry(owner, place.Value(), asset, kind, Move(loaded));
    } else if (entry->kind != kind) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    } else {
        entry->loaded = Move(loaded);
        PrepareInertialPose(owner, entry->loaded);
        entry->binding.Reset();
        ForgetMissingLayers(asset);
    }

    FillWaiting(*entry);
    FlushCancelled(owner);
    StartReady(owner);
    return Result<void>::Success();
}

void SkeletalMeshAnimationCompositions::FillWaiting(const Entry& entry) noexcept {
    for (Waiting& waiting : waiting_) {
        if (waiting.asset != entry.asset ||
            waiting.cancelled != AnimationCompositionNotStartedReason::None) {
            continue;
        }

        auto data = MakePlayData(entry, waiting.clip);
        if (data) {
            waiting.data = Move(data.Value());
            continue;
        }

        waiting.cancelled = skeletal_mesh_animation_compositions::StartFailureReason(data.Error());
        Log::Error(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                   "{Kind} {Asset} could not be played after loading: {Error}",
                   KindName(entry.kind), entry.asset, ErrorCodeName(data.Error()));
    }
}

Result<SharedPtr<const AnimationCompositionData>> SkeletalMeshAnimationCompositions::MakePlayData(
    const Entry& entry, const Optional<AnimationSlotClipSettings>& clip) const noexcept {
    using DataResult = Result<SharedPtr<const AnimationCompositionData>>;
    ROCKS_ASSERT(entry.loaded && clip.HasValue() == (entry.kind == AssetKind::SlotClip));
    if (!clip) {
        return DataResult::Success(entry.loaded.composition);
    }

    auto made = SharedPtr<AnimationCompositionData>::TryMake(allocator_, allocator_);
    if (!made) {
        return DataResult::Failure(made.Error());
    }

    if (auto built = BuildAnimationSlotClipComposition(*entry.loaded.clip, *clip, *made.Value());
        !built) {
        return DataResult::Failure(built.Error());
    }

    return DataResult::Success(Move(made.Value()));
}

void SkeletalMeshAnimationCompositions::OnLoadFailed(SkeletalMeshComponent& owner, AssetId asset,
                                                     ErrorCode error) noexcept {
    // 처리기가 다시 재생하면 새로 로드하도록 항목을 먼저 버린다.
    if (Entry* entry = FindEntry(asset)) {
        Log::Error(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                   "{Kind} {Asset} failed to load: {Error}", KindName(entry->kind), asset,
                   ErrorCodeName(error));
        ReleaseEntry(owner, *entry);
    }

    for (Waiting& waiting : waiting_) {
        if (waiting.asset == asset) {
            waiting.cancelled = AnimationCompositionNotStartedReason::LoadFailed;
        }
    }

    FlushCancelled(owner);
}

Result<void>
SkeletalMeshAnimationCompositions::EnsureBinding(SkeletalMeshComponent& owner, Entry& entry,
                                                 const AnimationCompositionData& data) noexcept {
    if (entry.binding) {
        return Result<void>::Success();
    }

    const SkinnedMeshShared* mesh = owner.LoadedSkinnedMesh();
    ROCKS_ASSERT(mesh != nullptr);
    if (data.skeleton.IsNull() || data.skeleton != mesh->skeleton) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto made = SharedPtr<AnimationCompositionBinding>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Array<SharedAnimationClipWarning> warnings(allocator_);
    if (auto built = BuildAnimationCompositionBinding(mesh->bones, data, *made.Value(), warnings);
        !built) {
        // 본 수가 다르면 스켈레톤이 다른 것이다.
        return Result<void>::Failure(
            built.Error() == ErrorCode::InvalidArgument ? ErrorCode::TypeMismatch : built.Error());
    }

    for (const SharedAnimationClipWarning& warning : warnings) {
        Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                     "{Kind} {Asset} clip {Clip} binding: {Warning} (bone {Bone})",
                     KindName(entry.kind), entry.asset, warning.clip,
                     ClipBindingWarningName(warning.warning.kind), warning.warning.index);
    }

    for (uint32 clip = 0; clip < data.clips.Size(); ++clip) {
        if (data.clips[clip].data->additiveType != AdditiveType::None &&
            !IsValidAdditive(AnimationCompositionAdditiveInput(data, *made.Value(), clip))) {
            Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                         "{Kind} {Asset} clip {Clip} is additive but its base pose is not "
                         "available; it does not change the pose",
                         KindName(entry.kind), entry.asset, clip);
        }
    }

    entry.binding = Move(made.Value());
    return Result<void>::Success();
}

void SkeletalMeshAnimationCompositions::CheckSlots(SkeletalMeshComponent& owner, AssetId asset,
                                                   const AnimationCompositionData& data) noexcept {
    const SkinnedMeshShared* mesh = owner.LoadedSkinnedMesh();
    ROCKS_ASSERT(mesh != nullptr);
    const bool playsGraph = owner.IsAnimationGraphPlaying();
    // 미리 보기 슬롯은 다른 슬롯을 일부러 감춘다.
    if (!playsGraph && !owner.previewSlotLayers_.IsEmpty()) {
        return;
    }

    // 할당에 실패하면 다음 재생이 다시 본다.
    if (!playsGraph && !slotLayers_.Prepare(*mesh, ShownSlotLayers(owner))) {
        return;
    }

    const auto isShown = [&](Name slot) noexcept {
        if (!playsGraph) {
            return slotLayers_.Covers(slot);
        }

        return owner.graphPlayback_->Instance().ShowsSlot(slot);
    };
    const Entry* entry = FindEntry(asset);
    const char* kind = KindName(entry != nullptr ? entry->kind : AssetKind::Composition);
    for (const AnimationCompositionTrack& track : data.tracks) {
        if (track.segments.IsEmpty() || isShown(track.slot) ||
            HasReportedMissingLayer(asset, track.slot)) {
            continue;
        }

        // 적지 못하면 다음 재생이 한 번 더 알린다.
        (void)missingLayers_.TryPushBack({asset, track.slot});
        const NameLease slot = MeshNameText(*mesh, track.slot);
        if (playsGraph) {
            Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                         "{Kind} {Asset} uses slot {Slot}, but animation graph {Graph} has no slot "
                         "node for it; the pose does not change",
                         kind, asset, slot.View(), owner.GetAnimationGraph().asset);
        } else {
            Log::Warning(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                         "{Kind} {Asset} uses slot {Slot}, but skinned mesh {Mesh} has no slot "
                         "layer for it; the pose does not change",
                         kind, asset, slot.View(), owner.GetSkinnedAsset().asset);
        }
    }
}

void SkeletalMeshAnimationCompositions::OnAnimationGraphChanged(
    SkeletalMeshComponent& owner) noexcept {
    missingLayers_.Clear();
    if (owner.IsAnimationGraphPlaying()) {
        CheckPlayingSlots(owner);
    }
}

void SkeletalMeshAnimationCompositions::OnAnimationLayersChanged(
    SkeletalMeshComponent& owner) noexcept {
    const AnimationGraphInstance& graph = owner.graphPlayback_->Instance();
    for (usize index = missingLayers_.Size(); index-- > 0;) {
        if (graph.ShowsSlot(missingLayers_[index].slot)) {
            (void)missingLayers_.TryRemoveAtSwap(index);
        }
    }

    CheckPlayingSlots(owner);
}

void SkeletalMeshAnimationCompositions::CheckPlayingSlots(SkeletalMeshComponent& owner) noexcept {
    if (owner.LoadedSkinnedMesh() == nullptr || player_.IsIdle()) {
        return;
    }

    // 할당에 실패하면 다음 재생이 알린다.
    Array<AnimationCompositionPlaySource> playing(allocator_);
    if (!player_.CollectSources(playing)) {
        return;
    }

    for (const AnimationCompositionPlaySource& source : playing) {
        CheckSlots(owner, source.asset, *source.data);
    }
}

bool SkeletalMeshAnimationCompositions::HasReportedMissingLayer(AssetId asset,
                                                                Name slot) const noexcept {
    for (const MissingLayer& missing : missingLayers_) {
        if (missing.asset == asset && missing.slot == slot) {
            return true;
        }
    }

    return false;
}

void SkeletalMeshAnimationCompositions::ForgetMissingLayers(AssetId asset) noexcept {
    for (usize index = missingLayers_.Size(); index-- > 0;) {
        if (missingLayers_[index].asset == asset) {
            (void)missingLayers_.TryRemoveAtSwap(index);
        }
    }
}

Span<const AnimationSlotLayer>
SkeletalMeshAnimationCompositions::ShownSlotLayers(const SkeletalMeshComponent& owner) noexcept {
    return owner.previewSlotLayers_.IsEmpty() ? owner.SlotLayers()
                                              : owner.previewSlotLayers_.View();
}

void SkeletalMeshAnimationCompositions::OnSlotLayersChanged() noexcept {
    slotLayers_.Invalidate();
    missingLayers_.Clear();
}

Result<bool>
SkeletalMeshAnimationCompositions::PrepareLayers(const SkeletalMeshComponent& owner,
                                                 const SkinnedMeshShared& mesh) noexcept {
    if (auto prepared = slotLayers_.Prepare(mesh, ShownSlotLayers(owner)); !prepared) {
        return Result<bool>::Failure(prepared.Error());
    }

    return slotLayers_.SkipCovered(player_);
}

Result<void> SkeletalMeshAnimationCompositions::EvaluateLayers(
    const SkeletalMeshComponent& owner, const SkinnedMeshShared& mesh,
    const RequiredBones& required, const AnimationAttributeBlendModeTable* attributeModes,
    Span<Transform3f> local, PoseChannels& channels) noexcept {
    AnimationSlotOptions options;
    // root의 움직임을 Actor에 쓰거나 버리면 pose의 root를 고정한다(8.3절).
    options.extractRootMotion = owner.RootMotionMode() != RootMotionMode::None;
    options.attributeModes = attributeModes;
    return slotLayers_.Evaluate(mesh, required, player_, options, local, channels);
}

Result<float>
SkeletalMeshAnimationCompositions::BlendRootMotion(const SkeletalMeshComponent& owner,
                                                   const SkinnedMeshShared& mesh,
                                                   RootMotionAccumulator& motion) noexcept {
    if (auto prepared = slotLayers_.Prepare(mesh, ShownSlotLayers(owner)); !prepared) {
        return Result<float>::Failure(prepared.Error());
    }

    return slotLayers_.BlendRootMotion(player_, motion);
}

Result<void>
SkeletalMeshAnimationCompositions::AddGraphRootMotion(Span<const AnimationGraphSlotShare> shares,
                                                      RootMotionAccumulator& motion) noexcept {
    for (const AnimationGraphSlotShare& share : shares) {
        if (auto collected = player_.CollectSlot(share.slot, slotPlaybacks_); !collected) {
            return collected;
        }

        (void)BlendSlotRootMotion(player_, slotPlaybacks_.View(), share.rootMotion, motion);
    }

    return Result<void>::Success();
}

// --- 설정 ---

Result<AnimationCompositionPlayBlend> SkeletalMeshAnimationCompositions::ResolveBlend(
    SkeletalMeshComponent& owner, const AnimationCompositionBlendOverride& blend) noexcept {
    using BlendResult = Result<AnimationCompositionPlayBlend>;
    AnimationCompositionPlayBlend resolved;
    resolved.time = blend.time;
    resolved.easing = blend.easing;
    resolved.mode = blend.mode;
    resolved.boneProfile = blend.boneProfile;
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

Result<Optional<AnimationCompositionPlayBlend>> SkeletalMeshAnimationCompositions::ResolveBlendOut(
    SkeletalMeshComponent& owner,
    const Optional<AnimationCompositionBlendOverride>& blend) noexcept {
    // 메시가 없으면 재생 중인 것도 없어 이름을 볼 필요가 없다.
    const SkinnedMeshShared* mesh = owner.LoadedSkinnedMesh();
    if (blend && mesh != nullptr &&
        !skeletal_mesh_animation_compositions::HasBoneProfile(*mesh, blend->boneProfile)) {
        return Result<Optional<AnimationCompositionPlayBlend>>::Failure(ErrorCode::InvalidArgument);
    }

    return ResolveBlend(owner, blend);
}

Result<AnimationCompositionPlaySettings> SkeletalMeshAnimationCompositions::ResolveSettings(
    SkeletalMeshComponent& owner, const AnimationCompositionPlayOptions& options) noexcept {
    using SettingsResult = Result<AnimationCompositionPlaySettings>;
    if (!math::IsFinite(options.playRate) ||
        (options.resume && (options.blendIn || options.autoBlendOut))) {
        return SettingsResult::Failure(ErrorCode::InvalidArgument);
    }

    AnimationCompositionPlaySettings settings;
    settings.playRate = options.playRate;
    settings.startSection = options.startSection;
    settings.startPosition = options.startPosition;
    settings.stopOthersInGroup = options.stopOthersInGroup;
    settings.autoBlendOut = options.autoBlendOut;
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
        resume.autoBlendOut = options.resume->autoBlendOut;
        settings.resume = Move(resume);
    }

    return SettingsResult::Success(Move(settings));
}

// --- 시작과 대기 ---

Result<void>
SkeletalMeshAnimationCompositions::CheckPlayable(const SkeletalMeshComponent& owner) noexcept {
    if (!skeletal_mesh_animation_compositions::CanPlay(owner)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 오지 않을 메시를 기다리지 않는다.
    return owner.LoadedSkinnedMesh() == nullptr && !owner.IsMeshLoadPending()
               ? Result<void>::Failure(ErrorCode::NotReady)
               : Result<void>::Success();
}

Result<AnimationCompositionHandle>
SkeletalMeshAnimationCompositions::Play(SkeletalMeshComponent& owner, AssetId asset,
                                        const AnimationCompositionPlayOptions& options) noexcept {
    using PlayResult = Result<AnimationCompositionHandle>;
    if (auto playable = CheckPlayable(owner); !playable) {
        return PlayResult::Failure(playable.Error());
    }

    auto settings = ResolveSettings(owner, options);
    return settings ? Begin(owner, asset, settings.Value(), NullOpt)
                    : PlayResult::Failure(settings.Error());
}

Result<AnimationCompositionHandle>
SkeletalMeshAnimationCompositions::PlayClip(SkeletalMeshComponent& owner, AssetId clip, Name slot,
                                            const ClipInSlotOptions& options) noexcept {
    using PlayResult = Result<AnimationCompositionHandle>;
    if (auto playable = CheckPlayable(owner); !playable) {
        return PlayResult::Failure(playable.Error());
    }

    const bool isValidStart =
        math::IsFinite(options.startPosition) && options.startPosition >= 0.0f;
    if (!math::IsFinite(options.playRate) || !isValidStart) {
        return PlayResult::Failure(ErrorCode::InvalidArgument);
    }

    auto blendIn = ResolveBlend(owner, options.blendIn);
    if (!blendIn) {
        return PlayResult::Failure(blendIn.Error());
    }

    auto blendOut = ResolveBlend(owner, options.blendOut);
    if (!blendOut) {
        return PlayResult::Failure(blendOut.Error());
    }

    AnimationSlotClipSettings clipSettings;
    clipSettings.slot = slot;
    clipSettings.blendIn = Move(blendIn.Value());
    clipSettings.blendOut = Move(blendOut.Value());
    clipSettings.loopCount = options.loopCount;
    clipSettings.blendOutTriggerTime = options.blendOutTriggerTime;
    if (!IsValidAnimationSlotClipSettings(clipSettings)) {
        return PlayResult::Failure(ErrorCode::InvalidArgument);
    }

    AnimationCompositionPlaySettings settings;
    settings.playRate = options.playRate;
    settings.startPosition = options.startPosition;
    return Begin(owner, clip, settings, clipSettings);
}

Result<AnimationCompositionHandle>
SkeletalMeshAnimationCompositions::Begin(SkeletalMeshComponent& owner, AssetId asset,
                                         const AnimationCompositionPlaySettings& settings,
                                         const Optional<AnimationSlotClipSettings>& clip) noexcept {
    using PlayResult = Result<AnimationCompositionHandle>;
    auto entry = Acquire(owner, asset, clip ? AssetKind::SlotClip : AssetKind::Composition);
    if (!entry) {
        return PlayResult::Failure(entry.Error());
    }

    SharedPtr<const AnimationCompositionData> data;
    if (entry.Value()->loaded) {
        auto made = MakePlayData(*entry.Value(), clip);
        if (!made) {
            return PlayResult::Failure(made.Error());
        }

        data = Move(made.Value());
    }

    const AnimationCompositionHandle handle = AnimationCompositionHandle::Create();
    const bool ready = data && owner.LoadedSkinnedMesh() != nullptr;
    const auto begun = ready ? Start(owner, *entry.Value(), Move(data), handle, settings, false)
                             : Enqueue(handle, asset, settings, clip, Move(data));
    return begun ? PlayResult::Success(handle) : PlayResult::Failure(begun.Error());
}

Result<void> SkeletalMeshAnimationCompositions::Preload(SkeletalMeshComponent& owner,
                                                        AssetId asset) noexcept {
    return PreloadEntry(owner, asset, AssetKind::Composition);
}

Result<void> SkeletalMeshAnimationCompositions::PreloadClip(SkeletalMeshComponent& owner,
                                                            AssetId clip) noexcept {
    return PreloadEntry(owner, clip, AssetKind::SlotClip);
}

Result<void> SkeletalMeshAnimationCompositions::PreloadEntry(SkeletalMeshComponent& owner,
                                                             AssetId asset,
                                                             AssetKind kind) noexcept {
    // 항목은 등록을 해제할 때 놓으므로 등록된 동안만 만든다.
    if (!owner.IsRegistered()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto entry = Acquire(owner, asset, kind);
    return entry ? Result<void>::Success() : Result<void>::Failure(entry.Error());
}

Result<void> SkeletalMeshAnimationCompositions::Start(
    SkeletalMeshComponent& owner, Entry& entry, SharedPtr<const AnimationCompositionData> data,
    AnimationCompositionHandle handle, const AnimationCompositionPlaySettings& settings,
    bool paused) noexcept {
    if (auto bound = EnsureBinding(owner, entry, *data); !bound) {
        return bound;
    }

    if (!skeletal_mesh_animation_compositions::HasBoneProfiles(*owner.LoadedSkinnedMesh(), *data,
                                                               settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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
    source.data = Move(data);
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

    JoinStarted(owner, handle);

    // 기다리는 그래프나 레이어가 있으면 시작하거나 실패하거나 끼울 때 CheckPlayingSlots가 본다.
    const bool isPlacingLayers =
        owner.IsAnimationGraphPlaying() && owner.graphPlayback_->IsPlacingLayers();
    if (!owner.WaitsForAnimationGraph() && !isPlacingLayers) {
        CheckSlots(owner, entry.asset, *source.data);
    }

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
    const AnimationCompositionPlaySettings& settings,
    const Optional<AnimationSlotClipSettings>& clip,
    SharedPtr<const AnimationCompositionData> data) noexcept {
    Waiting waiting(allocator_);
    waiting.handle = handle;
    waiting.asset = asset;
    waiting.clip = clip;
    waiting.data = Move(data);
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
    // 처리기가 목록과 메시를 바꾸거나 컴포넌트를 파괴할 수 있어 하나를 시작할 때마다 다시 본다.
    while (owner.LoadedSkinnedMesh() != nullptr &&
           !skeletal_mesh_animation_compositions::IsBeingDestroyed(owner)) {
        usize index = 0;
        for (; index < waiting_.Size(); ++index) {
            // 취소한 것은 FlushCancelled가 곧 끝낸다.
            if (waiting_[index].data &&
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
    // 기다리는 재생이 있는 항목은 놓지 않으므로 늘 있다.
    Entry& entry = *FindEntry(waiting.asset);
    AnimationCompositionNotStartedReason reason = CancelReason(waiting);
    if (reason == AnimationCompositionNotStartedReason::None) {
        if (waiting.settings.resume) {
            waiting.settings.resume->paused = waiting.paused;
            waiting.settings.resume->linkOverrides = waiting.links.View();
        }

        const auto started =
            Start(owner, entry, waiting.data, waiting.handle, waiting.settings, waiting.paused);
        if (started) {
            return;
        }

        reason = skeletal_mesh_animation_compositions::StartFailureReason(started.Error());
        Log::Error(skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositions,
                   "{Kind} {Asset} could not start on skinned mesh {Mesh} after loading: {Error}",
                   KindName(entry.kind), waiting.asset, owner.GetSkinnedAsset().asset,
                   ErrorCodeName(started.Error()));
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

AnimationCompositionNotStartedReason
SkeletalMeshAnimationCompositions::CancelReason(const Waiting& waiting) const noexcept {
    const AnimationCompositionData& data = *waiting.data;
    if (const auto cancelled = FindGroupCancel(waiting, data.slotGroup);
        cancelled != AnimationCompositionNotStartedReason::None) {
        return cancelled;
    }

    if (waiting.isMotionReplaced && data.hasRootMotion) {
        return AnimationCompositionNotStartedReason::Replaced;
    }

    for (const Waiting& other : waiting_) {
        if (other.handle.id < waiting.handle.id || !other.data ||
            !skeletal_mesh_animation_compositions::StartsActive(other.settings)) {
            continue;
        }

        // 정지한 재생은 시작하지 않으므로 아무것도 대신하지 않는다.
        if (other.cancelled != AnimationCompositionNotStartedReason::None ||
            FindGroupCancel(other, other.data->slotGroup) !=
                AnimationCompositionNotStartedReason::None) {
            continue;
        }

        const bool sameGroup =
            other.settings.stopOthersInGroup && other.data->slotGroup == data.slotGroup;
        const bool bothMove = other.data->hasRootMotion && data.hasRootMotion;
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
    player_.ClearInertialRequests();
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
    player_.ClearInertialRequests();
    DrainNow(owner);
    FlushCancelled(owner);
    ReleaseFollows(owner);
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

    auto blend = ResolveBlendOut(owner, blendOut);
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
    auto blend = ResolveBlendOut(owner, blendOut);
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
        if (!waiting.data) {
            const auto added = waiting.cancels.TryPushBack(
                {slotGroup, AnimationCompositionNotStartedReason::Stopped});
            ROCKS_ASSERT(added.IsOk());
        } else if (waiting.data->slotGroup == slotGroup) {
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
    auto blend = ResolveBlendOut(owner, blendOut);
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
        // 배율과 일시정지는 leader가 정한다(6.12.1절).
        if (FindFollow(handle) != nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // 에셋의 배율을 아직 모르면 시작할 때 곱을 검사한다.
        const float assetRate = waiting->data ? waiting->data->rateScale : 1.0f;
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
        if (FindFollow(handle) != nullptr) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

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
        if (const FollowLink* link = FindFollow(handle)) {
            status.leader = link->leader;
        }

        return status;
    }

    const auto playing = player_.Find(handle);
    if (!playing) {
        return NullOpt;
    }

    static_cast<AnimationCompositionPlayStatus&>(status) = *playing;
    return status;
}

Result<void> SkeletalMeshAnimationCompositions::CollectHandles(
    Array<AnimationCompositionHandle>& out) const noexcept {
    if (auto collected = player_.CollectHandles(out); !collected) {
        return collected;
    }

    for (const Waiting& waiting : waiting_) {
        if (auto added = out.TryPushBack(waiting.handle); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkeletalMeshAnimationCompositions::CopyLinkOverrides(
    AnimationCompositionHandle handle, Array<AnimationCompositionLink>& out) const noexcept {
    return FindWaiting(handle) != nullptr ? Result<void>::Failure(ErrorCode::NotReady)
                                          : player_.CopyLinkOverrides(handle, out);
}

Result<SharedPtr<const AnimationCompositionShared>>
SkeletalMeshAnimationCompositions::Loaded(AssetId asset) const noexcept {
    using LoadedResult = Result<SharedPtr<const AnimationCompositionShared>>;
    const Entry* const entry = asset.IsNull() ? nullptr : FindEntry(asset);
    if (entry == nullptr) {
        return LoadedResult::Failure(ErrorCode::NotFound);
    }

    if (entry->kind != AssetKind::Composition) {
        return LoadedResult::Failure(ErrorCode::TypeMismatch);
    }

    return entry->loaded ? LoadedResult::Success(entry->loaded.composition)
                         : LoadedResult::Failure(ErrorCode::NotReady);
}

AnimationCompositionHandle
SkeletalMeshAnimationCompositions::Active(Name slotGroup) const noexcept {
    return player_.Active(slotGroup);
}

} // namespace rocks
