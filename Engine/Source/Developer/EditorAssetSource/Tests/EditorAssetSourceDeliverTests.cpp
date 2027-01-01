#include "EditorAssetSourceDeliverSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 에디터 원천 넘기기 시험이다(Docs/Design/AssetSystem 22.4절 5 "넘기기"·"AS5d3 세부"): 손 sink로
// 판정 하나하나를 본다 — 새 항목 올림·같은 항목·Held(Warning 한 번·handle Ready)·Draining
// 미룸(항목·R 쪽)·쿠킹 순번(우선순위 역전·미룸 뒤 새 판 보호 — 항목·경로 holder, 같은 항목의 순번
// 올림)·경로 충돌(Free holder remove와 복사본 전이, Held holder·Held 참조자·빠진 holder의 막힘, B
// 안 전이 제외, holder 이동, 연속 재사용, 복사본과 sink가 다른 칸, 복사본 밖 참조자, bundle
// 참조자)·AddEntries 실패·할당 실패·client 둘·놓은 client·고장 상태·거부.
namespace rocks::test::editor_asset_source_deliver_tests_file {

using namespace rocks::editor_source_test;

constexpr uint64 DeliverOldId = 2940;
constexpr uint64 DeliverNewId = 2941;
constexpr uint64 DeliverPairId = 2942;
constexpr uint64 ComboId = 2943;
constexpr uint64 HeldQId = 2944;
constexpr uint64 RefId = 2945;
constexpr uint64 New2Id = 2946;
constexpr uint64 ForeignId = 2947;
constexpr uint64 MapId = 2948;
constexpr uint64 Map2Id = 2949;
constexpr StringView MapPath = "Content/Maps/Map.rasset";
constexpr StringView Map2Path = "Content/Maps/Map2.rasset";
constexpr StringView DeliverSpotPath = "Content/Spot.rasset";
constexpr StringView MovedPath = "Content/Moved.rasset";
constexpr StringView DeliverPairPath = "Content/Pair.rasset";
constexpr StringView ComboPath = "Content/Combo.rasset";
constexpr StringView RefPath = "Content/Ref.rasset";
constexpr StringView DeliverBasePathText = "Content/Base.rasset";
// 쿠킹 항목의 경로 힌트(논리 경로 — Warning 문구)다.
constexpr StringView DeliverBaseHint = "/Game/Base";
constexpr StringView SpotHint = "/Game/Spot";
constexpr StringView MovedHint = "/Game/Moved";
constexpr StringView ForeignHint = "/Game/Foreign";
constexpr StringView DeliverHeldWarningText = "changed on disk but stays loaded";
constexpr StringView PathWarningText = "is held by loaded asset";
constexpr StringView ExcludedWarningText = "which this delivery leaves out";
constexpr StringView NewerWarningText = "from a newer cook";
// 알 수 없는 Pump 일 값이다.
constexpr uint8 UnknownWork = 7;

// Base 디스크 판을 태그 하나로 바꾼다(cookKey가 바뀐다).
bool ChangeBase(SourceScene& scene, StringView version) noexcept {
    const PackageTagInput tags[] = {{"Rocks.TestVersion", version}};
    scene.project.files.Remove(DeliverBasePathText);
    return scene.AddAsset<BaseGameAsset>(DeliverBasePathText, BaseId, tags) && scene.Reindex();
}

// 경로 충돌 장면: Old(Spot 경로)와 Pair(→ Old)를 넘긴 뒤 Old를 지우고 New가 Spot 경로를 쓴다.
struct SpotScene {
    explicit SpotScene(SourceScene& owner) noexcept : scene(owner) {
    }

    bool Seed() noexcept {
        return MakeLinked(scene, DeliverOldId, old) && MakeLinked(scene, DeliverPairId, pair) &&
               MakeLinked(scene, DeliverNewId, fresh) && LinkHard(scene, pair, old) &&
               Publish(scene, DeliverSpotPath, old) && Publish(scene, DeliverPairPath, pair) &&
               scene.Reindex();
    }

    // Old를 지우고 New를 Spot 경로에 쓴다.
    bool Replace() noexcept {
        return Publish(scene, DeliverSpotPath, fresh) && scene.Reindex();
    }

