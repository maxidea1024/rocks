#include <EnginePlume/EffectComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/World.h>
#include <World/WorldTypes.h>

#include "EnginePlumeLog.h"
#include "PlumeOwnerVelocity.h"

// EffectComponent의 실효 phase 다시 계산·solo·시간·경계 API다(Docs/Design/Plume/08-Simulation/
// 08.23-Pu5h3cPhaseSoloTime.ko.md — UE UNiagaraComponent의 같은 이름 함수, solo TickComponent).
namespace rocks {

namespace {

// solo 보조 tick priority다(같은 phase의 subsystem 항목 priority 0보다 먼저 — PUD188).
constexpr int32 EffectSoloTickPriority = -1;
// 전진의 작은 dt 기준이다(UE SMALL_NUMBER — PUD186).
constexpr float EffectAdvanceMinDelta = 1.0e-8f;
// 시간 배율 1과 비교하는 허용 오차다(UE IsNearlyEqual 기본 SMALL_NUMBER).
constexpr float EffectDilationTolerance = math::SmallNumber<float>;

// 경계 상자가 넣을 수 있는 값인가(유한, 축마다 min ≤ max — PlumeBounds::IsWellFormed).
bool IsUsableFixedBox(const Box<double>& box) noexcept {
    return PlumeBounds::FromMinMax(box.min, box.max).IsWellFormed();
}

PlumeBounds FixedBoxBounds(const Box<double>& box) noexcept {
    return PlumeBounds::FromMinMax(box.min, box.max);
}

} // namespace

Result<void> EffectComponent::SetTickBehavior(EffectTickBehavior behavior) noexcept {
    return AssignTickBehavior(behavior);
}

Result<void> EffectComponent::SetForceSolo(bool solo) noexcept {
    return AssignForceSolo(solo);
}

Result<void> EffectComponent::SetCustomTimeDilation(float dilation) noexcept {
    if (!math::IsFinite(dilation) || dilation < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 거의 같은 값은 아무것도 하지 않는다(UE NC 4846).
    if (math::IsNearlyEqual(dilation, customTimeDilation_, EffectDilationTolerance)) {
        return Result<void>::Success();
    }

    return AssignCustomTimeDilation(dilation);
}

bool EffectComponent::RequiresSolo() const noexcept {
    if (forceSolo_ || !math::IsNearlyEqual(customTimeDilation_, 1.0f, EffectDilationTolerance)) {
        return true;
    }

    return data_ && data_->settings.fixedTick.HasValue() &&
           data_->settings.fixedTick.Value() > 0.0f;
}

Result<void> EffectComponent::AdvanceSimulation(int32 ticks, float deltaTime) noexcept {
    // 값 검사를 먼저 한다(인스턴스 유무와 관계없이 — 8.23절).
    if (!math::IsFinite(deltaTime)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PlumeWorldSubsystem* subsystem = Subsystem();
    if (subsystem == nullptr || CurrentInstance() == nullptr ||
        deltaTime <= EffectAdvanceMinDelta) {
        return Result<void>::Success();
    }

    return subsystem->AdvanceEffect(effect_, ticks, deltaTime);
}

Result<void> EffectComponent::AdvanceSimulationByTime(float seconds, float deltaTime) noexcept {
    if (!math::IsFinite(seconds) || !math::IsFinite(deltaTime)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PlumeWorldSubsystem* subsystem = Subsystem();
    if (subsystem == nullptr || CurrentInstance() == nullptr ||
        deltaTime <= EffectAdvanceMinDelta) {
        return Result<void>::Success();
    }

    return subsystem->AdvanceEffectByTime(effect_, seconds, deltaTime);
}

void EffectComponent::SetAgeUpdateMode(PlumeAgeUpdateMode mode) noexcept {
    ageUpdateMode = mode;
}

Result<void> EffectComponent::SetDesiredAge(float age) noexcept {
    if (!math::IsFinite(age)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    desiredAge = age;
    ageDriver_.SetDesiredAge(age);
    return Result<void>::Success();
}

Result<void> EffectComponent::SeekToDesiredAge(float age) noexcept {
    if (!math::IsFinite(age)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    desiredAge = age;
    ageDriver_.SeekToDesiredAge(age);
    return Result<void>::Success();
}

Result<void> EffectComponent::SetSeekDelta(float delta) noexcept {
    if (!math::IsFinite(delta) || delta <= 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    seekDelta = delta;
    return Result<void>::Success();
}

Result<void> EffectComponent::SetMaxSimTime(float time) noexcept {
    if (!math::IsFinite(time)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    maxSimTime = time;
    return Result<void>::Success();
}

void EffectComponent::SetLockDesiredAgeToSeekDelta(bool lock) noexcept {
    lockDesiredAgeToSeekDelta = lock;
}

void EffectComponent::SetCanRenderWhileSeeking(bool can) noexcept {
    canRenderWhileSeeking = can;
}

bool EffectComponent::IsSeeking() const noexcept {
    return ageDriver_.seeking;
}

Result<void> EffectComponent::SetSystemFixedBounds(const Box<double>& bounds) noexcept {
    if (!IsUsableFixedBox(bounds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignFixedBounds(Optional<Box<double>>(bounds));
}

void EffectComponent::ClearSystemFixedBounds() noexcept {
    // 빈 값 쓰기는 실패하지 않는다(할당 없음).
    (void)AssignFixedBounds(Optional<Box<double>>());
}

void EffectComponent::ApplySystemFixedBounds() noexcept {
    // 지금 렌더 경계가 없으면 SceneBounds가 이 값을 쓴다(컴포넌트 bounds 캐시를 버린다).
    InvalidateBounds();
    if (PlumeSystemInstance* instance = CurrentInstance()) {
        SetInstanceSystemBounds(*instance);
    }
}

usize EffectComponent::FindEmitterBounds(StringView emitter) const noexcept {
    for (usize index = 0; index < emitterBounds_.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(emitterBounds_[index].emitter.View(), emitter)) {
            return index;
        }
    }

    return IndexNone;
}

Result<void> EffectComponent::SetEmitterFixedBounds(StringView emitter,
                                                    const Box<double>& bounds) noexcept {
    if (!IsUsableFixedBox(bounds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름을 알 수 있으면 검사한다(UE는 검사 없이 남긴다 — PUD187).
    if (data_) {
        bool known = false;
        for (const PlumeCompiledEmitterData& compiled : data_->compiled.emitters) {
            known = known || EqualsIgnoringAsciiCase(compiled.name.View(), emitter);
        }

        if (!known) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    const usize found = FindEmitterBounds(emitter);
    if (found != IndexNone) {
        emitterBounds_[found].bounds = bounds;
    } else {
        EffectEmitterBounds entry(emitterBounds_.GetAllocator());
        if (auto named = entry.emitter.TryAssign(emitter); !named) {
            return named;
        }

        entry.bounds = bounds;
        if (auto added = emitterBounds_.TryPushBack(Move(entry)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (PlumeSystemInstance* instance = CurrentInstance()) {
        ApplyEmitterBounds(*instance, false);
    }

    return Result<void>::Success();
}

void EffectComponent::ClearEmitterFixedBounds(StringView emitter) noexcept {
    const usize found = FindEmitterBounds(emitter);
    if (found == IndexNone) {
        return;
    }

    (void)emitterBounds_.TryRemoveAt(found);
    PlumeSystemInstance* instance = CurrentInstance();
    if (instance == nullptr) {
        return;
    }

    const auto& emitters = data_->compiled.emitters;
    for (usize index = 0; index < emitters.Size() && index < instance->EmitterCount(); ++index) {
        if (EqualsIgnoringAsciiCase(emitters[index].name.View(), emitter)) {
            // 무효 경계는 덮기를 지운다(PlumeSystemInstance::SetEmitterFixedBounds).
            (void)instance->SetEmitterFixedBounds(static_cast<int32>(index), PlumeBounds{});
        }
    }
}

Optional<Box<double>> EffectComponent::GetEmitterFixedBounds(StringView emitter) const noexcept {
    const usize found = FindEmitterBounds(emitter);
    if (found == IndexNone) {
        return Optional<Box<double>>();
    }

    return Optional<Box<double>>(emitterBounds_[found].bounds);
}

void EffectComponent::ApplyEmitterBounds(PlumeSystemInstance& instance, bool newInstance) noexcept {
    const auto& emitters = data_->compiled.emitters;
    for (const EffectEmitterBounds& entry : emitterBounds_) {
        bool matched = false;
        for (usize index = 0; index < emitters.Size() && index < instance.EmitterCount(); ++index) {
            if (!EqualsIgnoringAsciiCase(emitters[index].name.View(), entry.emitter.View())) {
                continue;
            }

            matched = true;
            if (auto set = instance.SetEmitterFixedBounds(static_cast<int32>(index),
                                                          FixedBoxBounds(entry.bounds));
                !set) {
                Log::Warning(LogEnginePlume,
                             "Effect emitter bounds of {Emitter} were not applied ({Error})",
                             entry.emitter.View(), ErrorCodeName(set.Error()));
            }
        }

        // 준비 전에 남긴 이름은 새 인스턴스를 만들 때 검사한다(조용히 버리지 않는다).
        if (!matched && newInstance) {
            Log::Warning(LogEnginePlume,
                         "Effect emitter bounds of {Emitter} were not applied: {System} has no "
                         "such emitter",
                         entry.emitter.View(), data_->name.View());
        }
    }
}

void EffectComponent::SetRandomSeedOffset(int32 offset) noexcept {
    randomSeedOffset = offset;
    if (PlumeSystemInstance* instance = CurrentInstance()) {
        instance->SetRandomSeedOffset(offset);
    }
}

uint32 EffectComponent::PhaseOfEffect(World& world, ObjectHandle component) noexcept {
    uint32 phase = PlumePhaseCount;
    (void)world.With<EffectComponent>(component, [&phase](EffectComponent& effect) noexcept {
        phase = effect.ComputePhase(false);
        return Result<void>::Success();
    });
    return phase;
}

void EffectComponent::RecalculatePhase() noexcept {
    // 인스턴스가 없으면 다음 활성이 계산하고, solo는 보조 tick 본체 2가 본다(PUD184 — 밖에서 다시
    // 걸면 아직 돌지 않은 프레임 tick을 잃는다).
    PlumeWorldSubsystem* subsystem = Subsystem();
    if (subsystem == nullptr || CurrentInstance() == nullptr || subsystem->IsEffectSolo(effect_)) {
        return;
    }

    if (auto set = subsystem->SetEffectPhase(effect_, CalculatePhase()); !set) {
        Log::Warning(LogEnginePlume, "Effect of {System} phase was not changed ({Error})",
                     data_->name.View(), ErrorCodeName(set.Error()));
    }
}

void EffectComponent::OnAttachedToParent(const AttachmentRules& rules) noexcept {
    PrimitiveComponent::OnAttachedToParent(rules);
    RecalculatePhase();
}

void EffectComponent::UpdateSoloMode() noexcept {
    const bool solo = RequiresSolo();
    PlumeWorldSubsystem* subsystem = Subsystem();
    if (subsystem != nullptr && !effect_.IsNull()) {
        if (auto set = subsystem->SetEffectSolo(effect_, solo); !set) {
            Log::Warning(LogEnginePlume, "Effect solo mode was not changed to {Solo} ({Error})",
                         solo, ErrorCodeName(set.Error()));
            return;
        }
    }

    // 리플렉션 쓰기는 setter 값 검사를 지나지 않는다 — 쓸 수 없는 배율은 여기서 알린다(그 배율로는
    // 나이 갱신이 거절되어 solo 효과가 멈춘다).
    if (!math::IsFinite(customTimeDilation_) || customTimeDilation_ < 0.0f) {
        Log::Warning(
            LogEnginePlume,
            "Effect custom time dilation {Dilation} is not usable (not finite or negative); "
            "the solo effect does not advance",
            customTimeDilation_);
    }

    // 끄기는 보조 tick을 바로 풀지 않는다(미뤄진 옮기기가 끝날 때까지 보조 tick이 돌리고 본체 3이
    // 스스로 푼다 — PUD188). 이미 걸려 있으면 phase를 바꾸지 않는다(본체 2가 본다 — PUD184, 밖에서
    // 다시 걸면 이번 프레임 tick을 잃는다).
    if (active_ && solo && HasWorld() &&
        !GetWorld().IsTickFunctionRegistered(Handle(), EffectSoloTickFunction)) {
        RegisterSoloTick();
    }
}

void EffectComponent::OnRegisterTickFunctions() noexcept {
    PrimitiveComponent::OnRegisterTickFunctions();
    // Playing 전에 활성한 효과(autoActivate·준비 통지)의 보조 tick을 여기서 건다.
    UpdateSoloMode();
}

void EffectComponent::RegisterSoloTick() noexcept {
    // 시작 전이면 OnRegisterTickFunctions가 건다(RegisterTickFunction의 NotReady 조건).
    if (!HasWorld() || GetState() != ComponentState::Playing) {
        return;
    }

    World& world = GetWorld();
    const uint32 phase = ComputePhase(false);
    if (world.IsTickFunctionRegistered(Handle(), EffectSoloTickFunction)) {
        if (soloTickPhase_ == phase) {
            return;
        }

        (void)world.UnregisterTickFunction(Handle(), EffectSoloTickFunction);
    }

    TickFunctionSettings settings;
    settings.phase = PlumePhaseTickPhase(phase);
    settings.priority = EffectSoloTickPriority;
    if (auto registered = world.RegisterTickFunction(Handle(), EffectSoloTickFunction, settings);
        !registered) {
        // 소유 Actor가 아직 Playing이 아니면 시작 처리가 다시 부른다.
        if (registered.Error() != ErrorCode::NotReady) {
            Log::Warning(LogEnginePlume,
                         "Effect solo tick was not registered ({Error}); the solo effect does not "
                         "advance",
                         ErrorCodeName(registered.Error()));
        }

        return;
    }

    soloTickPhase_ = phase;
}

void EffectComponent::UnregisterSoloTick() noexcept {
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    if (world.IsTickFunctionRegistered(Handle(), EffectSoloTickFunction)) {
        (void)world.UnregisterTickFunction(Handle(), EffectSoloTickFunction);
    }
}

void EffectComponent::OnTickFunction(uint8 function, const TickContext& context) noexcept {
    if (function != EffectSoloTickFunction) {
        PrimitiveComponent::OnTickFunction(function, context);
        return;
    }

    // 1) 같은 World 프레임에 이미 돌았으면 끝낸다. 프레임 번호를 먼저 기록한다(아래에서 다시 걸린
    //    항목이 이번 프레임에 다시 돌지 않게).
    const uint64 frame = context.frameIndex + 1;
    if (soloTickFrame_ == frame) {
        return;
    }

    soloTickFrame_ = frame;
    // 2) phase가 바뀌었으면 다시 건다(PUD184 — 늦어지면 이번 프레임에 다시 오지만 1이 막는다).
    if (ComputePhase(false) != soloTickPhase_) {
        RegisterSoloTick();
    }

    // 3) 옮기기가 미뤄졌으면(아직 묶음 인스턴스) 묶음이 돌린다. solo 표지도 꺼졌으면 푼다.
    PlumeWorldSubsystem* subsystem = Subsystem();
    PlumeSystemInstance* instance = CurrentInstance();
    if (subsystem == nullptr || instance == nullptr || !instance->IsForcedSolo()) {
        if (subsystem == nullptr || !subsystem->IsEffectSolo(effect_)) {
            UnregisterSoloTick();
        }

        return;
    }

    // 4) 소유자 변환과 첫 tick 전 소유 Actor 속도다(subsystem SupplyTransforms와 같은 규칙).
    auto transform = TryWorldTransform();
    Result<void> placed = transform ? instance->SetTransform(transform.Value())
                                    : Result<void>::Failure(transform.Error());
    if (!placed && !soloTransformWarned_) {
        soloTransformWarned_ = true;
        Log::Warning(LogEnginePlume,
                     "Solo effect of {System} keeps its previous transform: the component world "
                     "transform is not usable ({Error})",
                     data_->name.View(), ErrorCodeName(placed.Error()));
    }

    if (!instance->HasPreviousLocation()) {
        auto velocity = ReadOwnerVelocity(GetWorld(), GetOwner());
        Result<void> stored = velocity ? instance->SetOwnerVelocity(velocity.Value())
                                       : Result<void>::Failure(velocity.Error());
        if (!stored && !soloVelocityWarned_) {
            soloVelocityWarned_ = true;
            Log::Warning(LogEnginePlume,
                         "Solo effect of {System} keeps its previous owner velocity: the owner "
                         "actor velocity is not usable ({Error})",
                         data_->name.View(), ErrorCodeName(stored.Error()));
        }
    }

    // 5) 나이 driver에 필드를 넣고 돌린다(seek 중·마지막 원하는 나이는 driver 상태로 남는다).
    ageDriver_.mode = ageUpdateMode;
    ageDriver_.desiredAge = desiredAge;
    ageDriver_.seekDelta = seekDelta;
    ageDriver_.lockDesiredAgeDeltaTimeToSeekDelta = lockDesiredAgeToSeekDelta;
    ageDriver_.maxSimTime = maxSimTime;
    ageDriver_.timeDilation = customTimeDilation_;
    auto ticked =
        subsystem->TickSoloEffect(effect_, ageDriver_, static_cast<float>(context.deltaSeconds));
    // 완료 받는 함수가 시스템을 바꿨을 수 있으므로 공유 값을 다시 본다.
    if (!ticked && !soloTickWarned_) {
        soloTickWarned_ = true;
        Log::Warning(LogEnginePlume, "Solo effect of {System} did not advance ({Error})",
                     data_ ? data_->name.View() : StringView("?"), ErrorCodeName(ticked.Error()));
    }
}

} // namespace rocks
