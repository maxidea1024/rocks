#include "EqsTestRun.h"

#include "../AiLog.h"
#include "EnvQueryParamSource.h"

#include <Ai/AiSystemSwitch.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Eqs/EnvQuery.generated.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryParamCollect.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <Ai/Eqs/EqsDrawComponent.generated.h>
#include <Ai/Eqs/EqsDrawComponent.h>
#include <Ai/Eqs/EqsTestPawn.generated.h>
#include <Ai/Eqs/EqsTestPawn.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <World/ObjectName.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/EditorActorSelection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::detail {

namespace {

constexpr double EqsTestMillisecondsPerSecond = 1000.0;

bool SameEqsTestTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

// NaN끼리도 같다. 아니면 바뀌지 않은 설정이 프레임마다 바뀐 것으로 보인다.
bool SameEqsTestValue(double left, double right) noexcept {
    return left == right || (left != left && right != right);
}

// 이름의 글이다. 읽지 못하면 "unknown"이다.
void AppendEqsTestName(NamePool* names, Name name, StringBuilderBase& out) noexcept {
    auto lease =
        names != nullptr ? names->Acquire(name) : Result<NameLease>::Failure(ErrorCode::NotFound);
    out.Append(lease ? lease.Value().View() : StringView("unknown"));
}

} // namespace

EqsTestRun::EqsTestRun(Allocator& allocator, ObjectHandle pawn) noexcept
    : allocator_(allocator), pawn_(pawn), overrides_(allocator), params_(allocator),
      steps_(allocator) {
}

void EqsTestRun::Update(World& world, ComponentAssetReadyFn ready) noexcept {
    drawChanged_ = false;
    if (!ReadPawn(world)) {
        return;
    }

    if (WorldSubsystemGameOnly(&world) && !runInGame_) {
        Stop(world);
        return;
    }

    RequestQuery(world, ready);
    if (const bool enabled = IsAiSystemEnabled(world); enabled != aiEnabled_) {
        aiEnabled_ = enabled;
        startNeeded_ = true;
    }

    if (template_) {
        if (startNeeded_) {
            Start(world);
        }

        Advance(world);
    }

    Draw(world);
}

bool EqsTestRun::ReadPawn(World& world) noexcept {
    ObjectHandle root;
    bool rerunOnSelectionChange = false;
    auto read = world.With<EqsTestPawn>(pawn_, [&](EqsTestPawn& pawn) noexcept {
        query_ = pawn.queryTemplate.asset;
        querySubObject_ = pawn.queryTemplate.objectPath.ByteCount() != 0;
        ReadParams(pawn.queryConfig.View());
        const double limit = pawn.stepTimeLimitMs;
        if (mode_ != pawn.queryingMode || !SameEqsTestValue(stepTimeLimitMs_, limit)) {
            mode_ = pawn.queryingMode;
            stepTimeLimitMs_ = limit;
            startNeeded_ = true;
        }

        rerunOnSelectionChange = pawn.rerunOnSelectionChange;
        stepToDraw_ = pawn.stepToDraw;
        style_ = EqsDrawStyle{.highlightMode = pawn.highlightMode,
                              .drawLabels = pawn.drawLabels,
                              .drawFailedItems = pawn.drawFailedItems,
                              .drawUnselected = pawn.rerunOnSelectionChange};
        rerunOnlyOnFinishedMove_ = pawn.rerunOnlyOnFinishedMove;
        runInGame_ = pawn.runInGame;
        drawComponent_ = pawn.DrawComponentHandle();
        root = pawn.RootComponent();
    });
    if (!read) {
        return false;
    }

    if (world.Kind() == WorldKind::Editor) {
        auto placed = world.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
            Transform transform;
            transform.translation = scene.WorldLocation();
            transform.rotation = scene.WorldQuaternion();
            transform.scale = scene.WorldScale3D();
            ReadTransform(transform);
        });
        if (!placed) {
            // 루트가 없으면 끌기도 없다(남겨 두면 끝을 기다리며 계속 다시 그린다).
            startNeeded_ = startNeeded_ || moving_;
            moving_ = false;
        }

        ReadSelection(world, rerunOnSelectionChange);
    }

    return true;
}