    SourceScene& scene;
    LinkedAsset old;
    LinkedAsset pair;
    LinkedAsset fresh;
};

// 넘기기: 쿠킹을 마친 기록의 폐포를 한 번의 AddEntries(id 오름차순, remove 없음)로 올리고 handle은
// Ready다(복사본 3, deliveries 1). 넘긴 뒤 Pump는 아무것도 하지 않는다. 같은 판의 새 준비는 같은
// 항목이라 sink를 바꾸지 않고 Ready다. CookAndDeliver는 Tick 없이 쿠킹하고 넘긴다. 거부: 모르는
// work InvalidArgument, 다른 스레드 WrongThread.
TEST(EditorAssetSource_DeliverAddsAndReady) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-add");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    const AssetPrepareHandle villain = rig.Cook(VillainId);
    REQUIRE(villain.generation != 0);
    CHECK(IsWaiting(*rig.client, villain));
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain));
    CHECK(sink.addCalls == 1);
    CHECK(SortedIds(sink.lastAdd.View(), {BaseId, HeroId, VillainId}));
    CHECK(sink.lastRemove.IsEmpty());
    CHECK(rig.client->DeliveredEntries() == 3);
    CHECK(StatsOf(*rig.source).deliveries == 1);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(sink.addCalls == 1);
    rig.client->Release(villain);

    // 같은 판: 같은 항목이라 sink를 바꾸지 않는다.
    const AssetPrepareHandle again = rig.Cook(VillainId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, again));
    CHECK(sink.addCalls == 1);
    CHECK(StatsOf(*rig.source).deliveries == 1);
    rig.client->Release(again);

    // CookAndDeliver: Tick 없이 Pending 기록(Leaf·Hero — 같은 우선순위)을 쿠킹하고 넘긴다. 이미
    // 쿠킹한 기록(Villain)은 쿠킹하지 않고 넘긴다.
    const AssetPrepareHandle cooked = rig.Cook(VillainId);
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    auto hero = rig.client->Begin(FixedId(HeroId), LoadPriority::Normal);
    REQUIRE(leaf && hero);
    const uint64 preparations = StatsOf(*rig.source).preparations;
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver));
    CHECK(StatsOf(*rig.source).preparations == preparations + 2);
    CHECK(IsReady(*rig.client, cooked) && IsReady(*rig.client, leaf.Value()) &&
          IsReady(*rig.client, hero.Value()));
    CHECK(sink.addCalls == 2 && SortedIds(sink.lastAdd.View(), {LeafId}));
    CHECK(rig.client->DeliveredEntries() == 4);
    rig.client->Release(cooked);
    rig.client->Release(leaf.Value());
    rig.client->Release(hero.Value());

    CHECK(rig.client->Pump(sink, static_cast<AssetPrepareWork>(UnknownWork)).Error() ==
          ErrorCode::InvalidArgument);
    struct Call {
        EditorAssetSourceClient* client = nullptr;
        TestSink* sink = nullptr;
        ErrorCode error = ErrorCode::None;
    } call{rig.client, &sink};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<Call*>(context);
                    state.error =
                        state.client->Pump(*state.sink, AssetPrepareWork::Deliver).Error();
                },
                &call) == platform::ThreadStatus::Success);
    (void)thread.Join();
    CHECK(call.error == ErrorCode::WrongThread);
}

// Held: sink의 Base가 Held이고 cookKey가 다르면 빼고 Warning을 한 번 남긴다(같은 쌍 두 번째는 없음,
// 다른 client는 따로). handle 에셋이 Held면 지금 항목으로 진행해 Ready다. 키가 같고 다른 칸만 다른
// Held 항목은 Warning이 없다.
TEST(EditorAssetSource_DeliverHeldWarns) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-deliver-held");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, VillainId));
    sink.Mutable(BaseId)->cookKey.bytes[0] ^= 1;
    sink.SetState(BaseId, AssetEntryReplaceState::Held);
    logs.Clear();
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(sink.addCalls == 1);
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText, DeliverBaseHint) == 1);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 1);

    // handle 에셋이 Held: 지금 항목으로 진행한다.
    const AssetPrepareHandle base = rig.Cook(BaseId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, base));
    CHECK(sink.addCalls == 1);
    rig.client->Release(base);

    // 다른 client는 따로 기억한다.
    auto other = rig.source->CreateClient();
    REQUIRE(other);
    TestSink otherSink(env.allocator);
    auto first = other.Value()->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(first && rig.source->Tick());
    REQUIRE(other.Value()->Pump(otherSink, AssetPrepareWork::Deliver));
    other.Value()->Release(first.Value());
    otherSink.Mutable(BaseId)->cookKey.bytes[0] ^= 1;
    otherSink.SetState(BaseId, AssetEntryReplaceState::Held);
    auto second = other.Value()->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(second && rig.source->Tick());
    REQUIRE(other.Value()->Pump(otherSink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*other.Value(), second.Value()));
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 2);
    other.Value()->Release(second.Value());
    rig.source->DestroyClient(*other.Value());

    // 키가 같고 다른 칸만 다르면 Warning이 없다.
    sink.Mutable(BaseId)->cookKey.bytes[0] ^= 1;
    sink.Mutable(BaseId)->flags ^= 1;
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 2);

    // 다른 에셋(Hero)은 따로 기억한다(한 번).
    sink.Mutable(HeroId)->cookKey.bytes[0] ^= 1;
    sink.SetState(HeroId, AssetEntryReplaceState::Held);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 3);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 3);
}

