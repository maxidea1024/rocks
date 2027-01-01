#include "GameFeatureConfig.h"
#include "GameFeatureMachine.h"
#include "GameFeaturesLog.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Engine/EngineBlockingSection.h>
#include <GameFeatures/GameFeatureAction.generated.h>
#include <GameFeatures/GameFeatureAction.h>
#include <GameFeatures/GameFeatureActivation.h>
#include <GameFeatures/GameFeatureData.generated.h>
#include <GameFeatures/GameFeatureData.h>
#include <GameFeatures/GameFeatureDeactivation.h>
#include <GameFeatures/GameFeaturePolicy.h>
#include <GameFeatures/GameFeatureValidation.h>
#include <Object/ObjectRegistry.h>

// 걸음의 내용이다(Docs/Design/ModularGameplay 5.3·6.4·6.5절): 에셋 읽기, action hook, 되돌리기.
namespace rocks::detail {
namespace {

// 데이터 에셋 필드의 bundle 이름이다(GameFeatureData — 6.2절).
constexpr StringView ClientBundle = "Client";
constexpr StringView ServerBundle = "Server";
constexpr usize MaxFeatureBundles = 2;

// 동기 대기 기록에 남는 이름이다.
constexpr const char* BlockingSite = "GameFeatures.InitialStates";

// 읽지 못한 이유를 만든다.
Result<void> DescribeLoadFailure(StringBuilderBase& out, StringView what,
                                 const AssetDiagnostic& diagnostic) noexcept {
    if (diagnostic.code == AssetDiagnosticCode::None) {
        return out.TryAppendFormat("{} could not be loaded", what);
    }

    return out.TryAppendFormat("{} could not be loaded: {}", what,
                               StringView(AssetDiagnosticName(diagnostic.code)));
}

} // namespace

// --- 읽기 ---

void GameFeatureMachine::BeginRegister(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    StringBuilder<> reason(allocator_);
    auto asset = assets_.FindByPath(record.dataPath.View());
    if (!asset) {
        (void)reason.TryAppendFormat("the data asset {} was not found", record.dataPath.View());
        Fail(index, GameFeatureState::Registered, asset.Error(), reason.View());
        return;
    }

    if (!blocking_) {
        if (auto requested = RequestData(record, asset.Value()); !requested) {
            CancelLoad(record);
            (void)reason.TryAppendFormat("{} could not be requested", record.dataPath.View());
            Fail(index, GameFeatureState::Registered, requested.Error(), reason.View());
        }

        return;
    }

    AssetRequest request;
    request.id = asset.Value();
    request.expectedType = TypeIdOf<GameFeatureData>();
    request.priority = LoadPriority::High;
    AssetDiagnostic diagnostic;
    ErrorCode error = ErrorCode::None;
    {
        // 읽는 동안만 연다. 프레임 밖이면 아무것도 바꾸지 않는다.
        EngineBlockingSection section(engine_, BlockingSite);
        auto lease = assets_.LoadBlocking(request, BlockingSite, &diagnostic);
        if (lease) {
            record.data = Move(lease.Value());
        } else {
            error = lease.Error();
        }
    }

    if (error != ErrorCode::None) {
        (void)DescribeLoadFailure(reason, record.dataPath.View(), diagnostic);
        Fail(index, GameFeatureState::Registered, error, reason.View());
        return;
    }

    EnterRegistered(index);
}

Result<void> GameFeatureMachine::RequestData(GameFeatureRecord& record, AssetId asset) noexcept {
    auto load = SharedPtr<GameFeatureLoad>::TryMake(allocator_, allocator_);
    if (!load) {
        return Result<void>::Failure(load.Error());
    }

    record.load = Move(load.Value());
    AssetRequest request;
    request.id = asset;
    request.expectedType = TypeIdOf<GameFeatureData>();
    auto ticket = assets_.RequestAsset(request);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    record.dataTicket = Move(ticket.Value());
    auto callback = GameFeatureLoad::Expect(record.load, allocator_, &GameFeatureLoad::data);
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto expected = assets_.OnReady(record.dataTicket, TaskLane::Game, Move(callback.Value()));
        !expected) {
        return expected;
    }

    record.load->remaining = 1;
    record.step = GameFeatureStep::LoadingData;
    return Result<void>::Success();
}

