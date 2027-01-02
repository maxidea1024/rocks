// 묶음의 공간 값이다: 소유자 변환·속도·LWC tile, tile 다시 정하기, 경계(Docs/Design/Plume/
// 08-Simulation/08.19-Pu5eSpaceAndBounds.ko.md). PlumeSystemBatch.cpp에서 나눴다.
#include "PlumeAllocator.h"
#include "PlumeLog.h"

#include <Core/Math/MathUtility.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterScripts.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeLwcTile.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

namespace {

constexpr uint32 SpacePositionComponents = 3;

Vec3d SpaceTileOrigin(const Vec3& tile) noexcept {
    return Vec3d(tile) * static_cast<double>(PlumeLwcTileSize);
}

// tile 차의 가장 큰 성분 절댓값이다(UE (a − b).GetAbsMax() — float).
float SpaceTileDistance(const Vec3& a, const Vec3& b) noexcept {
    const Vec3 difference = a - b;
    const float x = math::Abs(difference.x);
    const float y = math::Abs(difference.y);
    const float z = math::Abs(difference.z);
    const float xy = x >= y ? x : y;
    return xy >= z ? xy : z;
}

// layout의 position 타입 열(float 셋)에 shift를 더한다(행 [begin, end) — UE RebaseDataSet).
void SpaceShiftPositions(ParticleBuffer& buffer, const PlumeDataSetLayout& layout, int32 begin,
                         int32 end, const Vec3& shift) noexcept {
    const float components[SpacePositionComponents] = {shift.x, shift.y, shift.z};
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        if (variable.type != PlumeTypes::Position) {
            continue;
        }

        for (uint32 component = 0; component < SpacePositionComponents; ++component) {
            float* column = buffer.FloatComponent(variable.floatStart + component);
            for (int32 row = begin; row < end; ++row) {
                column[row] += components[component];
            }
        }
    }
}

// 동적 경계 snap은 이 값보다 클 때만 한다(UE fx.Niagara.EmitterBounds.DynamicSnapValue > 1).
constexpr float SpaceSnapThreshold = 1.0f;

// 중심 c·반 크기 e의 상자다(UE FBox(Center − Extent, Center + Extent)).
PlumeBounds SpaceCenteredBounds(const Vec3d& center, const Vec3d& extent) noexcept {
    return PlumeBounds::FromMinMax(center - extent, center + extent);
}

} // namespace

void PlumeSystemBatch::WriteOwnerTransform(PlumeSystemInstance& instance) noexcept {
    Transform relative = instance.transform_;
    relative.translation = instance.transform_.translation - SpaceTileOrigin(instance.lwcTile_);
    instance.relativeTransform_ = relative;
    PlumeSetEngineOwnerTransform(instance.frame_, relative);
    const Vec3& tile = instance.lwcTile_;
    instance.frame_.ownerLwcTile = Vec4(tile.x, tile.y, tile.z, PlumeLwcTileSize);
}

