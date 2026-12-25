#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Component.h>
#include <WorldIntegration/Components/LodSyncMapping.h>
#include <WorldIntegration/Components/LodSyncTarget.h>

namespace rocks {

// 한 Actor의 여러 skinned 메시 LOD를 하나로 맞추는 컴포넌트다(UE ULODSyncComponent —
// Docs/Design/EngineRuntime 38.12절). 몸·머리·옷처럼 따로 LOD를 고르면 이음매가 어긋나는 메시를
// 같은 LOD로 그린다.
//
// - 대상: componentsToSync의 이름은 같은 Actor 안 컴포넌트 객체 이름이다. SkinnedMeshComponent만
//   맞춘다(UE ILODSyncInterface). Drive 대상이 원하는 LOD가 묶음 LOD를 정하고(뒤가 우선), Drive·
//   Passive 대상 모두 그 LOD로 그린다.
// - 등록 때 대상을 찾아 Tick 선행을 건다(대상이 이 컴포넌트 뒤에 Tick). 대상·대응을 바꾸는 setter는
//   등록 중이면 바로 다시 찾는다.
// - Tick: PrePhysics에서 UpdateLod.
//
// 사용 예:
//   auto sync = world.AddComponent<LodSyncComponent>(character);
//   world.With<LodSyncComponent>(sync.Value(), [&](LodSyncComponent& value) noexcept {
//       LodSyncTarget body(allocator);
//       (void)body.component.TryAssign("SkeletalMeshComponent_0");
//       (void)value.SetComponentsToSync(Span<const LodSyncTarget>(&body, 1));
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "LOD Sync", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API LodSyncComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    // numLods 값: Drive 대상의 LOD 수 최대를 쓴다(UE NumLODs −1).
    static constexpr int32 LodCountFromDrivers = -1;
    // forcedLod 값: 자동 선택(UE ForcedLOD −1).
    static constexpr int32 AutomaticLod = -1;

    explicit LodSyncComponent(Allocator& allocator) noexcept;

    // --- 설정(38.12절) ---

    int32 NumLods() const noexcept {
        return numLods_;
    }

    // LOD 개수다(LodCountFromDrivers면 Drive 대상 최대). 등록 중이면 다시 찾는다. 오류: −1 미만
    // InvalidArgument(그대로), 다시 찾기 할당 실패.
    Result<void> SetNumLods(int32 count) noexcept;

    int32 ForcedLod() const noexcept {
        return forcedLod_;
    }

    // 묶음 LOD를 고정한다(AutomaticLod면 자동, 지금 LOD 수 이상도 자동). 오류: −1 미만
    // InvalidArgument.
    Result<void> SetForcedLod(int32 lod) noexcept;

    int32 MinLod() const noexcept {
        return minLod_;
    }

    // 자동으로 고르는 가장 좋은 LOD다. 오류: 음수 InvalidArgument.
    Result<void> SetMinLod(int32 lod) noexcept;

    Span<const LodSyncTarget> ComponentsToSync() const noexcept {
        return componentsToSync_.View();
    }

    // 대상 목록을 바꾼다(깊은 복사 — 뒤가 우선순위 높음). 등록 중이면 바로 다시 찾는다. 오류: 복사
    // 할당 실패(그대로), 다시 찾기 할당 실패(값은 바뀐 채 맞추지 않는다).
    Result<void> SetComponentsToSync(Span<const LodSyncTarget> targets) noexcept;

    Span<const LodSyncMapping> CustomLodMapping() const noexcept {
        return customLodMapping_.View();
    }

    // 컴포넌트별 LOD 대응을 바꾼다(같은 컴포넌트가 둘이면 앞 것 — 등록 때 Warning). 등록 중이면
    // 바로 다시 찾는다. 오류: 대응 값 음수 InvalidArgument, 할당 실패(그대로).
    Result<void> SetCustomLodMapping(Span<const LodSyncMapping> mappings) noexcept;

    // --- 동작(UE RefreshSyncComponents·UpdateLOD) ---

    // 대상을 다시 찾는다(해제 + 등록 — 등록 중일 때만). 오류: 할당 실패(그 뒤 맞추지 않는다).
    Result<void> RefreshSyncComponents() noexcept;