void EqsTestRun::ReadParams(Span<const AiDynamicParam> params) noexcept {
    const auto keyOf = [](const AiDynamicParam& param) noexcept {
        return param.allowBlackboardKey ? param.blackboardKey.selectedKeyName : Name();
    };
    bool same = params.Size() == overrides_.Size();
    for (usize index = 0; same && index < params.Size(); ++index) {
        same = overrides_[index].name == params[index].paramName &&
               SameEqsTestValue(overrides_[index].value, params[index].value) &&
               overrides_[index].key == keyOf(params[index]);
    }

    if (same) {
        return;
    }

    overrides_.Clear();
    if (auto reserved = overrides_.TryReserve(params.Size()); !reserved) {
        Log::Warning(LogEqs, "EQS test pawn parameters can't be read: {Error}",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    for (const AiDynamicParam& param : params) {
        (void)overrides_.TryPushBack(ParamOverride{param.paramName, param.value, keyOf(param)});
    }

    startNeeded_ = true;
}

void EqsTestRun::ReadTransform(const Transform& transform) noexcept {
    const bool moved = transformKnown_ && !SameEqsTestTransform(transform, transform_);
    transform_ = transform;
    transformKnown_ = true;
    if (moved && rerunOnlyOnFinishedMove_) {
        moving_ = true;
        return;
    }

    // World는 끌기가 끝난 것을 모른다. 앞 프레임과 같은 자리면 끝난 것으로 본다.
    startNeeded_ = startNeeded_ || moved || moving_;
    moving_ = false;
}

void EqsTestRun::ReadSelection(World& world, bool rerunOnSelectionChange) noexcept {
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    const uint64 serial = scene != nullptr ? scene->EditorSelectionSerial() : 0;
    if (serial == selectionSerial_) {
        return;
    }

    selectionSerial_ = serial;
    // 이 Pawn을 고른 것은 결과를 보려는 것이라 다시 돌지 않는다(UE).
    startNeeded_ =
        startNeeded_ || (rerunOnSelectionChange && !IsActorSelectedInEditor(world, pawn_));
}

void EqsTestRun::RequestQuery(World& world, ComponentAssetReadyFn ready) noexcept {
    const AssetId wanted = querySubObject_ ? AssetId{} : query_;
    if (querySubObject_ && !subObjectReported_) {
        Log::Warning(LogEqs,
                     "EQS test pawn query {Asset} is not loaded: sub-object paths are not "
                     "supported",
                     query_);
    }

    subObjectReported_ = querySubObject_;
    if (requested_ == wanted) {
        return;
    }

    Stop(world);
    requested_ = wanted;
    if (wanted.IsNull()) {
        return;
    }

    auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogEqs,
                         "EQS test pawn query {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         wanted);
        }

        return;
    }

    if (auto requested = loader->Request(pawn_, ComponentEnvQueryAssetSlot, wanted,
                                         GeneratedType<EnvQuery>::Id(), ready);
        !requested) {
        Log::Warning(LogEqs, "EQS test pawn query {Asset} could not be requested: {Error}", wanted,
                     ErrorCodeName(requested.Error()));
    }
}

void EqsTestRun::OnQueryReady(const ComponentAssetReady& ready) noexcept {
    // 늦게 끝난 옛 요청은 쓰지 않는다.
    if (ready.asset != requested_) {
        return;
    }

    // 다시 저장한 질의는 새 에셋 객체로 온다. EnvQueryManager의 캐시에는 옛 template이 남으므로
    // 여기서 직접 만든다.
    ErrorCode error = ready.error;
    SharedPtr<const EnvQueryTemplate> built;
    Array<AiDynamicParam> params(allocator_);
    if (error == ErrorCode::None) {
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& assets = ready.manager->Registry();
            auto made = BuildEnvQueryTemplate(assets, assets.OwnerAccess(), object, allocator_);
            if (!made) {
                error = made.Error();
                return;
            }

            built = Move(made.Value());
            if (auto collected =
                    CollectEnvQueryParams(assets, assets.OwnerAccess(), object, params);
                !collected) {
                error = collected.Error();
            }
        });
        if (!opened) {
            error = opened.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    Reset(*ready.world);
    if (error != ErrorCode::None) {
        Log::Warning(LogEqs, "EQS test pawn query {Asset} failed to load: {Error}", ready.asset,
                     ErrorCodeName(error));
        return;
    }

    template_ = Move(built);
    params_ = Move(params);
}

void EqsTestRun::Start(World& world) noexcept {
    Reset(world);
    startNeeded_ = false;
    if (!IsAiSystemEnabled(world)) {
        Log::Info(LogEqs,
                  "EQS test pawn does not run query [{Query}]: the AI system is disabled in World "
                  "Settings",
                  template_->Name());
        return;
    }

    auto* const manager = world.GetSubsystem<EnvQueryManager>();
    if (manager == nullptr) {
        Log::Warning(LogEqs,
                     "EQS test pawn can't run query [{Query}]: the world has no "
                     "EnvQueryManager",
                     template_->Name());
        return;
    }

    EnvQueryRequest request(allocator_, template_, pawn_);
    for (const AiDynamicParam& param : params_) {
        if (auto set =
                eqs_param::Set(request, param.paramName, param.paramType, ParamValue(world, param));
            !set) {
            Log::Warning(LogEqs, "EQS test pawn can't run query [{Query}]: {Error}",
                         template_->Name(), ErrorCodeName(set.Error()));
            return;
        }
    }

    instance_ = manager->PrepareQueryInstance(request, mode_);
    if (!instance_) {
        return;
    }

    instance_->RecordSteps();
    // data provider가 매개변수를 질의 id로 찾는다.
    if (auto registered = manager->RegisterExternalQuery(instance_); !registered) {
        Log::Warning(LogEqs, "Query [{Query}] runs without data provider access: {Error}",
                     template_->Name(), ErrorCodeName(registered.Error()));
    }
}