Result<void> PlumeSystemBatch::GatherOwner(PlumeSystemInstance& instance,
                                           float deltaTime) noexcept {
    // 0. 활성화 뒤 첫 모으기는 tile을 정한다(PUD147). 바뀌면 옮기기 루틴이 이전 위치·남은 입자·
    // 이전 사본을 새 tile로 옮긴다(PUD146 6).
    if (instance.tilePending_) {
        instance.tilePending_ = false;
        const Vec3 tile =
            supportLargeWorld_ ? PlumeLwcTileFor(instance.transform_.translation) : Vec3::Zero();
        if (tile != instance.lwcTile_) {
            if (auto shifted = ShiftTile(instance, tile); !shifted) {
                return shifted;
            }
        } else {
            instance.users_.SetLwcTileOrigin(SpaceTileOrigin(tile));
        }
    }

    // 1·4. tile 기준 상대 변환과 그 프레임 값.
    WriteOwnerTransform(instance);
    // 2. 속도(UE TickInstanceParameters_GameThread): dt > 0일 때만 바꾼다.
    const Vec3d location = instance.relativeTransform_.translation;
    if (deltaTime > 0.0f) {
        if (math::Abs(instance.age_) <= PlumeOwnerAgeNearlyZero &&
            !initialOwnerVelocityFromActor_) {
            instance.ownerVelocity_ = Vec3d::Zero();
        } else if (instance.hasPreviousLocation_) {
            // UE TVector::operator/(스칼라)는 역수를 곱한다(나눗셈과 마지막 ulp가 다르다).
            instance.ownerVelocity_ =
                (location - instance.previousLocation_) * (1.0 / static_cast<double>(deltaTime));
        } else {
            instance.ownerVelocity_ = instance.ownerVelocityInput_;
        }
    }

    // 3. 이전 위치 ← 지금 위치(dt와 상관없이).
    instance.previousLocation_ = location;
    instance.hasPreviousLocation_ = true;
    instance.frame_.ownerVelocity = Vec3(instance.ownerVelocity_);
    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::ShiftTile(PlumeSystemInstance& instance,
                                         const Vec3& newTile) noexcept {
    // 읽기 참조가 있는 버퍼는 바꾸지 않는다(UE RebaseDataSet은 제자리 — Rocks 버퍼 계약): 고칠
    // 버퍼를 먼저 모두 쓸 수 있게 해 두므로 실패하면 아무것도 옮기지 않는다.
    const bool shiftRows =
        instance.state_ == PlumeSystemInstanceState::Running && instance.row_ >= 0;
    if (shiftRows) {
        if (auto writable = instanceData_.MakeCurrentWritable(); !writable) {
            return writable;
        }
    }

    for (usize index = 0; index < instance.emitters_.Size(); ++index) {
        // 입자 셋을 만들지 않은 이미터(Disabled)는 옮길 것이 없다.
        ParticleSet& particles = instance.emitters_[index]->particles_;
        if (emitterSettings_[index].localSpace || particles.CurrentData() == nullptr) {
            continue;
        }

        if (auto writable = particles.MakeCurrentWritable(); !writable) {
            return writable;
        }
    }

    // UE UpdateLWCTile: S = (지금 tile − 새 tile) × 크기(double), float 사본 Sf.
    const Vec3d shift = SpaceTileOrigin(instance.lwcTile_ - newTile);
    const Vec3 shiftFloat(shift);
    if (instance.hasPreviousLocation_) {
        instance.previousLocation_ = instance.previousLocation_ + shift;
    }

    if (instance.previousValid_) {
        PlumeRebaseEngineOwnerFrame(instance.previousFrame_, shiftFloat, newTile);
    }

    instance.users_.SetLwcTileOrigin(SpaceTileOrigin(newTile));
    // 보간 생성 이전 uniform 사본의 User·Collection position도 옮긴다(PUD547 — 이미터 공간과
    // 상관없이 uniform은 시뮬레이션 공간 값이다).
    for (const UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
        if (emitter->scripts_ != nullptr && !emitter->previousSpawnUniforms_.IsEmpty()) {
            emitter->scripts_->SpawnPlan().ShiftPreviousPositions(
                Span<uint32>(emitter->previousSpawnUniforms_.Data(),
                             emitter->previousSpawnUniforms_.Size()),
                shiftFloat);
        }
    }

    // 인스턴스 데이터셋 행(Running만 행이 있다 — PUD146 1).
    if (shiftRows) {
        ParticleBuffer* rows = instanceData_.CurrentData();
        if (rows != nullptr && instance.row_ < rows->InstanceCount()) {
            SpaceShiftPositions(*rows, compiled_->instanceLayout, instance.row_, instance.row_ + 1,
                                shiftFloat);
        }
    }

    // 세계 공간 이미터 입자(로컬 공간은 건너뛰고 뒤 이미터를 계속 본다 — PUD146 2).
    for (usize index = 0; index < instance.emitters_.Size(); ++index) {
        if (emitterSettings_[index].localSpace) {
            continue;
        }

        PlumeEmitterInstance& emitter = *instance.emitters_[index];
        ParticleBuffer* particles = emitter.particles_.CurrentData();
        if (particles == nullptr || emitter.NumParticles() == 0) {
            continue;
        }

        SpaceShiftPositions(*particles, compiled_->emitters[index].particleLayout, 0,
                            emitter.NumParticles(), shiftFloat);
    }

    instance.lwcTile_ = newTile;
    return Result<void>::Success();
}

void PlumeSystemBatch::RecacheTiles(const PlumeBatchTickArgs& args) noexcept {
    if (!supportLargeWorld_ || !(args.lwcTileRecache > 0.0f)) {
        return;
    }

    // 재설정은 행을 바꾸므로 판정 패스 뒤에 한다(8.19.3절).
    tileResets_.Clear();
    if (auto reserved = tileResets_.TryReserve(running_.Size()); !reserved) {
        Disable("could not prepare the LWC tile recache", reserved.Error());
        return;
    }

    const float maxTilesBeforeReset = static_cast<float>(args.lwcMaxTilesBeforeReset);
    for (PlumeSystemInstance* instance : running_) {
        if (instance->requested_ != PlumeExecutionState::Active ||
            instance->actual_ != PlumeExecutionState::Active) {
            continue;
        }

        const Vec3 newTile = PlumeLwcTileFor(instance->transform_.translation);
        const float distance = SpaceTileDistance(instance->lwcTile_, newTile);
        if (!(distance >= args.lwcTileRecache)) {
            continue;
        }

        const bool reset = lwcTileUpdateMode_ == PlumeLwcTileUpdateMode::ResetSimulation ||
                           (lwcTileUpdateMode_ == PlumeLwcTileUpdateMode::RebaseOrResetSimulation &&
                            distance >= maxTilesBeforeReset);
        if (reset) {
            (void)tileResets_.TryPushBack(instance); // 위에서 자리를 잡았다
            continue;
        }

        // Rebase: 옮긴 뒤 이번 프레임 소유자 값을 새 tile로 다시 쓴다(속도·이전 위치는 그대로).
        if (auto shifted = ShiftTile(*instance, newTile); !shifted) {
            tileResets_.Clear();
            Disable("could not shift an instance to its new LWC tile", shifted.Error());
            return;
        }

        WriteOwnerTransform(*instance);
    }

    // warmup할 인스턴스다(호스트가 있을 때만 — 호스트 없는 묶음에는 warmup 인스턴스가 없다).
    // 지역 목록이다: solo 묶음의 warmup은 이 묶음을 다시 tick해 tileResets_를 다시 쓴다.
    Array<PlumeSystemInstance*> warmups(detail::PlumeAllocator());
    if (host_ != nullptr) {
        if (auto reserved = warmups.TryReserve(tileResets_.Size()); !reserved) {
            tileResets_.Clear();
            Disable("could not prepare the LWC tile recache", reserved.Error());
            return;
        }
    }

    for (PlumeSystemInstance* instance : tileResets_) {
        if (instance->tickCount_ > 1) {
            Log::Warning(LogPlume, "System {Name} instance required LWC tile recache and was reset",
                         name_.View());
        }

        // UE Reset(ResetAll): pending으로 옮겨 이번 프레임 다시 모은다(새 tile은 그 모으기).
        if (auto resetDone = ResetInstanceCore(*instance, PlumeResetMode::ResetAll); !resetDone) {
            tileResets_.Clear();
            Disable("could not reset an instance for the LWC tile recache", resetDone.Error());
            return;
        }

        if (disabled_) {
            break;
        }

        int32 ticks = 0;
        float deltaTime = 0.0f;
        if (host_ != nullptr && instance->state_ == PlumeSystemInstanceState::PendingSpawn &&
            ResolveWarmup(*instance, ticks, deltaTime)) {
            (void)warmups.TryPushBack(instance); // 위에서 자리를 잡았다
        }
    }

    tileResets_.Clear();
    if (disabled_ || warmups.IsEmpty()) {
        return;
    }

    // warmup(8.20.3절): 판정 패스가 끝난 자리에서 내부 전진한다. 처리기가 지워도 남게 모두
    // 붙잡는다. Running으로 돌아온 인스턴스는 TickFrame이 이어서 모은다. warmup 하나가 실패하면
    // 묶음을 끈다(재설정 실패와 같다 — 옮기기 실패로 solo에 남은 인스턴스는 그 solo에 남는다).
    for (PlumeSystemInstance* instance : warmups) {
        ++instance->pinned_;
    }

    for (PlumeSystemInstance* instance : warmups) {
        int32 ticks = 0;
        float deltaTime = 0.0f;
        if (disabled_ || instance->removed_ || instance->batch_ != this ||
            instance->state_ != PlumeSystemInstanceState::PendingSpawn ||
            !ResolveWarmup(*instance, ticks, deltaTime)) {
            continue;
        }

        if (auto warmed = host_->AdvanceInternal(*instance, ticks, deltaTime, nullptr, true);
            !warmed) {
            Disable("could not warm up an instance after the LWC tile recache", warmed.Error());
        }
    }

    // 붙잡기를 푼다. 다른 묶음(옮기기 실패로 남은 solo)에서 지운 인스턴스는 그 묶음이 없앤다.
    for (PlumeSystemInstance* instance : warmups) {
        --instance->pinned_;
        if (instance->removed_ && instance->batch_ != this) {
            instance->batch_->DestroyRemovedInstances();
        }
    }

    DestroyRemovedInstances();
}

PlumeBounds PlumeSystemBatch::InitialBounds() const noexcept {
    if (systemFixedBounds_.valid) {
        return systemFixedBounds_;
    }

    // UE InitEmitters: 유효한 원점 상자에서 켜진 Fixed 모드 이미터 고정 경계를 합친다.
    PlumeBounds bounds = PlumeBounds::FromMinMax(Vec3d::Zero(), Vec3d::Zero());
    const Vec3d fallback(PlumeDefaultEmitterFixedExtent, PlumeDefaultEmitterFixedExtent,
                         PlumeDefaultEmitterFixedExtent);
    for (usize index = 0; index < emitterSettings_.Size(); ++index) {
        const PlumeEmitterSimSettings& settings = emitterSettings_[index];
        if (!compiled_->emitters[index].enabled || settings.boundsMode != PlumeBoundsMode::Fixed) {
            continue;
        }

        bounds.Merge(settings.fixedBounds.valid ? settings.fixedBounds
                                                : PlumeBounds::FromMinMax(-fallback, fallback));
    }

    return bounds;
}

void PlumeSystemBatch::UpdateSystemBounds(PlumeSystemInstance& instance,
                                          const PlumeBatchTickArgs& args) noexcept {
    if (instance.systemFixedBounds_.valid) {
        instance.localBounds_ = instance.systemFixedBounds_;
        return;
    }

    if (systemFixedBounds_.valid) {
        instance.localBounds_ = systemFixedBounds_;
        return;
    }

    PlumeBounds dynamicBounds;
    PlumeBounds fixedBounds;
    for (const UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
        if (emitter->BoundsDynamic()) {
            dynamicBounds.Merge(emitter->Bounds());
        } else {
            fixedBounds.Merge(emitter->Bounds());
        }
    }

    PlumeBounds local;
    if (dynamicBounds.valid) {
        const Vec3d center = dynamicBounds.Center();
        Vec3d extent = dynamicBounds.Extent();
        if (args.boundsDynamicSnap > SpaceSnapThreshold) {
            const double snap = static_cast<double>(args.boundsDynamicSnap);
            extent = Vec3d(math::Ceil(extent.x / snap) * snap, math::Ceil(extent.y / snap) * snap,
                           math::Ceil(extent.z / snap) * snap);
        }

        extent = extent * static_cast<double>(args.boundsDynamicExpand);
        local.Merge(SpaceCenteredBounds(center, extent));
    }

    if (fixedBounds.valid) {
        const Vec3d extent = fixedBounds.Extent() * static_cast<double>(args.boundsFixedExpand);
        local.Merge(SpaceCenteredBounds(fixedBounds.Center(), extent));
    }

    if (!local.valid) {
        const Vec3d extent(PlumeDefaultSystemBoundsExtent, PlumeDefaultSystemBoundsExtent,
                           PlumeDefaultSystemBoundsExtent);
        local = PlumeBounds::FromMinMax(-extent, extent);
    }

    instance.localBounds_ = local;
}

} // namespace rocks