// Draining: 결과 항목 쪽이면 넘기기 전체를 미룬다(sink 호출·Warning 없음, handle Pending,
// deferredDeliveries — Pump마다). 풀리면 다음 Pump가 넘긴다. R 쪽(경로 holder가 Draining)도 같다.
TEST(EditorAssetSource_DeliverDrainingDefers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-deliver-draining");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, VillainId));
    sink.Mutable(BaseId)->cookKey.bytes[0] ^= 1;
    sink.SetState(BaseId, AssetEntryReplaceState::Held);
    sink.Mutable(HeroId)->cookKey.bytes[0] ^= 1;
    sink.SetState(HeroId, AssetEntryReplaceState::Draining);
    logs.Clear();
    const AssetPrepareHandle villain = rig.Cook(VillainId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, villain));
    CHECK(sink.addCalls == 1);
    CHECK(StatsOf(*rig.source).deferredDeliveries == 2);
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 0);
    sink.SetState(HeroId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain));
    CHECK(sink.addCalls == 2 && SortedIds(sink.lastAdd.View(), {HeroId}));
    CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 1);
    rig.client->Release(villain);

    // R 쪽: 경로 holder Old가 Draining이면 미룬다.
    REQUIRE(rig.Deliver(sink, DeliverPairId));
    REQUIRE(spot.Replace());
    sink.SetState(DeliverOldId, AssetEntryReplaceState::Draining);
    const AssetPrepareHandle fresh = rig.Cook(DeliverNewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, fresh));
    CHECK(StatsOf(*rig.source).deferredDeliveries == 3);
    const uint32 calls = sink.addCalls;
    sink.SetState(DeliverOldId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, fresh));
    CHECK(sink.addCalls == calls + 1);
    CHECK(SortedIds(sink.lastRemove.View(), {DeliverOldId, DeliverPairId}));
    rig.client->Release(fresh);
}

// 쿠킹 순번: 넘기기는 쿠킹한 차례다. High 기록(Hub — Base 옛 판)이 먼저 쿠킹되고 Normal 기록
// (Villain — 저장한 새 판)이 뒤에 쿠킹되면, 넘긴 뒤 sink의 Base는 새 판이다. 옛 판 기록을 미룬 사이
// 새 판을 넘기면, 다음 Pump의 옛 판 기록은 더 새 판이 넘어간 에셋을 빼고 Ready다.
TEST(EditorAssetSource_DeliverCookOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-order");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    auto hub = rig.client->Begin(FixedId(HubId), LoadPriority::High);
    REQUIRE(villain && hub);
    REQUIRE(rig.source->Tick());
    REQUIRE(ChangeBase(scene, "2"));
    REQUIRE(rig.source->Tick());
    const ContentHash newest = rig.source->Record().Find(FixedId(BaseId))->cookKey;
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain.Value()) && IsReady(*rig.client, hub.Value()));
    CHECK(sink.addCalls == 2);
    CHECK(sink.Mutable(BaseId)->cookKey == newest);
    rig.client->Release(villain.Value());
    rig.client->Release(hub.Value());

    // 미룸 뒤 새 판 보호: Villain(옛 Base)을 미룬 사이 Hero(새 Base)를 넘긴다.
    const AssetPrepareHandle older = rig.Cook(VillainId);
    REQUIRE(ChangeBase(scene, "3"));
    const AssetPrepareHandle newer = rig.Cook(HeroId);
    const ContentHash third = rig.source->Record().Find(FixedId(BaseId))->cookKey;
    sink.Mutable(VillainId)->cookKey.bytes[0] ^= 1;
    sink.SetState(VillainId, AssetEntryReplaceState::Draining);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, older) && IsReady(*rig.client, newer));
    CHECK(sink.Mutable(BaseId)->cookKey == third);
    sink.SetState(VillainId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, older));
    CHECK(SortedIds(sink.lastAdd.View(), {VillainId}));
    CHECK(sink.Mutable(BaseId)->cookKey == third);
    rig.client->Release(older);
    rig.client->Release(newer);
}

// 우선순위 바꾸기: 뒤에 건 준비를 올리면 먼저 쿠킹한다. 내리면 남은 handle의 최댓값이다. 범위 밖
// 값은 InvalidArgument이고, 끝난 준비에는 효과가 없다.
TEST(EditorAssetSource_ClientSetPriorityReordersCook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-client-priority");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Low);
    auto villainAgain = rig.client->Begin(FixedId(VillainId), LoadPriority::Low);
    REQUIRE(leaf && villain && villainAgain);
    CHECK(rig.client->SetPriority(villain.Value(), static_cast<LoadPriority>(LoadPriorityCount))
              .Error() == ErrorCode::InvalidArgument);

    // 하나를 올렸다 내려도 다른 handle이 High로 붙잡으면 먼저 쿠킹한다.
    REQUIRE(rig.client->SetPriority(villain.Value(), LoadPriority::Critical));
    REQUIRE(rig.client->SetPriority(villainAgain.Value(), LoadPriority::High));
    REQUIRE(rig.client->SetPriority(villain.Value(), LoadPriority::Low));
    REQUIRE(rig.source->Tick());
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain.Value()) && IsReady(*rig.client, villainAgain.Value()));
    CHECK(IsWaiting(*rig.client, leaf.Value()));

    REQUIRE(rig.client->SetPriority(villain.Value(), LoadPriority::Normal));
    CHECK(IsReady(*rig.client, villain.Value()));
    REQUIRE(rig.source->Tick());
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, leaf.Value()));
    for (const AssetPrepareHandle handle : {leaf.Value(), villain.Value(), villainAgain.Value()}) {
        rig.client->Release(handle);
    }
}

