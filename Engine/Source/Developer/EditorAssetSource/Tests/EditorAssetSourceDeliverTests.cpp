#include "EditorAssetSourceTestSupport.h"

#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <initializer_list>

// 에디터 원천 넘기기 시험이다(Docs/Design/AssetSystem 22.4절 5 "넘기기"·"AS5d3 세부"): 손 sink로
// 판정 하나하나를 본다 — 새 항목 올림·같은 항목·Held(Warning 한 번·handle Ready)·Draining
// 미룸(항목·R 쪽)·쿠킹 순번(우선순위 역전·미룸 뒤 새 판 보호 — 항목·경로 holder, 같은 항목의 순번
// 올림)·경로 충돌(Free holder remove와 복사본 전이, Held holder·Held 참조자·빠진 holder의 막힘, B
// 안 전이 제외, holder 이동, 연속 재사용, 복사본과 sink가 다른 칸, 복사본 밖 참조자, bundle
// 참조자)·AddEntries 실패·할당 실패·client 둘·놓은 client·고장 상태·거부.
using namespace rocks;

namespace editor_asset_source_deliver_tests_file {

using namespace rocks::editor_source_test;

constexpr uint64 OldId = 2940;
constexpr uint64 NewId = 2941;
constexpr uint64 PairId = 2942;
constexpr uint64 ComboId = 2943;
constexpr uint64 HeldQId = 2944;
constexpr uint64 RefId = 2945;
constexpr uint64 New2Id = 2946;
constexpr uint64 ForeignId = 2947;
constexpr uint64 MapId = 2948;
constexpr uint64 Map2Id = 2949;
constexpr StringView MapPath = "Content/Maps/Map.rasset";
constexpr StringView Map2Path = "Content/Maps/Map2.rasset";
constexpr StringView SpotPath = "Content/Spot.rasset";
constexpr StringView MovedPath = "Content/Moved.rasset";
constexpr StringView PairPath = "Content/Pair.rasset";
constexpr StringView ComboPath = "Content/Combo.rasset";
constexpr StringView RefPath = "Content/Ref.rasset";
constexpr StringView BasePathText = "Content/Base.rasset";
// 쿠킹 항목의 경로 힌트(논리 경로 — Warning 문구)다.
constexpr StringView BaseHint = "/Game/Base";
constexpr StringView SpotHint = "/Game/Spot";
constexpr StringView MovedHint = "/Game/Moved";
constexpr StringView ForeignHint = "/Game/Foreign";
constexpr StringView HeldWarningText = "changed on disk but stays loaded";
constexpr StringView PathWarningText = "is held by loaded asset";
constexpr StringView ExcludedWarningText = "which this delivery leaves out";
constexpr StringView NewerWarningText = "from a newer cook";
// 알 수 없는 Pump 일 값이다.
constexpr uint8 UnknownWork = 7;

bool HasId(Span<const AssetId> ids, uint64 id) noexcept {
    for (const AssetId asset : ids) {
        if (asset == FixedId(id)) {
            return true;
        }
    }

    return false;
}

// ids가 expected와 같은 집합이고 id 오름차순인지다.
bool SortedIds(Span<const AssetId> ids, std::initializer_list<uint64> expected) noexcept {
    if (ids.Size() != expected.size()) {
        return false;
    }

    for (const uint64 id : expected) {
        if (!HasId(ids, id)) {
            return false;
        }
    }

    for (usize at = 1; at < ids.Size(); ++at) {
        if (!GuidLess(ids[at - 1].value, ids[at].value)) {
            return false;
        }
    }

    return true;
}

bool EntryReferences(const CookedManifestEntry& entry, AssetId target) noexcept {
    for (const CookedManifestDependency& dependency : entry.dependencies) {
        if (dependency.kind == PackageDependencyKind::Hard && dependency.asset == target) {
            return true;
        }
    }

    for (const CookedManifestBundle& bundle : entry.bundles) {
        for (const AssetId member : bundle.members) {
            if (member == target) {
                return true;
            }
        }
    }

    return false;
}

// 손 sink다: 항목 표(복사), id마다 바꿀 수 있는 상태, AddEntries 호출 기록과 실패 주입. remove의
// 불변식(남는 항목이 remove id를 가리키면 InvalidArgument — 진단 MissingDependency, asset = 참조자,
// related = remove id)은 로더와 같게 본다.
class TestSink final : public AssetEntrySink {
public:
    explicit TestSink(Allocator& allocator) noexcept
        : entries(allocator), held(allocator), draining(allocator), lastAdd(allocator),
          lastRemove(allocator) {
    }