EnvQueryParamValue EqsTestRun::ParamValue(World& world,
                                          const AiDynamicParam& param) const noexcept {
    // 질의와 World는 이름 풀이 다를 수 있다. 글로 찾는다.
    StringBuilder<> name(allocator_);
    AppendEqsTestName(template_->Names(), param.paramName, name);
    const NamePool* const worldNames = world.Objects().Names();
    auto worldName = worldNames != nullptr ? worldNames->TryFind(name.View())
                                           : Result<Name>::Failure(ErrorCode::NotFound);
    const ParamOverride* found = nullptr;
    for (const ParamOverride& entry : overrides_) {
        if (worldName && entry.name == worldName.Value()) {
            found = &entry;
        }
    }

    if (found == nullptr) {
        return EnvQueryParamValue::FromFloat(param.value);
    }

    if (found->key.IsNone()) {
        return EnvQueryParamValue::FromFloat(found->value);
    }

    StringBuilder<> keyName(allocator_);
    AppendNameText(world, found->key, keyName);
    Optional<EnvQueryParamValue> value;
    (void)world.With<BlackboardComponent>(
        world.FindComponent<BlackboardComponent>(pawn_),
        [&](BlackboardComponent& blackboard) noexcept {
            const BlackboardKey key = blackboard.KeyIdByText(keyName.View());
            const BlackboardKeyType* const type = blackboard.KeyType(key);
            if (type != nullptr && eqs_param::AcceptsKey(param.paramType, type->kind)) {
                value = eqs_param::ReadKey(blackboard, key, type->kind);
            }
        });
    if (value.HasValue()) {
        return value.Value();
    }

    Log::Warning(LogEqs,
                 "EQS test pawn can't read blackboard key {Key} for parameter {Param} of query "
                 "[{Query}]; using its value",
                 keyName.View(), name.View(), template_->Name());
    return EnvQueryParamValue::FromFloat(found->value);
}

void EqsTestRun::Advance(World& world) noexcept {
    const bool unlimited = !(stepTimeLimitMs_ > 0.0);
    const double limit =
        unlimited ? EnvQueryUnlimitedStepTime : stepTimeLimitMs_ / EqsTestMillisecondsPerSecond;
    while (instance_ && !instance_->IsFinished()) {
        instance_->ExecuteOneStep(limit);
        if (SharedPtr<const EnvQueryRecord> record = instance_->TakeRecord()) {
            if (auto pushed = steps_.TryPushBack(Move(record)); !pushed) {
                Log::Warning(LogEqs, "A step of query [{Query}] is not drawn: {Error}",
                             template_->Name(), ErrorCodeName(pushed.Error()));
            }
        }

        if (!unlimited) {
            break;
        }
    }

    if (instance_ && instance_->IsFinished()) {
        if (auto* const manager = world.GetSubsystem<EnvQueryManager>()) {
            manager->UnregisterExternalQuery(instance_);
        }

        instance_.Reset();
    }
}

void EqsTestRun::Draw(World& world) noexcept {
    SharedPtr<const EnvQueryRecord> record;
    if (!steps_.IsEmpty()) {
        const usize last = steps_.Size() - 1;
        record = steps_[stepToDraw_ < 0 ? last : math::Min(static_cast<usize>(stepToDraw_), last)];
    }

    drawChanged_ = record.Get() != drawn_.Get() || (record && !(style_ == drawnStyle_));
    drawn_ = record;
    drawnStyle_ = style_;
    (void)world.With<EqsDrawComponent>(drawComponent_, [&](EqsDrawComponent& draw) noexcept {
        if (record) {
            draw.Show(record, style_);
        } else {
            draw.Clear();
        }
    });
}

void EqsTestRun::Reset(World& world) noexcept {
    if (instance_) {
        if (auto* const manager = world.GetSubsystem<EnvQueryManager>()) {
            manager->UnregisterExternalQuery(instance_);
        }

        instance_.Reset();
    }

    steps_.Clear();
    startNeeded_ = true;
}

void EqsTestRun::Stop(World& world) noexcept {
    Reset(world);
    template_.Reset();
    params_.Clear();
    Draw(world);
    if (requested_.IsNull()) {
        return;
    }

    requested_ = AssetId{};
    if (auto* const loader = world.GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(pawn_, ComponentEnvQueryAssetSlot);
    }
}

} // namespace rocks::detail