// 쿠킹 순번 — 미룸 + 경로 재사용: 옛 기록(Combo → Old·Ref, Old는 Spot 경로)을 미룬 사이 새 기록이
// Spot 경로로 New를 넘기면(Old·Pair remove), 다음 Pump의 옛 기록은 New를 지우지 않는다 — Old를
// 빼고(blocker New, 새 판 Warning) Old를 가리키는 Combo도 빼며 Ref만 올린다.
TEST(EditorAssetSource_DeliverCookOrderPath) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-deliver-order-path");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    LinkedAsset ref;
    LinkedAsset combo;
    REQUIRE(MakeLinked(scene, RefId, ref) && MakeLinked(scene, ComboId, combo) &&
            LinkHard(scene, combo, spot.old) && LinkHard(scene, combo, ref));
    REQUIRE(Publish(scene, RefPath, ref) && Publish(scene, ComboPath, combo) && scene.Reindex());
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, DeliverPairId));
    REQUIRE(rig.Deliver(sink, RefId));
    sink.Mutable(RefId)->cookKey.bytes[0] ^= 1;
    sink.SetState(RefId, AssetEntryReplaceState::Draining);
    const AssetPrepareHandle older = rig.Cook(ComboId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, older));

    REQUIRE(spot.Replace());
    const AssetPrepareHandle newer = rig.Cook(DeliverNewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, older) && IsReady(*rig.client, newer));
    CHECK(SortedIds(sink.lastRemove.View(), {DeliverOldId, DeliverPairId}));

    sink.SetState(RefId, AssetEntryReplaceState::Free);
    logs.Clear();
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, older, ErrorCode::Busy, AssetDiagnosticCode::DuplicatePath, ComboId,
                   DeliverNewId));
    CHECK(SortedIds(sink.lastAdd.View(), {RefId}));
    CHECK(sink.lastRemove.IsEmpty());
    CHECK(sink.FindEntry(FixedId(DeliverNewId)) != nullptr);
    CHECK(logs.Count(LogLevel::Warning, NewerWarningText, SpotHint) == 1);
    rig.client->Release(older);
    rig.client->Release(newer);
}

// 쿠킹 순번 — 같은 항목도 순번을 올린다: Base 판 1을 넘긴 뒤 판 2 기록(Hero)을 미루고, 디스크를 판
// 1로 되돌린 기록(Villain)이 같은 항목으로 Ready가 되면, 나중에 풀린 판 2 기록은 Base를 덮지
// 않는다.
TEST(EditorAssetSource_DeliverSameRaisesOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-order-same");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(ChangeBase(scene, "1"));
    REQUIRE(rig.Deliver(sink, VillainId));
    const ContentHash first = sink.Mutable(BaseId)->cookKey;

    REQUIRE(ChangeBase(scene, "2"));
    const AssetPrepareHandle second = rig.Cook(HeroId);
    REQUIRE(!(rig.source->Record().Find(FixedId(BaseId))->cookKey == first));
    sink.SetState(BaseId, AssetEntryReplaceState::Draining);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, second));

    REQUIRE(ChangeBase(scene, "1"));
    const AssetPrepareHandle back = rig.Cook(VillainId);
    REQUIRE(rig.source->Record().Find(FixedId(BaseId))->cookKey == first);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, back) && IsWaiting(*rig.client, second));
    const uint32 calls = sink.addCalls;

    sink.SetState(BaseId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, second));
    CHECK(sink.addCalls == calls);
    CHECK(sink.Mutable(BaseId)->cookKey == first);
    rig.client->Release(second);
    rig.client->Release(back);
}

