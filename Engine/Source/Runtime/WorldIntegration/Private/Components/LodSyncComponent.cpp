#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/LodSyncComponent.generated.h>
#include <WorldIntegration/Components/LodSyncComponent.h>
#include <WorldIntegration/Components/LodSyncMapping.generated.h>
#include <WorldIntegration/Components/LodSyncOption.generated.h>
#include <WorldIntegration/Components/LodSyncTarget.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "../RenderLodSettings.h"

// LOD 맞추기 컴포넌트다(Docs/Design/EngineRuntime 38.12절 — UE ULODSyncComponent,
// Engine/Private/Components/LODSyncComponent.cpp). 선택 순서·streaming 되풀이는 UE 그대로다.
namespace rocks {

namespace {

constexpr LogCategory LogLodSync{"WorldIntegration.LodSync"};

// UE UpdateLOD HighestPriLOD 초기값이다(유효한 설정이 없으면 쓰이지 않는다).
constexpr int32 UnsetSyncLod = 0xff;

// Drive 대상에서 한 번에 읽는 LOD 값이다.
struct DriveLodState {
    int32 desired = -1;
    int32 best = -1;
};

// 진단 한 줄에 쓰는 대상 LOD 값이다.
struct DebugLodState {
    int32 streamed = -1;
    int32 rendered = -1;
    int32 desired = -1;
    int32 best = -1;
};

// UE FMath::Clamp(X, Min, Max) — Min > Max여도 같은 식이다.
int32 UeClamp(int32 value, int32 minimum, int32 maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

Result<void> LodSyncInvalid() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

LodSyncComponent::LodSyncComponent(Allocator& allocator) noexcept
    : Component(allocator), componentsToSync_(allocator), customLodMapping_(allocator),
      subComponents_(allocator), subMappings_(allocator), driveComponents_(allocator),
      driveMappings_(allocator), mappingComponents_(allocator), inverseLods_(allocator),
      inverseStart_(allocator), subLods_(allocator) {
    // UE 생성자(:15–20): PrePhysics Tick.
    PrimaryTick().tick = true;
    PrimaryTick().phase = TickPhase::PrePhysics;
}

// --- 설정 ---

Result<void> LodSyncComponent::SetNumLods(int32 count) noexcept {
    if (count < LodCountFromDrivers) {
        return LodSyncInvalid();
    }

    ChangeFieldNow(EditEffect::Rebuild, &LodSyncComponent::AssignNumLods, count);
    return RefreshSyncComponents();
}

Result<void> LodSyncComponent::SetForcedLod(int32 lod) noexcept {
    if (lod < AutomaticLod) {
        return LodSyncInvalid();
    }

    return AssignForcedLod(lod);
}

Result<void> LodSyncComponent::SetMinLod(int32 lod) noexcept {
    if (lod < 0) {
        return LodSyncInvalid();
    }

    return AssignMinLod(lod);
}

Result<void> LodSyncComponent::SetComponentsToSync(Span<const LodSyncTarget> targets) noexcept {
    Array<LodSyncTarget> copy(componentsToSync_.GetAllocator());
    if (auto reserved = copy.TryReserve(targets.Size()); !reserved) {
        return reserved;
    }

    for (const LodSyncTarget& target : targets) {
        LodSyncTarget value(componentsToSync_.GetAllocator());
        if (auto copied = value.TryCopyFrom(target); !copied) {
            return copied;
        }

        (void)copy.TryPushBack(Move(value));
    }

    const bool held = HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignComponentsToSync(copy);
    if (!held) {
        ReleaseEditEffect(EditEffect::Rebuild);
    }

    auto refreshed = RefreshSyncComponents();
    if (!assigned) {
        return assigned;
    }

    return refreshed;
}

Result<void> LodSyncComponent::SetCustomLodMapping(Span<const LodSyncMapping> mappings) noexcept {
    for (const LodSyncMapping& mapping : mappings) {
        for (int32 lod : mapping.mapping) {
            if (lod < 0) {
                return LodSyncInvalid();
            }
        }
    }

    Array<LodSyncMapping> copy(customLodMapping_.GetAllocator());
    if (auto reserved = copy.TryReserve(mappings.Size()); !reserved) {
        return reserved;
    }

    for (const LodSyncMapping& mapping : mappings) {
        LodSyncMapping value(customLodMapping_.GetAllocator());
        if (auto copied = value.TryCopyFrom(mapping); !copied) {
            return copied;
        }

        (void)copy.TryPushBack(Move(value));
    }

    const bool held = HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignCustomLodMapping(copy);
    if (!held) {
        ReleaseEditEffect(EditEffect::Rebuild);
    }

    auto refreshed = RefreshSyncComponents();
    if (!assigned) {
        return assigned;
    }

    return refreshed;
}

// --- 등록(UE OnRegister·OnUnregister·InitializeSyncComponents :22–151) ---

Result<void> LodSyncComponent::OnRegister() noexcept {
    if (auto registered = Component::OnRegister(); !registered) {
        return registered;
    }

    // 할당 실패는 맞추지 않을 뿐 등록은 이어간다(UE 등록은 실패하지 않는다 — 원인은 Error).
    if (auto initialized = InitializeSyncComponents(); !initialized) {
        Log::Error(LogLodSync,
                   "LOD sync could not initialize its components; nothing is synced: "
                   "{Error}",
                   ErrorCodeName(initialized.Error()));
    }

    return Result<void>::Success();
}

void LodSyncComponent::OnUnregister() noexcept {
    UninitializeSyncComponents();
    Component::OnUnregister();
}

Result<void> LodSyncComponent::RefreshSyncComponents() noexcept {
    if (!IsRegistered()) {
        return Result<void>::Success();
    }

    UninitializeSyncComponents();
    return InitializeSyncComponents();
}

Result<void> LodSyncComponent::InitializeSyncComponents() noexcept {
    subComponents_.Clear();
    subMappings_.Clear();
    driveComponents_.Clear();
    driveMappings_.Clear();
    currentNumLods_ = numLods_;

    World& world = GetWorld();
    const ObjectHandle owner = GetOwner();
    const usize targetCount = componentsToSync_.Size();
    mappingComponents_.Clear();
    // 아래 TryPushBack이 실패하지 않게 미리 잡는다(간선을 건 대상이 목록에서 빠지지 않게).
    if (!subComponents_.TryReserve(targetCount) || !subMappings_.TryReserve(targetCount) ||
        !driveComponents_.TryReserve(targetCount) || !driveMappings_.TryReserve(targetCount) ||
        !subLods_.TryResize(targetCount) ||
        !mappingComponents_.TryResize(customLodMapping_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 대응 대상을 찾는다(UE는 FName 키 — 같은 대상이 둘이면 앞 것).
    for (usize index = 0; index < customLodMapping_.Size(); ++index) {
        const LodSyncMapping& mapping = customLodMapping_[index];
        auto found = world.Objects().FindChild(world.Access(), owner, mapping.component.View());
        if (!found) {
            Log::Warning(LogLodSync,
                         "LOD sync mapping for {Component} names no component in the owner: "
                         "{Error}",
                         mapping.component.View(), ErrorCodeName(found.Error()));
            continue;
        }

        // 저장 값은 setter 검증을 지나지 않는다(로드한 음수 대응은 쓰지 않는다).
        bool negative = false;
        for (int32 lod : mapping.mapping) {
            negative = negative || lod < 0;
        }

        if (negative) {
            Log::Warning(LogLodSync,
                         "LOD sync mapping for {Component} has a negative LOD and is ignored",
                         mapping.component.View());
            continue;
        }

        mappingComponents_[index] = found.Value();
        if (FindMapping(found.Value()) != static_cast<int32>(index)) {
            Log::Warning(LogLodSync,
                         "LOD sync mapping for {Component} is listed more than once; the first one "
                         "is used",
                         mapping.component.View());
        }
    }

    for (const LodSyncTarget& target : componentsToSync_) {
        if (target.option == LodSyncOption::Disabled) {
            continue;
        }

        auto found = world.Objects().FindChild(world.Access(), owner, target.component.View());
        if (!found) {
            // UE는 조용히 건너뛴다 — Rocks는 원인을 남긴다.
            Log::Warning(LogLodSync,
                         "LOD sync target {Component} was not found in the owner: {Error}",
                         target.component.View(), ErrorCodeName(found.Error()));
            continue;
        }

        const ObjectHandle component = found.Value();
        auto lodCount = world.With<SkinnedMeshComponent>(
            component, [](SkinnedMeshComponent& mesh) noexcept { return mesh.NumSyncLods(); });
        if (!lodCount) {
            Log::Warning(LogLodSync,
                         "LOD sync target {Component} is not a skinned mesh component and is "
                         "skipped",
                         target.component.View());
            continue;
        }

        // 대상이 이 컴포넌트 뒤에 Tick한다(UE AddPrerequisite — 자동 출처).
        if (auto linked = world.AddTickPrerequisite(TickPoint{component}, TickPoint{Handle()},
                                                    TickEdgeSource::Framework);
            !linked) {
            Log::Warning(LogLodSync,
                         "LOD sync target {Component} tick could not follow it: {Error}",
                         target.component.View(), ErrorCodeName(linked.Error()));
        }

        const int32 mapping = FindMapping(component);
        (void)subComponents_.TryPushBack(component);
        (void)subMappings_.TryPushBack(mapping);
        if (target.option == LodSyncOption::Drive) {
            (void)driveComponents_.TryPushBack(component);
            (void)driveMappings_.TryPushBack(mapping);
        }
    }

    if (auto rebuilt = RebuildInverseMappings(); !rebuilt) {
        // 대응 없이 쓰지 않게 대응 대상도 비운다(대상 LOD는 묶음 LOD 그대로).
        for (ObjectHandle& component : mappingComponents_) {
            component = ObjectHandle{};
        }

        for (int32& mapping : subMappings_) {
            mapping = -1;
        }

        for (int32& mapping : driveMappings_) {
            mapping = -1;
        }

        return rebuilt;
    }

    // 등록 직후 LOD를 한 번 정한다(UE — 초기화가 새 LOD로 일어나게). LOD 수도 여기서 센다.
    UpdateLod();
    return Result<void>::Success();
}

void LodSyncComponent::UninitializeSyncComponents() noexcept {
    World& world = GetWorld();
    const WorldState state = world.State();
    // World 철거 중에는 간선도 함께 사라진다.
    if (state != WorldState::TearingDown && state != WorldState::Destroyed) {
        for (const ObjectHandle component : subComponents_) {
            auto removed = world.RemoveTickPrerequisite(TickPoint{component}, TickPoint{Handle()},
                                                        TickEdgeSource::Framework);
            // 같은 대상이 두 번 있으면 두 번째는 NotFound, 파괴된 대상은 StaleHandle이다.
            if (!removed && removed.Error() != ErrorCode::NotFound &&
                removed.Error() != ErrorCode::StaleHandle) {
                Log::Warning(LogLodSync, "LOD sync could not release a target tick: {Error}",
                             ErrorCodeName(removed.Error()));
            }
        }
    }

    subComponents_.Clear();
    subMappings_.Clear();
    driveComponents_.Clear();
    driveMappings_.Clear();
}

Result<void> LodSyncComponent::RebuildInverseMappings() noexcept {
    inverseLods_.Clear();
    inverseStart_.Clear();
    if (auto reserved = inverseStart_.TryReserve(customLodMapping_.Size() + 1); !reserved) {
        return reserved;
    }

    (void)inverseStart_.TryPushBack(0);
    for (const LodSyncMapping& mapping : customLodMapping_) {
        // UE :117–145: 값 → 마지막 번호(같은 값이면 뒤 — 낮은 품질), 빈 칸은 앞 값으로 채운다.
        // 음수 대응(로드한 값)은 등록이 쓰지 않으므로 세지 않는다.
        int32 maxLod = 0;
        for (int32 lod : mapping.mapping) {
            maxLod = lod > maxLod ? lod : maxLod;
        }

        int32 lastLod = 0;
        for (int32 lod = 0; lod <= maxLod; ++lod) {
            for (usize index = mapping.mapping.Size(); index > 0; --index) {
                if (mapping.mapping[index - 1] == lod) {
                    lastLod = static_cast<int32>(index - 1);
                    break;
                }
            }

            if (auto pushed = inverseLods_.TryPushBack(lastLod); !pushed) {
                inverseLods_.Clear();
                inverseStart_.Clear();
                return pushed;
            }
        }

        (void)inverseStart_.TryPushBack(static_cast<uint32>(inverseLods_.Size()));
    }

    return Result<void>::Success();
}

int32 LodSyncComponent::FindMapping(ObjectHandle component) const noexcept {
    for (usize index = 0; index < mappingComponents_.Size(); ++index) {
        if (!mappingComponents_[index].IsNull() && mappingComponents_[index] == component) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// UE GetCustomMappingLOD(:342–351): 범위 밖이면 그대로.
int32 LodSyncComponent::CustomMappingLod(int32 mapping, int32 lod) const noexcept {
    // 대응은 실행 중에 편집한 뒤 대상을 다시 찾기 전까지 짧을 수 있다.
    if (mapping < 0 || lod < 0 || static_cast<usize>(mapping) >= customLodMapping_.Size()) {
        return lod;
    }

    const Array<int32>& values = customLodMapping_[static_cast<usize>(mapping)].mapping;
    return static_cast<usize>(lod) < values.Size() ? values[static_cast<usize>(lod)] : lod;
}

// UE GetSyncMappingLOD(:353–362): 역 대응, 범위 밖이면 그대로.
int32 LodSyncComponent::SyncMappingLod(int32 mapping, int32 lod) const noexcept {
    if (mapping < 0 || lod < 0 || static_cast<usize>(mapping) + 1 >= inverseStart_.Size()) {
        return lod;
    }

    const uint32 start = inverseStart_[static_cast<usize>(mapping)];
    const uint32 end = inverseStart_[static_cast<usize>(mapping) + 1];
    return static_cast<uint32>(lod) < end - start ? inverseLods_[start + static_cast<uint32>(lod)]
                                                  : lod;
}

// --- 갱신(UE UpdateLOD :184–330·TickComponent) ---

void LodSyncComponent::OnTick(const TickContext&) noexcept {
    UpdateLod();
}

void LodSyncComponent::UpdateLod() noexcept {
    // 등록 중(OnRegister 안 — 아직 IsRegistered 전)에도 돈다.
    if (driveComponents_.IsEmpty()) {
        return;
    }

    World& world = GetWorld();
    // numLods −1이면 Drive 대상 LOD 수 최대다(UE는 등록 때 한 번 — Rocks는 메시 사본이 비동기로
    // 붙고 바뀌므로 매번 센다).
    if (numLods_ == LodCountFromDrivers) {
        currentNumLods_ = LodCountFromDrivers;
        for (const ObjectHandle component : driveComponents_) {
            auto count = world.With<SkinnedMeshComponent>(
                component, [](SkinnedMeshComponent& mesh) noexcept { return mesh.NumSyncLods(); });
            if (count && count.Value() > currentNumLods_) {
                currentNumLods_ = count.Value();
            }
        }
    }

    int32 highestPriorityLod = UnsetSyncLod;
    bool haveValidSetting = false;
    const int32 forcedByCvar = render_lod_settings::ForceLodVar.Get();
    if (forcedByCvar >= 0) {
        highestPriorityLod = forcedByCvar;
        haveValidSetting = true;
    } else if (forcedLod_ >= 0 && forcedLod_ < currentNumLods_) {
        highestPriorityLod = forcedLod_;
        haveValidSetting = true;
    } else {
        // 뒤가 우선순위 높다. 최근 렌더 여부(UE WasRecentlyRendered — 보이면 확정)는 렌더
        // 입력(RS12) 전이라 모두 안 보임이다: 뒤에서 첫 유효 값이 정한다.
        for (usize index = driveComponents_.Size(); index > 0; --index) {
            auto state = world.With<SkinnedMeshComponent>(
                driveComponents_[index - 1], [](SkinnedMeshComponent& mesh) noexcept {
                    return DriveLodState{mesh.DesiredSyncLod(), mesh.BestAvailableSyncLod()};
                });
            if (!state || state.Value().desired < 0 || state.Value().best < 0) {
                continue;
            }

            const int32 desiredLod =
                SyncMappingLod(driveMappings_[index - 1], state.Value().desired);
            if (!haveValidSetting) {
                highestPriorityLod = desiredLod;
                haveValidSetting = true;
            }
        }
    }

    if (!haveValidSetting) {
        return;
    }

    highestPriorityLod = UeClamp(highestPriorityLod, minLod_, currentNumLods_ - 1);
    bool firstIteration = true;
    while (highestPriorityLod < currentNumLods_) {
        // 모든 대상에 대응 LOD가 있어야 이 값을 쓴다. 첫 회는 가장 원하는 LOD를 모두에게
        // streaming 요청한다.
        bool allLodsAvailable = true;
        for (usize index = 0; index < subComponents_.Size(); ++index) {
            const int32 newLod = CustomMappingLod(subMappings_[index], highestPriorityLod);
            auto available = world.With<SkinnedMeshComponent>(
                subComponents_[index], [&](SkinnedMeshComponent& mesh) noexcept {
                    if (firstIteration) {
                        mesh.SetSyncStreamedLod(newLod);
                    }

                    // BestAvailableSyncLod −1이면 늘 참이다(UE — 다른 대상 설정을 막지 않는다).
                    return newLod >= mesh.BestAvailableSyncLod();
                });
            if (!available) {
                continue;
            }

            if (!available.Value()) {
                allLodsAvailable = false;
                if (!firstIteration) {
                    break;
                }
            }

            subLods_[index] = newLod;
        }

        firstIteration = false;
        if (!allLodsAvailable) {
            ++highestPriorityLod;
            continue;
        }

        for (usize index = 0; index < subComponents_.Size(); ++index) {
            const int32 lod = subLods_[index];
            (void)world.With<SkinnedMeshComponent>(
                subComponents_[index],
                [lod](SkinnedMeshComponent& mesh) noexcept { mesh.SetSyncLod(lod); });
        }

        break;
    }
}

// --- 진단(UE GetLODSyncDebugText :364–392) ---

Result<String> LodSyncComponent::LodSyncDebugText() const noexcept {
    Allocator& allocator = componentsToSync_.GetAllocator();
    StringBuilder<256> text(allocator);
    String name(allocator);
    World& world = GetWorld();
    for (const ObjectHandle component : subComponents_) {
        auto state =
            world.With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent& mesh) noexcept {
                return DebugLodState{mesh.SyncStreamedLod(), mesh.ForceRenderedSyncLod(),
                                     mesh.DesiredSyncLod(), mesh.BestAvailableSyncLod()};
            });
        if (!state) {
            continue;
        }

        // GetName은 뒤에 붙인다.
        name.Clear();
        if (auto named = world.Objects().GetName(world.Access(), component, name); !named) {
            return Result<String>::Failure(named.Error());
        }

        const DebugLodState& lods = state.Value();
        Result<void> appended = Result<void>::Success();
        if (lods.streamed >= 0 && lods.streamed < lods.best) {
            // 더 좋은 LOD streaming을 기다린다.
            appended = text.TryAppendFormat("{} : {} ({}, {})\n", name.View(), lods.rendered,
                                            lods.desired, lods.streamed);
        } else if (lods.desired >= 0) {
            appended =
                text.TryAppendFormat("{} : {} ({})\n", name.View(), lods.rendered, lods.desired);
        } else {
            appended = text.TryAppendFormat("{} : {}\n", name.View(), lods.rendered);
        }

        if (!appended) {
            return Result<String>::Failure(appended.Error());
        }
    }

    return text.TryToString(allocator);
}

void LodSyncComponent::OnSyncFieldAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void LodSyncComponent::ApplyEditEffects(uint16 effects) noexcept {
    Component::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) == 0) {
        return;
    }

    if (auto refreshed = RefreshSyncComponents(); !refreshed) {
        Log::Warning(LogLodSync, "LOD sync #{Slot} could not find its edited targets ({Error})",
                     Handle().slot, ErrorCodeName(refreshed.Error()));
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> LodSyncComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<LodSyncComponent>;
    if (field == Type::NotifyId<&LodSyncComponent::numLods_>()) {
        return AssignNumLods(math::Max(numLods_, LodCountFromDrivers));
    }

    if (field == Type::NotifyId<&LodSyncComponent::forcedLod_>()) {
        return AssignForcedLod(math::Max(forcedLod_, AutomaticLod));
    }

    if (field == Type::NotifyId<&LodSyncComponent::minLod_>()) {
        return AssignMinLod(math::Max(minLod_, 0));
    }

    if (field == Type::NotifyId<&LodSyncComponent::customLodMapping_>()) {
        return ClampCustomLods();
    }

    return Component::SettleEditedField(field);
}

Result<void> LodSyncComponent::ClampCustomLods() noexcept {
    bool negative = false;
    for (const LodSyncMapping& mapping : customLodMapping_) {
        for (const int32 lod : mapping.mapping) {
            negative = negative || lod < 0;
        }
    }

    if (!negative) {
        return Result<void>::Success();
    }

    Array<LodSyncMapping> clamped(customLodMapping_.GetAllocator());
    for (const LodSyncMapping& mapping : customLodMapping_) {
        LodSyncMapping value(customLodMapping_.GetAllocator());
        if (auto copied = value.TryCopyFrom(mapping); !copied) {
            return copied;
        }

        for (int32& lod : value.mapping) {
            lod = math::Max(lod, 0);
        }

        if (auto pushed = clamped.TryPushBack(Move(value)); !pushed) {
            return pushed;
        }
    }

    return AssignCustomLodMapping(clamped);
}
#endif

} // namespace rocks