    // 묶음 LOD를 골라 대상에 준다(Tick이 부른다 — 38.12절 순서).
    void UpdateLod() noexcept;

    // 지금 LOD 수다(numLods, −1이면 UpdateLod 때 센 Drive 대상 최대).
    int32 CurrentNumLods() const noexcept {
        return currentNumLods_;
    }

    // 찾은 대상(Drive·Passive — 목록 순서)과 Drive 대상이다.
    Span<const ObjectHandle> SyncedComponents() const noexcept {
        return subComponents_.View();
    }

    Span<const ObjectHandle> DriveComponents() const noexcept {
        return driveComponents_.View();
    }

    // 대상마다 "이름 : 렌더 LOD (원하는 LOD, streaming 요청)" 한 줄이다(UE GetLODSyncDebugText —
    // 원하는 값이 없으면 괄호 없음, streaming 대기가 아니면 요청 생략). 오류: 할당 실패.
    Result<String> LodSyncDebugText() const noexcept;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void OnTick(const TickContext& context) noexcept override;

    // 편집한 값으로 대상을 다시 찾는다.
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 대상 필드의 Apply다. 다시 찾기는 다른 컴포넌트를 부르므로 미룬다.
    void OnSyncFieldAssigned() noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 편집한 대응의 음수 LOD를 0으로 올린다.
    Result<void> ClampCustomLods() noexcept;
#endif
    // UE InitializeSyncComponents·UninitializeSyncComponents.
    Result<void> InitializeSyncComponents() noexcept;
    void UninitializeSyncComponents() noexcept;
    // 역 대응을 다시 만든다(UE InverseMapping — 대응마다 inverseStart_ 구간).
    Result<void> RebuildInverseMappings() noexcept;
    // 그 컴포넌트의 대응 번호다(없으면 −1).
    int32 FindMapping(ObjectHandle component) const noexcept;
    // UE GetCustomMappingLOD·GetSyncMappingLOD.
    int32 CustomMappingLod(int32 mapping, int32 lod) const noexcept;
    int32 SyncMappingLod(int32 mapping, int32 lod) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnSyncFieldAssigned", Name = "numLods", Edit,
                   Category = "LOD", Min = -1)
    int32 numLods_ = LodCountFromDrivers;
    ROCKS_SETTER(AssignNumLods, numLods_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "forcedLod", Edit, Category = "LOD", Min = -1)
    int32 forcedLod_ = AutomaticLod;
    ROCKS_SETTER(AssignForcedLod, forcedLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "minLod", Edit, Category = "LOD", Min = 0)
    int32 minLod_ = 0;
    ROCKS_SETTER(AssignMinLod, minLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnSyncFieldAssigned", Name = "componentsToSync", Edit,
                   Category = "LOD")
    Array<LodSyncTarget> componentsToSync_;
    ROCKS_SETTER(AssignComponentsToSync, componentsToSync_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnSyncFieldAssigned", Name = "customLodMapping", Edit,
                   Category = "LOD")
    Array<LodSyncMapping> customLodMapping_;
    ROCKS_SETTER(AssignCustomLodMapping, customLodMapping_)

    // 등록 상태(저장하지 않는다): 찾은 대상·그 대응 번호, Drive 대상·대응 번호, LOD 수, 역
    // 대응(대응 번호마다 [inverseStart_[i], inverseStart_[i + 1]) 구간), 대상별 LOD 작업 칸.
    ROCKS_NATIVE() Array<ObjectHandle> subComponents_;
    ROCKS_NATIVE() Array<int32> subMappings_;
    ROCKS_NATIVE() Array<ObjectHandle> driveComponents_;
    ROCKS_NATIVE() Array<int32> driveMappings_;
    ROCKS_NATIVE() Array<ObjectHandle> mappingComponents_;
    ROCKS_NATIVE() Array<int32> inverseLods_;
    ROCKS_NATIVE() Array<uint32> inverseStart_;
    ROCKS_NATIVE() Array<int32> subLods_;
    ROCKS_NATIVE() int32 currentNumLods_ = LodCountFromDrivers;
};

} // namespace rocks