// 경로 충돌 — Free holder: 지운 Old의 경로를 New가 쓰면 Old와 복사본의 참조자 Pair를
// remove(오름차순) 하고 New를 올린다(복사본 2 → 1). 한 번 더 재사용하면(New2) 갱신된 복사본으로
// New만 remove한다. holder가 B 안에서 다른 경로로 옮기면 충돌이 아니다.
TEST(EditorAssetSource_DeliverPathRemoves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-path-free");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, DeliverPairId));
    CHECK(rig.client->DeliveredEntries() == 2);
    REQUIRE(spot.Replace());
    REQUIRE(rig.Deliver(sink, DeliverNewId));
    CHECK(SortedIds(sink.lastAdd.View(), {DeliverNewId}));
    CHECK(SortedIds(sink.lastRemove.View(), {DeliverOldId, DeliverPairId}));
    CHECK(rig.client->DeliveredEntries() == 1);

    LinkedAsset second;
    REQUIRE(MakeLinked(scene, New2Id, second));
    REQUIRE(Publish(scene, DeliverSpotPath, second) && scene.Reindex());
    REQUIRE(rig.Deliver(sink, New2Id));
    CHECK(SortedIds(sink.lastRemove.View(), {DeliverNewId}));
    CHECK(rig.client->DeliveredEntries() == 1);

    // holder 이동: New2를 Moved 경로로 옮기고 New가 Spot 경로를 다시 쓴다 — 한 기록(Combo)이면
    // 충돌이 아니다.
    LinkedAsset combo;
    REQUIRE(MakeLinked(scene, ComboId, combo) && LinkHard(scene, combo, second) &&
            LinkHard(scene, combo, spot.fresh));
    REQUIRE(Publish(scene, MovedPath, second) && Publish(scene, DeliverSpotPath, spot.fresh) &&
            Publish(scene, ComboPath, combo) && scene.Reindex());
    REQUIRE(rig.Deliver(sink, ComboId));
    CHECK(SortedIds(sink.lastAdd.View(), {DeliverNewId, New2Id, ComboId}));
    CHECK(sink.lastRemove.IsEmpty());
}

// 경로 충돌 — 막힘: holder Old가 Held면 New를 빼고(Busy·DuplicatePath·related Old, Warning), B 안
// 참조자 Ref도 전이로 뺀다(같은 blocker). Old는 Free이고 참조자 Pair가 Held면 blocker는 Pair다.
TEST(EditorAssetSource_DeliverPathBlocked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-deliver-path-held");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    LinkedAsset ref;
    REQUIRE(MakeLinked(scene, RefId, ref) && LinkHard(scene, ref, spot.fresh));
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, DeliverPairId));
    REQUIRE(spot.Replace());
    REQUIRE(Publish(scene, RefPath, ref) && scene.Reindex());
    sink.SetState(DeliverOldId, AssetEntryReplaceState::Held);
    logs.Clear();
    auto refHandle = rig.client->Begin(FixedId(RefId), LoadPriority::Normal);
    auto newHandle = rig.client->Begin(FixedId(DeliverNewId), LoadPriority::Normal);
    REQUIRE(refHandle && newHandle && rig.source->Tick());
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, newHandle.Value(), ErrorCode::Busy,
                   AssetDiagnosticCode::DuplicatePath, DeliverNewId, DeliverOldId));
    CHECK(FailedAs(*rig.client, refHandle.Value(), ErrorCode::Busy,
                   AssetDiagnosticCode::DuplicatePath, RefId, DeliverOldId));
    CHECK(sink.addCalls == 1);
    CHECK(logs.Count(LogLevel::Warning, PathWarningText, SpotHint) == 1);
    // 넘기지 못한 에셋마다 Error 하나다(AssetSystem 22.11절).
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of", "Busy") == 2);
    CHECK(logs.Count(LogLevel::Error, "") == 2);
    CHECK(rig.client->Status(newHandle.Value()).diagnostic.reported &&
          rig.client->Status(refHandle.Value()).diagnostic.reported);
    rig.client->Release(refHandle.Value());
    rig.client->Release(newHandle.Value());

    // 참조자가 Held: blocker는 Pair다.
    sink.SetState(DeliverOldId, AssetEntryReplaceState::Free);
    sink.SetState(DeliverPairId, AssetEntryReplaceState::Held);
    const AssetPrepareHandle fresh = rig.Cook(DeliverNewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, fresh, ErrorCode::Busy, AssetDiagnosticCode::DuplicatePath,
                   DeliverNewId, DeliverPairId));
    CHECK(sink.addCalls == 1);
    rig.client->Release(fresh);
}