void GameFeatureMachine::BeginLoad(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    const AssetId asset = record.data.Asset();
    // 구성원이 없는 bundle은 매니페스트에 없다. 있는 것만 요청한다.
    StringView bundles[MaxFeatureBundles];
    usize bundleCount = 0;
    ErrorCode error = ErrorCode::None;
    const struct {
        StringView name;
        bool used;
    } candidates[MaxFeatureBundles] = {{ClientBundle, clientAssets_},
                                       {ServerBundle, serverAssets_}};
    for (const auto& candidate : candidates) {
        if (!candidate.used || error != ErrorCode::None) {
            continue;
        }

        auto has = assets_.HasBundle(asset, candidate.name);
        if (!has) {
            error = has.Error();
        } else if (has.Value()) {
            bundles[bundleCount++] = candidate.name;
        }
    }

    Array<AssetId> extra(allocator_);
    if (error == ErrorCode::None && policy_ != nullptr) {
        if (auto listed = policy_->ExtraPreloadAssets(record.name.View(), extra); !listed) {
            error = listed.Error();
        }
    }

    if (error != ErrorCode::None) {
        Fail(index, GameFeatureState::Loaded, error, "its assets could not be listed");
        return;
    }

    const Span<const StringView> used(bundles, bundleCount);
    if (!blocking_) {
        if (auto requested = RequestAssets(record, asset, used, extra.View()); !requested) {
            CancelLoad(record);
            Fail(index, GameFeatureState::Loaded, requested.Error(),
                 "its assets could not be requested");
        }

        return;
    }

    if (auto loaded = LoadAssetsNow(record, asset, used, extra.View()); !loaded) {
        ReleaseAssets(record);
        Fail(index, GameFeatureState::Loaded, loaded.Error(), "its assets could not be loaded");
        return;
    }

    EnterLoaded(index);
}

Result<void> GameFeatureMachine::RequestAssets(GameFeatureRecord& record, AssetId asset,
                                               Span<const StringView> bundles,
                                               Span<const AssetId> extra) noexcept {
    auto load = SharedPtr<GameFeatureLoad>::TryMake(allocator_, allocator_);
    if (!load) {
        return Result<void>::Failure(load.Error());
    }

    record.load = Move(load.Value());
    if (auto reserved = record.load->extras.TryReserve(extra.Size()); !reserved) {
        return reserved;
    }

    auto ticket = assets_.LoadPrimaryAsset(asset, bundles);
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    record.assetsTicket = Move(ticket.Value());
    auto callback = GameFeatureLoad::ExpectAssets(record.load, allocator_);
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    if (auto expected =
            assets_.OnReady(record.assetsTicket, TaskLane::Game, Move(callback.Value()));
        !expected) {
        return expected;
    }

    record.load->remaining = 1;
    for (const AssetId id : extra) {
        AssetRequest request;
        request.id = id;
        auto one = assets_.RequestAsset(request);
        if (!one) {
            return Result<void>::Failure(one.Error());
        }

        auto ready = GameFeatureLoad::Expect(record.load, allocator_, nullptr);
        if (!ready) {
            return Result<void>::Failure(ready.Error());
        }

        if (auto expected = assets_.OnReady(one.Value(), TaskLane::Game, Move(ready.Value()));
            !expected) {
            return expected;
        }

        ++record.load->remaining;
        if (auto kept = record.extraTickets.TryPushBack(Move(one.Value())); !kept) {
            return kept;
        }
    }

    record.step = GameFeatureStep::LoadingAssets;
    return Result<void>::Success();
}

