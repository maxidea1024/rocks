#include "ManagerTestSupport.h"

// AssetManager Discard 통지 시험이다(Docs/Design/AssetSystem 11.7절 15 — PF2d3): 상주 단위의
// Discard를 시작하면 그 단위의 구성 AssetId로 관찰자마다 한 번, 등록 순서로 부르고, 관찰자 안은
// callback 문맥(Pump·등록·해제 WrongContext, 요청은 된다)이며, 등록 상한·없는 id·null 관찰자·시작
// 전 호출을 거부하고, Shutdown은 통지하지 않는다.
using namespace rocks;
namespace manager_discard_observer_tests_file {

using namespace rocks::asset_test;

namespace {

// 관찰자 기록이다. 두 관찰자가 한 기록을 나눠 쓰고 calls에 부른 순서(관찰자 번호)를 남긴다.
struct DiscardLog {
    explicit DiscardLog(Allocator& allocator) noexcept
        : calls(allocator), units(allocator), assets(allocator) {
    }

    AssetManager* manager = nullptr;
    // 관찰자 번호(1·2)를 부른 순서대로 쌓는다.
    Array<uint32> calls;
    // 관찰자 1이 받은 단위마다 구성 수와 구성 AssetId다.
    Array<usize> units;
    Array<AssetId> assets;
    // 관찰자 1이 첫 호출에서 시도한 결과다.
    ErrorCode pump = ErrorCode::None;
    ErrorCode add = ErrorCode::None;
    ErrorCode remove = ErrorCode::None;
    ErrorCode shutdown = ErrorCode::None;
    ErrorCode request = ErrorCode::None;
    bool requested = false;
    // 관찰자 안에서 낸 요청이다(방금 Discard한 에셋 1을 다시 요청한다).
    LoadTicket reload;
    AssetDiscardObserverId self{};
};

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

void First(Span<const AssetId> assets, void* user) noexcept {
    auto* log = static_cast<DiscardLog*>(user);
    (void)log->calls.TryPushBack(1);
    (void)log->units.TryPushBack(assets.Size());
    for (const AssetId asset : assets) {
        (void)log->assets.TryPushBack(asset);
    }

    if (log->calls.Size() != 1) {
        return;
    }

    auto pumped = log->manager->Pump();
    log->pump = pumped ? ErrorCode::None : pumped.Error();
    auto added = log->manager->AddDiscardObserver(&First, user);
    log->add = added ? ErrorCode::None : added.Error();
    log->remove = ErrorOf(log->manager->RemoveDiscardObserver(log->self));
    log->shutdown = ErrorOf(log->manager->Shutdown());
    auto ticket = log->manager->RequestAsset(RequestOf(1));
    log->requested = true;
    log->request = ticket ? ErrorCode::None : ticket.Error();
    if (ticket) {
        log->reload = Move(ticket.Value());
    }
}

void Second(Span<const AssetId>, void* user) noexcept {
    (void)static_cast<DiscardLog*>(user)->calls.TryPushBack(2);
}

void Ignore(Span<const AssetId>, void*) noexcept {
}

bool Contains(Span<const AssetId> assets, uint64 id) noexcept {
    for (const AssetId asset : assets) {
        if (asset == FixedId(id)) {
            return true;
        }
    }

    return false;
}

} // namespace

// 순환 단위 {1, 2}와 단위 {3}을 놓으면 한 Pump가 두 단위의 Discard를 시작하고 단위마다 관찰자
// 1·2를 등록 순서로 부른다(구성 AssetId — {1, 2}는 둘, {3}은 하나). 관찰자 안에서 Pump·등록·해제·
// Shutdown은 WrongContext이고 요청은 된다(방금 Discard한 1을 새로 로드한다). 해제한 관찰자는 다음
// 통지를 받지 않는다. 등록 상한·null·없는 id·시작 전 호출을 거부한다. Shutdown은 상주 단위가 있어도
// 통지하지 않고, 그 뒤 해제는 성공·등록은 ShuttingDown이다.
TEST(AssetManager_DiscardObserverReportsUnitAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(1);
    rig.scene.Add(2);
    rig.scene.Add(3);
    rig.scene.Hard(1, 2);
    rig.scene.Hard(2, 1);
    REQUIRE(rig.Cook());
    {
        AssetManager idle(rig.config);
        CHECK(idle.AddDiscardObserver(&Ignore, nullptr).Error() == ErrorCode::InvalidArgument);
        CHECK(idle.RemoveDiscardObserver(AssetDiscardObserverId{1}).Error() ==
              ErrorCode::InvalidArgument);
    }

    REQUIRE(rig.Start());
    AssetManager& manager = *rig.manager;
    DiscardLog log(env.allocator);
    log.manager = &manager;
    CHECK(manager.AddDiscardObserver(nullptr, &log).Error() == ErrorCode::InvalidArgument);
    auto first = manager.AddDiscardObserver(&First, &log);
    REQUIRE(first);
    log.self = first.Value();
    auto second = manager.AddDiscardObserver(&Second, &log);
    REQUIRE(second);
    CHECK(second.Value().value != first.Value().value);

    // 상한: 둘을 더해 MaxAssetDiscardObservers까지 채운 뒤 하나 더는 CapacityExceeded다.
    Array<AssetDiscardObserverId> filler(env.allocator);
    for (uint32 count = 2; count < MaxAssetDiscardObservers; ++count) {
        auto added = manager.AddDiscardObserver(&Ignore, nullptr);
        REQUIRE(added);
        REQUIRE(filler.TryPushBack(added.Value()));
    }

    CHECK(manager.AddDiscardObserver(&Ignore, nullptr).Error() == ErrorCode::CapacityExceeded);
    for (const AssetDiscardObserverId id : filler) {
        CHECK(manager.RemoveDiscardObserver(id));
    }

    CHECK(manager.RemoveDiscardObserver(filler[0]).Error() == ErrorCode::NotFound);
    CHECK(manager.RemoveDiscardObserver(AssetDiscardObserverId{}).Error() == ErrorCode::NotFound);

    {
        LoadTicket cycle = rig.Request(1);
        LoadTicket single = rig.Request(3);
        REQUIRE(rig.Settle());
        CHECK(log.calls.IsEmpty());
    }

    REQUIRE(rig.Pump());
    REQUIRE(log.calls.Size() == 4);
    CHECK(log.calls[0] == 1 && log.calls[1] == 2 && log.calls[2] == 1 && log.calls[3] == 2);
    REQUIRE(log.units.Size() == 2);
    CHECK(log.units[0] + log.units[1] == 3);
    const usize cycleAt = log.units[0] == 2 ? 0 : 2;
    const usize singleAt = log.units[0] == 2 ? 2 : 0;
    CHECK(Contains(log.assets.View().Slice(cycleAt, 2), 1));
    CHECK(Contains(log.assets.View().Slice(cycleAt, 2), 2));
    CHECK(log.assets[singleAt] == FixedId(3));
    CHECK(log.pump == ErrorCode::WrongContext);
    CHECK(log.add == ErrorCode::WrongContext);
    CHECK(log.remove == ErrorCode::WrongContext);
    CHECK(log.shutdown == ErrorCode::WrongContext);
    CHECK(log.requested && log.request == ErrorCode::None);

    // 관찰자 안에서 낸 요청이 1(과 순환 상대 2)을 새로 로드한다.
    REQUIRE(rig.Settle());
    CHECK(rig.IsLoaded(1) && rig.IsLoaded(2));

    // 관찰자 1을 해제하면 다음 통지는 관찰자 2만 받는다.
    REQUIRE(manager.RemoveDiscardObserver(first.Value()));
    CHECK(manager.RemoveDiscardObserver(first.Value()).Error() == ErrorCode::NotFound);
    log.reload = LoadTicket();
    REQUIRE(rig.Pump());
    REQUIRE(log.calls.Size() == 5);
    CHECK(log.calls[4] == 2);
    CHECK(log.units.Size() == 2);

    // Shutdown은 상주 단위가 있어도 통지하지 않는다.
    LoadTicket kept = rig.Request(3);
    REQUIRE(rig.Settle());
    REQUIRE(rig.UnitOf(3).found);
    REQUIRE(manager.Shutdown());
    CHECK(log.calls.Size() == 5);
    CHECK(manager.RemoveDiscardObserver(second.Value()));
    CHECK(manager.AddDiscardObserver(&Ignore, nullptr).Error() == ErrorCode::ShuttingDown);
    kept = LoadTicket();
}

} // namespace manager_discard_observer_tests_file