// 경로 충돌 — 빠진 holder: Old가 Held 경로(Moved — 다른 id HeldQ가 쥠)로 옮기려다 빠지면, Old의 옛
// 경로를 쓰는 New도 빠지고(blocker Old) New를 가리키는 Combo도 빠진다. Old를 가리키는 Pair는 Old 옛
// 판에 기대어 남는다.
TEST(EditorAssetSource_DeliverPathHolderExcluded) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-deliver-path-moved");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, DeliverPairId));

    LinkedAsset combo;
    REQUIRE(MakeLinked(scene, ComboId, combo) && LinkHard(scene, combo, spot.pair) &&
            LinkHard(scene, combo, spot.fresh));
    REQUIRE(Publish(scene, MovedPath, spot.old) && Publish(scene, DeliverSpotPath, spot.fresh) &&
            Publish(scene, ComboPath, combo) && scene.Reindex());
    auto comboHandle = rig.client->Begin(FixedId(ComboId), LoadPriority::Normal);
    auto pairHandle = rig.client->Begin(FixedId(DeliverPairId), LoadPriority::Normal);
    REQUIRE(comboHandle && pairHandle && rig.source->Tick());
    // Moved 경로를 쥔 다른 id(HeldQ)다.
    const CookedManifestEntry* moved = rig.source->Record().Find(FixedId(DeliverOldId));
    REQUIRE(moved != nullptr && sink.PutAs(*moved, HeldQId, moved->pathHint.View()));
    sink.SetState(HeldQId, AssetEntryReplaceState::Held);
    logs.Clear();
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, comboHandle.Value(), ErrorCode::Busy,
                   AssetDiagnosticCode::DuplicatePath, ComboId, DeliverOldId));
    CHECK(IsReady(*rig.client, pairHandle.Value()));
    CHECK(SortedIds(sink.lastAdd.View(), {DeliverPairId}));
    CHECK(sink.lastRemove.IsEmpty());
    CHECK(logs.Count(LogLevel::Warning, PathWarningText, MovedHint) == 1);
    CHECK(logs.Count(LogLevel::Warning, ExcludedWarningText, SpotHint) == 1);
    CHECK(logs.Count(LogLevel::Warning, PathWarningText, SpotHint) == 0);
    rig.client->Release(comboHandle.Value());
    rig.client->Release(pairHandle.Value());
}

// 복사본 밖 참조자: sink의 Pair 칸이 복사본과 다르면(다른 경로가 덮음) 전이 판정에 쓰지 않는다 —
// sink AddEntries가 InvalidArgument(MissingDependency, asset Pair, related Old)로 거부하고 New는 그
// 오류로 Failed다. 복사본에 없는 항목(Foreign → Old)도 같다(한계가 조용하지 않다).
TEST(EditorAssetSource_DeliverUnknownReferrers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-path-unknown");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, DeliverPairId));
    REQUIRE(spot.Replace());
    sink.Mutable(DeliverPairId)->flags ^= 1;
    const AssetPrepareHandle fresh = rig.Cook(DeliverNewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, fresh, ErrorCode::InvalidArgument,
                   AssetDiagnosticCode::MissingDependency, DeliverPairId, DeliverOldId));
    CHECK(SortedIds(sink.lastRemove.View(), {DeliverOldId}));
    CHECK(rig.client->DeliveredEntries() == 2);
    rig.client->Release(fresh);

    sink.Mutable(DeliverPairId)->flags ^= 1;
    REQUIRE(sink.PutAs(*sink.Mutable(DeliverPairId), ForeignId, ForeignHint));
    const AssetPrepareHandle again = rig.Cook(DeliverNewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, again, ErrorCode::InvalidArgument,
                   AssetDiagnosticCode::MissingDependency, ForeignId, DeliverOldId));
    CHECK(SortedIds(sink.lastRemove.View(), {DeliverOldId, DeliverPairId}));
    rig.client->Release(again);
}

// bundle 구성원도 참조다: 복사본의 Map(bundle → Old)은 Old를 remove할 때 전이로 함께 remove된다.
// B 안 Map2(bundle → Hero·New2)는 New2가 Held holder(New)에 막혀 빠지면 같은 blocker로 빠지고, 같은
// 기록의 Hero·Base는 올라간다.
TEST(EditorAssetSource_DeliverBundleReferrers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-bundle");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    StringBuilder<64> oldText(env.allocator);
    StringBuilder<64> new2Text(env.allocator);
    StringBuilder<64> heroText(env.allocator);
    REQUIRE(oldText.TryAppendFormat("{}", FixedId(DeliverOldId)) &&
            new2Text.TryAppendFormat("{}", FixedId(New2Id)) &&
            heroText.TryAppendFormat("{}", FixedId(HeroId)));
    const PackageTagInput mapTags[] = {{"Bundle.Ui", oldText.View()}};
    const PackageTagInput map2Tags[] = {{"Bundle.Fx", heroText.View()},
                                        {"Bundle.Ui", new2Text.View()}};
    REQUIRE(scene.EnsureDirectory("Content/Maps") &&
            scene.AddAsset<TestAsset>(MapPath, MapId, mapTags) &&
            scene.AddPrimaryRule("TestAsset", "/Game/Maps/") && scene.Reindex());
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, DeliverPairId));
    REQUIRE(rig.Deliver(sink, MapId));
    REQUIRE(sink.FindEntry(FixedId(MapId)) != nullptr &&
            !sink.FindEntry(FixedId(MapId))->bundles.IsEmpty());
    REQUIRE(spot.Replace());
    REQUIRE(rig.Deliver(sink, DeliverNewId));
    CHECK(SortedIds(sink.lastRemove.View(), {DeliverOldId, DeliverPairId, MapId}));

    // B 안 bundle 참조자의 전이 제외.
    LinkedAsset second;
    REQUIRE(MakeLinked(scene, New2Id, second));
    REQUIRE(Publish(scene, DeliverSpotPath, second) &&
            scene.AddAsset<TestAsset>(Map2Path, Map2Id, map2Tags) && scene.Reindex());
    sink.SetState(DeliverNewId, AssetEntryReplaceState::Held);
    const uint32 calls = sink.addCalls;
    const AssetPrepareHandle map2 = rig.Cook(Map2Id);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, map2, ErrorCode::Busy, AssetDiagnosticCode::DuplicatePath, Map2Id,
                   DeliverNewId));
    // 같은 기록의 나머지(Hero — Soft 의존은 전이 제외 판정에 쓰지 않는다, Base)는 올라간다.
    CHECK(sink.addCalls == calls + 1 && SortedIds(sink.lastAdd.View(), {BaseId, HeroId}));
    rig.client->Release(map2);
}