Result<void> GameFeatureMachine::LoadAssetsNow(GameFeatureRecord& record, AssetId asset,
                                               Span<const StringView> bundles,
                                               Span<const AssetId> extra) noexcept {
    EngineBlockingSection section(engine_, BlockingSite);
    AssetDiagnostic diagnostic;
    auto loaded = assets_.LoadPrimaryBlocking(asset, bundles, BlockingSite, &diagnostic);
    if (!loaded) {
        Log::Error(LogGameFeatures, "{Feature}: a preload asset could not be loaded ({Code})",
                   record.name.View(), StringView(AssetDiagnosticName(diagnostic.code)));
        return Result<void>::Failure(loaded.Error());
    }

    record.assets = Move(loaded.Value());
    for (const AssetId id : extra) {
        AssetRequest request;
        request.id = id;
        request.priority = LoadPriority::High;
        auto lease = assets_.LoadBlocking(request, BlockingSite, &diagnostic);
        if (!lease) {
            Log::Error(LogGameFeatures,
                       "{Feature}: an asset the game policy adds could not be loaded ({Code})",
                       record.name.View(), StringView(AssetDiagnosticName(diagnostic.code)));
            return Result<void>::Failure(lease.Error());
        }

        if (auto kept = record.extras.TryPushBack(Move(lease.Value())); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

void GameFeatureMachine::CancelLoad(GameFeatureRecord& record) noexcept {
    // 늦게 오는 callback은 놓은 load에만 쓴다.
    record.load.Reset();
    record.dataTicket = LoadTicket();
    record.assetsTicket = PrimaryAssetTicket();
    record.extraTickets.Clear();
    record.step = GameFeatureStep::None;
}

void GameFeatureMachine::FinishLoad(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    const bool data = record.step == GameFeatureStep::LoadingData;
    const SharedPtr<GameFeatureLoad> load = Move(record.load);
    CancelLoad(record);
    if (load->error != ErrorCode::None) {
        StringBuilder<> reason(allocator_);
        (void)DescribeLoadFailure(reason, data ? record.dataPath.View() : StringView("an asset"),
                                  load->diagnostic);
        Fail(index, data ? GameFeatureState::Registered : GameFeatureState::Loaded, load->error,
             reason.View());
        return;
    }

    if (data) {
        record.data = Move(load->data);
        EnterRegistered(index);
        return;
    }

    record.assets = Move(load->assets);
    record.extras = Move(load->extras);
    EnterLoaded(index);
}

// --- 들어가기 ---

Result<void> GameFeatureMachine::CreateRuns(GameFeatureRecord& record,
                                            StringBuilderBase& reason) noexcept {
    ObjectRegistry& registry = assets_.Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    Result<void> made = Result<void>::Success();
    auto opened = assets_.With(record.data, [&](ObjectHandle data) noexcept {
        made = ValidateGameFeatureData(registry, access, data, allocator_, reason);
        if (!made) {
            return;
        }

        auto borrowed = registry.Resolve<GameFeatureData>(access, data);
        if (!borrowed) {
            made = Result<void>::Failure(borrowed.Error());
            return;
        }

        auto feature = borrowed.Value().Get();
        if (!feature) {
            made = Result<void>::Failure(feature.Error());
            return;
        }

        const ObjectRefArray<GameFeatureAction>& actions = feature.Value()->actions;
        GameFeatureActionInit init;
        init.feature = record.name.View();
        init.allocator = &allocator_;
        init.engine = &engine_;
        for (usize at = 0; at < actions.Size(); ++at) {
            auto run = [&]() noexcept -> Result<UniquePtr<GameFeatureActionRun>> {
                auto held = registry.Resolve<GameFeatureAction>(access, actions[at]);
                if (!held) {
                    return Result<UniquePtr<GameFeatureActionRun>>::Failure(held.Error());
                }

                auto action = held.Value().Get();
                return action ? action.Value()->CreateRun(init)
                              : Result<UniquePtr<GameFeatureActionRun>>::Failure(action.Error());
            }();
            ErrorCode error = run ? ErrorCode::None : run.Error();
            if (error == ErrorCode::None && !run.Value()) {
                // 성공이라면서 아무것도 만들지 않았다. 조용히 넘기면 action이 빠진 채 켜진다.
                error = ErrorCode::InvalidArgument;
            }

            if (error == ErrorCode::None) {
                if (auto kept = record.runs.TryPushBack(Move(run.Value())); !kept) {
                    error = kept.Error();
                }
            }

            if (error != ErrorCode::None) {
                (void)reason.TryAppendFormat("action {} could not start", at);
                made = Result<void>::Failure(error);
                return;
            }
        }
    });
    return opened ? Move(made) : Move(opened);
}

void GameFeatureMachine::EnterRegistered(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    StringBuilder<> reason(allocator_);
    if (auto created = CreateRuns(record, reason); !created) {
        ReleaseData(record);
        Fail(index, GameFeatureState::Registered, created.Error(),
             reason.View().IsEmpty() ? StringView("its data could not be read") : reason.View());
        return;
    }

    // action은 등록할 때부터 기능의 설정 값을 본다. 설정 문맥이 없는 엔진은 읽을 곳이 없다.
    if (config::ConfigContext* const settings = engine_.Settings(); settings != nullptr) {
        auto applied =
            ApplyGameFeatureConfig(*settings, record.name.View(), record.directory.View());
        if (!applied) {
            ReleaseData(record);
            Fail(index, GameFeatureState::Registered, applied.Error(),
                 "its settings files could not be applied");
            return;
        }

        record.configured = applied.Value();
    }

    for (usize at = 0; at < record.runs.Size(); ++at) {
        if (auto entered = record.runs[at]->OnRegistering(); !entered) {
            Unregister(record, at);
            ReleaseData(record);
            FailHook(index, GameFeatureState::Registered, at, entered.Error());
            return;
        }
    }

    SetState(index, GameFeatureState::Registered);
}

void GameFeatureMachine::EnterLoaded(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    for (usize at = 0; at < record.runs.Size(); ++at) {
        if (auto entered = record.runs[at]->OnLoading(); !entered) {
            Unload(record, at);
            ReleaseAssets(record);
            FailHook(index, GameFeatureState::Loaded, at, entered.Error());
            return;
        }
    }

    SetState(index, GameFeatureState::Loaded);
}

void GameFeatureMachine::EnterActive(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    auto holds = SharedPtr<GameFeatureHoldList>::TryMake(allocator_, allocator_);
    if (!holds) {
        Fail(index, GameFeatureState::Active, holds.Error(), "out of memory");
        return;
    }

    record.holds = Move(holds.Value());
    GameFeatureActivation activation(record.name.View(), engine_);
    for (usize at = 0; at < record.runs.Size(); ++at) {
        if (auto entered = record.runs[at]->OnActivating(activation); !entered) {
            // 되돌리기도 붙잡힐 수 있다. 그러면 token이 풀릴 때까지 다음 걸음을 쉰다.
            Deactivate(record, at);
            FailHook(index, GameFeatureState::Active, at, entered.Error());
            return;
        }
    }

    for (GameFeatureInstance* const instance : instances_) {
        usize failed = 0;
        if (auto joined = Join(record, *instance, failed); !joined) {
            Deactivate(record, record.runs.Size());
            FailHook(index, GameFeatureState::Active, failed, joined.Error());
            return;
        }
    }

    SetState(index, GameFeatureState::Active);
}

void GameFeatureMachine::FailHook(usize index, GameFeatureState attempted, usize action,
                                  ErrorCode error) noexcept {
    StringBuilder<> reason(allocator_);
    (void)reason.TryAppendFormat("action {} failed", action);
    Fail(index, attempted, error,
         reason.View().IsEmpty() ? StringView("an action failed") : reason.View());
}

// --- 나오기 ---

void GameFeatureMachine::Deactivate(GameFeatureRecord& record, usize count) noexcept {
    GameFeatureDeactivation deactivation(record.name.View(), engine_, record.holds);
    // 먼저 표시한다. hook이 IsActive를 물으면 끄는 중이다.
    record.step = GameFeatureStep::WaitingForHolds;
    record.holdSeconds = 0.0;
    record.holdWarned = false;
    LeaveAll(record);
    for (usize at = count; at-- > 0;) {
        record.runs[at]->OnDeactivating(deactivation);
    }
}

void GameFeatureMachine::Unload(GameFeatureRecord& record, usize count) noexcept {
    for (usize at = count; at-- > 0;) {
        record.runs[at]->OnUnloading();
    }
}

void GameFeatureMachine::Unregister(GameFeatureRecord& record, usize count) noexcept {
    for (usize at = count; at-- > 0;) {
        record.runs[at]->OnUnregistering();
    }

    // 만든 역순으로 없앤다.
    while (!record.runs.IsEmpty()) {
        (void)record.runs.TryPopBack();
    }

    if (record.configured) {
        record.configured = false;
        RemoveGameFeatureConfig(*engine_.Settings(), record.name.View());
    }
}

void GameFeatureMachine::ReleaseAssets(GameFeatureRecord& record) noexcept {
    record.assets = PrimaryAssetLease(allocator_);
    record.extras.Clear();
}

void GameFeatureMachine::ReleaseData(GameFeatureRecord& record) noexcept {
    while (!record.runs.IsEmpty()) {
        (void)record.runs.TryPopBack();
    }

    record.data = AssetLease();
}

} // namespace rocks::detail