    Result<void> AddEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                            AssetDiagnostic* failure) noexcept override {
        ++addCalls;
        lastAdd.Clear();
        lastRemove.Clear();
        for (const CookedManifestEntry& entry : add) {
            (void)lastAdd.TryPushBack(entry.asset);
        }

        (void)lastRemove.TryAppend(remove);
        if (failNext != ErrorCode::None) {
            const ErrorCode error = failNext;
            failNext = ErrorCode::None;
            if (failure != nullptr) {
                *failure = failDiagnostic;
            }

            return Result<void>::Failure(error);
        }

        for (const CookedManifestEntry& entry : entries) {
            if (HasAsset(remove, entry.asset) || Adds(add, entry.asset)) {
                continue;
            }

            for (const AssetId removed : remove) {
                if (EntryReferences(entry, removed)) {
                    if (failure != nullptr) {
                        *failure = AssetDiagnostic{};
                        failure->code = AssetDiagnosticCode::MissingDependency;
                        failure->error = ErrorCode::InvalidArgument;
                        failure->asset = entry.asset;
                        failure->related = removed;
                    }

                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }
        }

        for (const AssetId removed : remove) {
            Erase(removed);
        }

        for (const CookedManifestEntry& entry : add) {
            if (!Put(entry)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    AssetEntryReplaceState EntryReplaceState(AssetId asset) const noexcept override {
        if (HasAsset(held.View(), asset)) {
            return AssetEntryReplaceState::Held;
        }

        return HasAsset(draining.View(), asset) ? AssetEntryReplaceState::Draining
                                                : AssetEntryReplaceState::Free;
    }

    const CookedManifestEntry* FindEntry(AssetId asset) const noexcept override {
        for (const CookedManifestEntry& entry : entries) {
            if (entry.asset == asset) {
                return &entry;
            }
        }

        return nullptr;
    }

    AssetId FindEntryByPathKey(StringView path) const noexcept override {
        for (const CookedManifestEntry& entry : entries) {
            if (EqualsIgnoringAsciiCase(entry.pathHint.View(), path)) {
                return entry.asset;
            }
        }

        return AssetId{};
    }

    CookedManifestEntry* Mutable(uint64 id) noexcept {
        for (CookedManifestEntry& entry : entries) {
            if (entry.asset == FixedId(id)) {
                return &entry;
            }
        }

        return nullptr;
    }

    // entry를 asset id로 바꿔 넣는다(sink 밖에서 들어온 항목 — 복사본에 없다).
    bool PutAs(const CookedManifestEntry& entry, uint64 asset, StringView path) noexcept {
        CookedManifestEntry copy(entries.GetAllocator());
        if (!CopyCookedManifestEntry(entry, copy) || !copy.pathHint.TryAssign(path)) {
            return false;
        }

        copy.asset = FixedId(asset);
        return Put(copy);
    }

    void SetState(uint64 id, AssetEntryReplaceState state) noexcept {
        Drop(held, FixedId(id));
        Drop(draining, FixedId(id));
        if (state == AssetEntryReplaceState::Held) {
            (void)held.TryPushBack(FixedId(id));
        } else if (state == AssetEntryReplaceState::Draining) {
            (void)draining.TryPushBack(FixedId(id));
        }
    }

    Array<CookedManifestEntry> entries;
    Array<AssetId> held;
    Array<AssetId> draining;
    uint32 addCalls = 0;
    Array<AssetId> lastAdd;
    Array<AssetId> lastRemove;
    ErrorCode failNext = ErrorCode::None;
    AssetDiagnostic failDiagnostic{};

private:
    static bool HasAsset(Span<const AssetId> ids, AssetId asset) noexcept {
        for (const AssetId id : ids) {
            if (id == asset) {
                return true;
            }
        }

        return false;
    }

    static bool Adds(Span<const CookedManifestEntry> add, AssetId asset) noexcept {
        for (const CookedManifestEntry& entry : add) {
            if (entry.asset == asset) {
                return true;
            }
        }

        return false;
    }

    static void Drop(Array<AssetId>& ids, AssetId asset) noexcept {
        for (usize at = 0; at < ids.Size(); ++at) {
            if (ids[at] == asset) {
                (void)ids.TryRemoveAt(at);
                return;
            }
        }
    }

    bool Put(const CookedManifestEntry& entry) noexcept {
        Erase(entry.asset);
        auto slot = entries.TryEmplaceBack(entries.GetAllocator());
        return slot && CopyCookedManifestEntry(entry, *slot.Value());
    }

    void Erase(AssetId asset) noexcept {
        for (usize at = 0; at < entries.Size(); ++at) {
            if (entries[at].asset == asset) {
                (void)entries.TryRemoveAt(at);
                return;
            }
        }
    }
};

// 시험이 만드는 TestAsset 패키지다(참조는 hardList).
struct LinkedAsset {
    RootRef<Package> package;
    ObjectHandle object;
};

bool MakeLinked(SourceScene& scene, uint64 id, LinkedAsset& out) noexcept {
    out.object = MakeAsset<TestAsset>(*scene.env.source, id, out.package);
    return !out.object.IsNull();
}

bool LinkHard(SourceScene& scene, LinkedAsset& from, const LinkedAsset& target) noexcept {
    ObjectRegistry& registry = *scene.env.source;
    return WithBorrow<TestAsset>(registry, from.object, [&](TestAsset& held) noexcept {
        return static_cast<bool>(registry.AddReference(registry.OwnerAccess(), from.object,
                                                       held.hardList, target.object));
    });
}

// relative에 asset 패키지를 쓴다(있던 파일은 바꾼다 — 색인은 부른 쪽이 Reindex).
bool Publish(SourceScene& scene, StringView relative, const LinkedAsset& asset) noexcept {
    const Array<uint8> bytes =
        Write(scene.env.allocator, *scene.env.source, asset.package.Handle(), EditorOptions());
    if (bytes.IsEmpty()) {
        return false;
    }

    scene.project.files.Remove(relative);
    return static_cast<bool>(scene.project.files.AddFile(relative, bytes.View()));
}

// Base 디스크 판을 태그 하나로 바꾼다(cookKey가 바뀐다).
bool ChangeBase(SourceScene& scene, StringView version) noexcept {
    const PackageTagInput tags[] = {{"Rocks.TestVersion", version}};
    scene.project.files.Remove(BasePathText);
    return scene.AddAsset<BaseGameAsset>(BasePathText, BaseId, tags) && scene.Reindex();
}

bool IsReady(const EditorAssetSourceClient& client, AssetPrepareHandle handle) noexcept {
    return client.Status(handle).state == AssetPrepareState::Ready;
}

bool IsWaiting(const EditorAssetSourceClient& client, AssetPrepareHandle handle) noexcept {
    const AssetPrepareStatus status = client.Status(handle);
    return status.state == AssetPrepareState::Pending && status.error == ErrorCode::None;
}

bool FailedAs(const EditorAssetSourceClient& client, AssetPrepareHandle handle, ErrorCode error,
              AssetDiagnosticCode code, uint64 asset, uint64 related) noexcept {
    const AssetPrepareStatus status = client.Status(handle);
    const AssetId relatedId = related == 0 ? AssetId{} : FixedId(related);
    return status.state == AssetPrepareState::Failed && status.error == error &&
           status.diagnostic.code == code && status.diagnostic.asset == FixedId(asset) &&
           status.diagnostic.related == relatedId;
}

EditorAssetSourceStats StatsOf(const EditorAssetSource& source) noexcept {
    EditorAssetSourceStats stats;
    CHECK(source.Describe(stats));
    return stats;
}

// 원천·client 한 벌이다.
struct DeliverRig {
    explicit DeliverRig(SourceScene& owner) noexcept : scene(owner) {
    }

    ~DeliverRig() {
        Reset();
    }

    bool Open(const EditorAssetSourceConfig& config) noexcept {
        auto made = UniquePtr<EditorAssetSource>::TryMake(scene.env.allocator);
        if (!made || !made.Value()->Initialize(config)) {
            return false;
        }

        source = Move(made.Value());
        auto created = source->CreateClient();
        if (!created) {
            return false;
        }

        client = created.Value();
        return true;
    }

    void Reset() noexcept {
        if (source == nullptr) {
            return;
        }

        if (client != nullptr) {
            source->DestroyClient(*client);
            client = nullptr;
        }

        source.Reset();
    }

    // Begin → Tick이다(실패하면 빈 handle).
    AssetPrepareHandle Cook(uint64 id, LoadPriority priority = LoadPriority::Normal) noexcept {
        auto begun = client->Begin(FixedId(id), priority);
        if (!begun || !source->Tick()) {
            return AssetPrepareHandle{};
        }

        return begun.Value();
    }

    // Begin → Tick → Pump(Deliver) → Release다(sink에 폐포를 넘겨 둔다).
    bool Deliver(TestSink& sink, uint64 id) noexcept {
        const AssetPrepareHandle handle = Cook(id);
        if (handle.generation == 0 || !client->Pump(sink, AssetPrepareWork::Deliver) ||
            !IsReady(*client, handle)) {
            return false;
        }

        client->Release(handle);
        return true;
    }

    SourceScene& scene;
    UniquePtr<EditorAssetSource> source;
    EditorAssetSourceClient* client = nullptr;
};

// 경로 충돌 장면: Old(Spot 경로)와 Pair(→ Old)를 넘긴 뒤 Old를 지우고 New가 Spot 경로를 쓴다.
struct SpotScene {
    explicit SpotScene(SourceScene& owner) noexcept : scene(owner) {
    }

    bool Seed() noexcept {
        return MakeLinked(scene, OldId, old) && MakeLinked(scene, PairId, pair) &&
               MakeLinked(scene, NewId, fresh) && LinkHard(scene, pair, old) &&
               Publish(scene, SpotPath, old) && Publish(scene, PairPath, pair) && scene.Reindex();
    }

    // Old를 지우고 New를 Spot 경로에 쓴다.
    bool Replace() noexcept {
        return Publish(scene, SpotPath, fresh) && scene.Reindex();
    }

    SourceScene& scene;
    LinkedAsset old;
    LinkedAsset pair;
    LinkedAsset fresh;
};

} // namespace editor_asset_source_deliver_tests_file

using namespace editor_asset_source_deliver_tests_file;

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
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText, BaseHint) == 1);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 1);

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
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 2);
    other.Value()->Release(second.Value());
    rig.source->DestroyClient(*other.Value());

    // 키가 같고 다른 칸만 다르면 Warning이 없다.
    sink.Mutable(BaseId)->cookKey.bytes[0] ^= 1;
    sink.Mutable(BaseId)->flags ^= 1;
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 2);

    // 다른 에셋(Hero)은 따로 기억한다(한 번).
    sink.Mutable(HeroId)->cookKey.bytes[0] ^= 1;
    sink.SetState(HeroId, AssetEntryReplaceState::Held);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 3);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 3);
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
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 0);
    sink.SetState(HeroId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain));
    CHECK(sink.addCalls == 2 && SortedIds(sink.lastAdd.View(), {HeroId}));
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 1);
    rig.client->Release(villain);

    // R 쪽: 경로 holder Old가 Draining이면 미룬다.
    REQUIRE(rig.Deliver(sink, PairId));
    REQUIRE(spot.Replace());
    sink.SetState(OldId, AssetEntryReplaceState::Draining);
    const AssetPrepareHandle fresh = rig.Cook(NewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, fresh));
    CHECK(StatsOf(*rig.source).deferredDeliveries == 3);
    const uint32 calls = sink.addCalls;
    sink.SetState(OldId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, fresh));
    CHECK(sink.addCalls == calls + 1);
    CHECK(SortedIds(sink.lastRemove.View(), {OldId, PairId}));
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
    REQUIRE(rig.Deliver(sink, PairId));
    REQUIRE(rig.Deliver(sink, RefId));
    sink.Mutable(RefId)->cookKey.bytes[0] ^= 1;
    sink.SetState(RefId, AssetEntryReplaceState::Draining);
    const AssetPrepareHandle older = rig.Cook(ComboId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, older));

    REQUIRE(spot.Replace());
    const AssetPrepareHandle newer = rig.Cook(NewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, older) && IsReady(*rig.client, newer));
    CHECK(SortedIds(sink.lastRemove.View(), {OldId, PairId}));

    sink.SetState(RefId, AssetEntryReplaceState::Free);
    logs.Clear();
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, older, ErrorCode::Busy, AssetDiagnosticCode::DuplicatePath, ComboId,
                   NewId));
    CHECK(SortedIds(sink.lastAdd.View(), {RefId}));
    CHECK(sink.lastRemove.IsEmpty());
    CHECK(sink.FindEntry(FixedId(NewId)) != nullptr);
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
    REQUIRE(rig.Deliver(sink, PairId));
    CHECK(rig.client->DeliveredEntries() == 2);
    REQUIRE(spot.Replace());
    REQUIRE(rig.Deliver(sink, NewId));
    CHECK(SortedIds(sink.lastAdd.View(), {NewId}));
    CHECK(SortedIds(sink.lastRemove.View(), {OldId, PairId}));
    CHECK(rig.client->DeliveredEntries() == 1);

    LinkedAsset second;
    REQUIRE(MakeLinked(scene, New2Id, second));
    REQUIRE(Publish(scene, SpotPath, second) && scene.Reindex());
    REQUIRE(rig.Deliver(sink, New2Id));
    CHECK(SortedIds(sink.lastRemove.View(), {NewId}));
    CHECK(rig.client->DeliveredEntries() == 1);

    // holder 이동: New2를 Moved 경로로 옮기고 New가 Spot 경로를 다시 쓴다 — 한 기록(Combo)이면
    // 충돌이 아니다.
    LinkedAsset combo;
    REQUIRE(MakeLinked(scene, ComboId, combo) && LinkHard(scene, combo, second) &&
            LinkHard(scene, combo, spot.fresh));
    REQUIRE(Publish(scene, MovedPath, second) && Publish(scene, SpotPath, spot.fresh) &&
            Publish(scene, ComboPath, combo) && scene.Reindex());
    REQUIRE(rig.Deliver(sink, ComboId));
    CHECK(SortedIds(sink.lastAdd.View(), {NewId, New2Id, ComboId}));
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
    REQUIRE(rig.Deliver(sink, PairId));
    REQUIRE(spot.Replace());
    REQUIRE(Publish(scene, RefPath, ref) && scene.Reindex());
    sink.SetState(OldId, AssetEntryReplaceState::Held);
    logs.Clear();
    auto refHandle = rig.client->Begin(FixedId(RefId), LoadPriority::Normal);
    auto newHandle = rig.client->Begin(FixedId(NewId), LoadPriority::Normal);
    REQUIRE(refHandle && newHandle && rig.source->Tick());
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, newHandle.Value(), ErrorCode::Busy,
                   AssetDiagnosticCode::DuplicatePath, NewId, OldId));
    CHECK(FailedAs(*rig.client, refHandle.Value(), ErrorCode::Busy,
                   AssetDiagnosticCode::DuplicatePath, RefId, OldId));
    CHECK(sink.addCalls == 1);
    CHECK(logs.Count(LogLevel::Warning, PathWarningText, SpotHint) == 1);
    rig.client->Release(refHandle.Value());
    rig.client->Release(newHandle.Value());

    // 참조자가 Held: blocker는 Pair다.
    sink.SetState(OldId, AssetEntryReplaceState::Free);
    sink.SetState(PairId, AssetEntryReplaceState::Held);
    const AssetPrepareHandle fresh = rig.Cook(NewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, fresh, ErrorCode::Busy, AssetDiagnosticCode::DuplicatePath, NewId,
                   PairId));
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
    REQUIRE(rig.Deliver(sink, PairId));

    LinkedAsset combo;
    REQUIRE(MakeLinked(scene, ComboId, combo) && LinkHard(scene, combo, spot.pair) &&
            LinkHard(scene, combo, spot.fresh));
    REQUIRE(Publish(scene, MovedPath, spot.old) && Publish(scene, SpotPath, spot.fresh) &&
            Publish(scene, ComboPath, combo) && scene.Reindex());
    auto comboHandle = rig.client->Begin(FixedId(ComboId), LoadPriority::Normal);
    auto pairHandle = rig.client->Begin(FixedId(PairId), LoadPriority::Normal);
    REQUIRE(comboHandle && pairHandle && rig.source->Tick());
    // Moved 경로를 쥔 다른 id(HeldQ)다.
    const CookedManifestEntry* moved = rig.source->Record().Find(FixedId(OldId));
    REQUIRE(moved != nullptr && sink.PutAs(*moved, HeldQId, moved->pathHint.View()));
    sink.SetState(HeldQId, AssetEntryReplaceState::Held);
    logs.Clear();
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, comboHandle.Value(), ErrorCode::Busy,
                   AssetDiagnosticCode::DuplicatePath, ComboId, OldId));
    CHECK(IsReady(*rig.client, pairHandle.Value()));
    CHECK(SortedIds(sink.lastAdd.View(), {PairId}));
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
    REQUIRE(rig.Deliver(sink, PairId));
    REQUIRE(spot.Replace());
    sink.Mutable(PairId)->flags ^= 1;
    const AssetPrepareHandle fresh = rig.Cook(NewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, fresh, ErrorCode::InvalidArgument,
                   AssetDiagnosticCode::MissingDependency, PairId, OldId));
    CHECK(SortedIds(sink.lastRemove.View(), {OldId}));
    CHECK(rig.client->DeliveredEntries() == 2);
    rig.client->Release(fresh);

    sink.Mutable(PairId)->flags ^= 1;
    REQUIRE(sink.PutAs(*sink.Mutable(PairId), ForeignId, ForeignHint));
    const AssetPrepareHandle again = rig.Cook(NewId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, again, ErrorCode::InvalidArgument,
                   AssetDiagnosticCode::MissingDependency, ForeignId, OldId));
    CHECK(SortedIds(sink.lastRemove.View(), {OldId, PairId}));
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
    REQUIRE(oldText.TryAppendFormat("{}", FixedId(OldId)) &&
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
    REQUIRE(rig.Deliver(sink, PairId));
    REQUIRE(rig.Deliver(sink, MapId));
    REQUIRE(sink.FindEntry(FixedId(MapId)) != nullptr &&
            !sink.FindEntry(FixedId(MapId))->bundles.IsEmpty());
    REQUIRE(spot.Replace());
    REQUIRE(rig.Deliver(sink, NewId));
    CHECK(SortedIds(sink.lastRemove.View(), {OldId, PairId, MapId}));

    // B 안 bundle 참조자의 전이 제외.
    LinkedAsset second;
    REQUIRE(MakeLinked(scene, New2Id, second));
    REQUIRE(Publish(scene, SpotPath, second) &&
            scene.AddAsset<TestAsset>(Map2Path, Map2Id, map2Tags) && scene.Reindex());
    sink.SetState(NewId, AssetEntryReplaceState::Held);
    const uint32 calls = sink.addCalls;
    const AssetPrepareHandle map2 = rig.Cook(Map2Id);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(FailedAs(*rig.client, map2, ErrorCode::Busy, AssetDiagnosticCode::DuplicatePath, Map2Id,
                   NewId));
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
                REQUIRE(Publish(scene, SpotPath, spot.old) && scene.Reindex());
            }

            DeliverRig rig(scene);
            REQUIRE(rig.Open(config));
            TestSink sink(env.allocator);
            uint64 root = VillainId;
            if (conflict) {
                REQUIRE(rig.Deliver(sink, PairId));
                REQUIRE(spot.Replace());
                root = NewId;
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
            CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 0);
            rig.client->Release(handle);
            ++planFailures;
            continue;
        }

        CHECK(IsReady(*rig.client, handle));
        CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 1);
        rig.client->Release(handle);
        REQUIRE(rig.Deliver(sink, VillainId));
        const uint32 warnings = logs.Count(LogLevel::Warning, HeldWarningText);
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