// sink AddEntries 실패: 그 오류·진단으로 이 client handle만 Failed(기록은 Cooked — 다른 client의
// 넘기기는 된다), 복사본은 그대로다.
TEST(EditorAssetSource_DeliverAddFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-add-fail");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    auto other = rig.source->CreateClient();
    REQUIRE(other);
    TestSink sink(env.allocator);
    TestSink otherSink(env.allocator);
    auto mine = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    auto theirs = other.Value()->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(mine && theirs && rig.source->Tick());
    sink.failNext = ErrorCode::CorruptData;
    sink.failDiagnostic.code = AssetDiagnosticCode::CorruptPackage;
    sink.failDiagnostic.error = ErrorCode::CorruptData;
    sink.failDiagnostic.asset = FixedId(HeroId);
    sink.failDiagnostic.related = FixedId(BaseId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, mine.Value(), ErrorCode::CorruptData,
                   AssetDiagnosticCode::CorruptPackage, HeroId, BaseId));
    CHECK(rig.client->DeliveredEntries() == 0);
    CHECK(StatsOf(*rig.source).deliveries == 0 && StatsOf(*rig.source).cookedRecords == 1);
    REQUIRE(other.Value()->Pump(otherSink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*other.Value(), theirs.Value()));
    CHECK(other.Value()->DeliveredEntries() == 3);
    rig.client->Release(mine.Value());
    other.Value()->Release(theirs.Value());
    rig.source->DestroyClient(*other.Value());
}

// client 둘: 같은 기록은 각자의 sink로 넘긴다. 다른 client 기록은 이 sink로 넘어가지 않는다.
// handle을 모두 놓은 client 몫은 넘기지 않는다.
TEST(EditorAssetSource_DeliverClients) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-clients");
    REQUIRE(scene.ready);
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    auto made = rig.source->CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& other = *made.Value();
    TestSink sink(env.allocator);
    TestSink otherSink(env.allocator);
    auto mine = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    auto theirs = other.Begin(FixedId(VillainId), LoadPriority::Normal);
    auto leaf = other.Begin(FixedId(LeafId), LoadPriority::Normal);
    auto hero = other.Begin(FixedId(CycleAId), LoadPriority::Normal);
    REQUIRE(mine && theirs && leaf && hero);
    CHECK(StatsOf(*rig.source).pendingRecords == 3);
    REQUIRE(rig.source->Tick() && rig.source->Tick() && rig.source->Tick());
    other.Release(hero.Value());
    // CookAndDeliver도 다른 client handle·놓은 칸은 건너뛴다.
    const uint64 preparations = StatsOf(*rig.source).preparations;
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver));
    CHECK(StatsOf(*rig.source).preparations == preparations);
    CHECK(IsReady(*rig.client, mine.Value()));
    CHECK(IsWaiting(other, theirs.Value()) && IsWaiting(other, leaf.Value()));
    CHECK(sink.addCalls == 1 && SortedIds(sink.lastAdd.View(), {BaseId, HeroId, VillainId}));
    REQUIRE(other.Pump(otherSink, AssetPrepareWork::Deliver));
    CHECK(IsReady(other, theirs.Value()) && IsReady(other, leaf.Value()));
    CHECK(otherSink.addCalls == 2 && other.DeliveredEntries() == 4);
    CHECK(otherSink.FindEntry(FixedId(CycleAId)) == nullptr);
    rig.client->Release(mine.Value());
    other.Release(theirs.Value());
    other.Release(leaf.Value());
    rig.source->DestroyClient(other);
}

// 할당 실패: 넘기기의 모든 할당 지점(판정 임시·R·복사·복사본 용량)에서 이 client handle만
// OutOfMemory(진단 None, asset = 기록 뿌리)이고 sink 호출은 없다. 지나면 넘긴다. Held Warning
// 기억이 실패하면 Ready이고 다음 넘기기에서 Warning이 다시 나온다.
TEST(EditorAssetSource_DeliverAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-deliver-oom");
    REQUIRE(scene.ready);
    SpotScene spot(scene);
    REQUIRE(spot.Seed());
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;

    // 일반 넘기기와 경로 충돌(R·전이) 넘기기다.
    for (const bool conflict : {false, true}) {
        uint32 failures = 0;
        bool done = false;
        for (uint64 attempt = 1; !done; ++attempt) {
            REQUIRE(attempt < 1000);
            if (conflict) {
                REQUIRE(Publish(scene, DeliverSpotPath, spot.old) && scene.Reindex());
            }

            DeliverRig rig(scene);
            REQUIRE(rig.Open(config));
            TestSink sink(env.allocator);
            uint64 root = VillainId;
            if (conflict) {
                REQUIRE(rig.Deliver(sink, DeliverPairId));
                REQUIRE(spot.Replace());
                root = DeliverNewId;
            }

            const AssetPrepareHandle handle = rig.Cook(root);
            REQUIRE(handle.generation != 0);
            const uint32 calls = sink.addCalls;
            failing.FailOnAttempt(attempt);
            REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
            const bool injected = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (rig.client->Status(handle).state == AssetPrepareState::Failed) {
                CHECK(injected);
                CHECK(FailedAs(*rig.client, handle, ErrorCode::OutOfMemory,
                               AssetDiagnosticCode::None, root, 0));
                CHECK(sink.addCalls == calls);
                ++failures;
            } else {
                CHECK(IsReady(*rig.client, handle));
                CHECK(sink.addCalls == calls + 1);
                CHECK(!injected);
                done = true;
            }

            rig.client->Release(handle);
        }

        CHECK(failures > 0);
    }

    // Held Warning 기억 실패: Ready이고 다음 넘기기에서 Warning이 다시 나온다.
    uint32 planFailures = 0;
    uint32 repeats = 0;
    bool done = false;
    for (uint64 attempt = 1; !done; ++attempt) {
        REQUIRE(attempt < 1000);
        DeliverRig rig(scene);
        REQUIRE(rig.Open(config));
        TestSink sink(env.allocator);
        REQUIRE(rig.Deliver(sink, VillainId));
        sink.Mutable(BaseId)->cookKey.bytes[0] ^= 1;
        sink.SetState(BaseId, AssetEntryReplaceState::Held);
        const AssetPrepareHandle handle = rig.Cook(VillainId);
        logs.Clear();
        failing.FailOnAttempt(attempt);
        REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
        const bool injected = failing.Attempts() >= attempt;
        failing.DisableFailure();
        // 판정 임시 메모리 실패는 Warning 전이다(OutOfMemory).
        if (rig.client->Status(handle).state == AssetPrepareState::Failed) {
            CHECK(injected);
            CHECK(FailedAs(*rig.client, handle, ErrorCode::OutOfMemory, AssetDiagnosticCode::None,
                           VillainId, 0));
            CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 0);
            rig.client->Release(handle);
            ++planFailures;
            continue;
        }

        CHECK(IsReady(*rig.client, handle));
        CHECK(logs.Count(LogLevel::Warning, DeliverHeldWarningText) == 1);
        rig.client->Release(handle);
        REQUIRE(rig.Deliver(sink, VillainId));
        const uint32 warnings = logs.Count(LogLevel::Warning, DeliverHeldWarningText);
        CHECK(warnings == (injected ? 2u : 1u));
        repeats += injected ? 1 : 0;
        done = !injected;
    }

    CHECK(planFailures > 0);
    CHECK(repeats > 0);
}

// 고장 상태: 고장 전에 쿠킹을 마친 기록(Leaf)은 CookAndDeliver도 넘긴 뒤 고장 오류를 돌려준다
// (도착 경로와 상관없이 같은 결과). 고장 처리에서 Failed가 된 Pending 기록의 handle은 그 오류다.
// Deliver도 된다.
TEST(EditorAssetSource_DeliverBrokenSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-deliver-broken");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    bool broken = false;
    for (uint64 attempt = 1; !broken; ++attempt) {
        REQUIRE(attempt < 100000);
        scene.project.files.Remove(SourceRecord);
        DeliverRig rig(scene);
        REQUIRE(rig.Open(config));
        TestSink sink(env.allocator);
        const AssetPrepareHandle leaf = rig.Cook(LeafId);
        REQUIRE(leaf.generation != 0);
        auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
        REQUIRE(villain);
        failing.FailFromAttempt(attempt);
        const Result<void> ticked = rig.source->Tick();
        failing.DisableFailure();
        if (ticked) {
            rig.client->Release(leaf);
            rig.client->Release(villain.Value());
            continue;
        }

        broken = true;
        CHECK(FailedAs(*rig.client, villain.Value(), ErrorCode::OutOfMemory,
                       AssetDiagnosticCode::None, VillainId, 0));
        CHECK(IsWaiting(*rig.client, leaf));
        CHECK(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver).Error() ==
              ErrorCode::OutOfMemory);
        CHECK(IsReady(*rig.client, leaf));
        CHECK(sink.addCalls == 1 && SortedIds(sink.lastAdd.View(), {LeafId}));
        CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
        CHECK(sink.addCalls == 1);
        rig.client->Release(leaf);
        rig.client->Release(villain.Value());
    }
}

} // namespace rocks::test::editor_asset_source_deliver_tests_file
