#include "PrefabResolveTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Platform/Thread.h>
#include <World/LevelExpandedReference.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <string.h>

// 조회 길 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.26절 PF6c3):
// GetPrefabArchetypeById가 구성 칸 있는 prefab을 걷고 펼쳐 안쪽 원형까지 캐시에 넣고, 펼치기 실패를
// 뿌리 키로 기억하며(안쪽을 고치면 풀림), 해석 진단 Warning을 해석 한 번에 한 번만 남기고, 모은
// 입력만으로 다른 스레드에서 펼친 결과가 Game 스레드 조회와 같다.
using namespace rocks;
using world_fixture::PrefabLinkActor;

namespace prefab_lookup_tests_file {

using namespace rocks::prefab_resolve_test_support;

namespace {

// 이 파일의 prefab id다.
constexpr uint64 LookupLeft = 6601;
constexpr uint64 LookupRoot = 6602;
constexpr uint64 FailHolder = 6603;
constexpr uint64 FailRoot = 6604;
constexpr uint64 IssueHolder = 6605;
constexpr uint64 WorkerHolder = 6606;
// 저장한 crew(빈 배열)의 범위 밖 index다.
constexpr uint32 OutOfRangeSlot = 1;
// 펼침에 없는 대상 NodeGuid다(지운 대상 진단).
constexpr Guid AbsentNode{0x4c4f4f4bull, 0xA0};
// holder(본문 link + 잎 중첩)를 중첩한 뿌리의 펼친 노드 수다.
constexpr usize HolderNodes = 2;

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

// 본문 PrefabLinkActor 하나를 저장한 holder를 만들고 잎(LeafFirst) 중첩 FirstInstance를 더한다.
bool LinkHolder(ResolveScene& scene, uint64 id) noexcept {
    SpawnParams params;
    params.level = scene.level;
    auto actor = scene.world->SpawnActor<PrefabLinkActor>(params);
    if (!actor || !scene.Empty(id)) {
        return false;
    }

    const ObjectHandle roots[] = {actor.Value()};
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.world,
                      MakePrefabBodySaveInput(roots), FixedId(id))
               .IsOk() &&
           scene.AddNested(id, LeafFirst, FirstInstance);
}

// holder 본문(referrer 0)의 field 자리에서 잎 중첩의 node를 가리키는 행을 더한다.
bool AddRow(ResolveScene& scene, uint64 id, Guid field, bool indexed, uint32 index,
            Guid node) noexcept {
    PrefabAsset* asset = scene.Mutable(id);
    if (asset == nullptr) {
        return false;
    }

    PrefabCrossReference row(asset->crossReferences.GetAllocator());
    LevelExpandedReferenceStep step;
    step.field = field;
    step.indexed = indexed;
    step.index = index;
    row.target.node = node;
    if (!row.path.TryPushBack(step) || !row.target.instancePath.TryPushBack(FirstInstance)) {
        return false;
    }

    scene.Touch(*asset);
    return asset->crossReferences.TryPushBack(Move(row)).IsOk();
}

// 잎의 본문 노드 NodeGuid다.
Guid LeafNode(ResolveScene& scene) noexcept {
    PrefabAsset* leaf = scene.Mutable(LeafFirst);
    return leaf != nullptr && leaf->nodeInfo.Size() == 1 ? leaf->nodeInfo[0].node : Guid{};
}

Result<SharedPtr<const PrefabArchetype>> Lookup(ResolveScene& scene, PrefabArchetypeCache& cache,
                                                uint64 id, AssetDiagnostic* failure = nullptr,
                                                Counting* counting = nullptr) noexcept {
    PrefabResolveSources sources = scene.EditorSources(cache);
    if (counting != nullptr) {
        counting->inner = sources;
        sources = counting->Sources();
    }

    return GetPrefabArchetypeById(cache, sources, scene.env.allocator, scene.env.types,
                                  ClassDefaultsConfiguration::Editor, FixedId(id), failure);
}

// 메시지에 needle이 든 로그 수를 센다.
class NeedleCounter final : public RuntimeLogSink {
public:
    explicit NeedleCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 count = 0;
};

// 시험 하나 동안 로그를 NeedleCounter로 모은다.
struct LogCount {
    explicit LogCount(const char* needle) noexcept
        : counter(needle), logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    NeedleCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 다른 스레드의 펼치기 일감이다.
struct WorkerJob {
    Allocator* allocator = nullptr;
    TypeRegistry* types = nullptr;
    PrefabResolveInput* input = nullptr;
    PrefabResolveOutput* out = nullptr;
    ErrorCode error = ErrorCode::None;
};

bool SameArchetype(const PrefabArchetype& left, const PrefabArchetype& right) noexcept {
    // 시험 원형은 그래프 하나 이하다.
    const Span<const uint8> leftBody =
        left.Graphs().IsEmpty() ? Span<const uint8>() : left.Graphs()[0].body.View();
    const Span<const uint8> rightBody =
        right.Graphs().IsEmpty() ? Span<const uint8>() : right.Graphs()[0].body.View();
    const Span<const PrefabNodeInfo> leftNodes = left.NodeInfo();
    const Span<const PrefabNodeInfo> rightNodes = right.NodeInfo();
    if (leftBody.Size() != rightBody.Size() || leftNodes.Size() != rightNodes.Size() ||
        !(left.ResolvedRevision() == right.ResolvedRevision()) || left.Asset() != right.Asset() ||
        left.NodeCount() != right.NodeCount()) {
        return false;
    }

    for (usize index = 0; index < leftNodes.Size(); ++index) {
        if (leftNodes[index].node != rightNodes[index].node ||
            leftNodes[index].kind != rightNodes[index].kind ||
            leftNodes[index].subobject != rightNodes[index].subobject) {
            return false;
        }
    }

    return leftBody.IsEmpty() || memcmp(leftBody.Data(), rightBody.Data(), leftBody.Size()) == 0;
}

} // namespace

// 뿌리 조회가 안쪽 원형(왼·잎)도 캐시에 넣는다: 안쪽을 따로 조회하면 해석 없이 그 원형(같은
// 포인터)이고, 편집기 배치 공급도 같은 뿌리 원형을 준다.
TEST(PrefabResolve_LookupCachesInnerArchetypes) {
    ResolveScene scene("prefab-lookup-inner");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(LookupLeft));
    REQUIRE(scene.AddNested(LookupLeft, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(LookupRoot));
    REQUIRE(scene.AddNested(LookupRoot, LookupLeft, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    AssetDiagnostic failure;
    auto root = Lookup(scene, cache, LookupRoot, &failure);
    REQUIRE(root);
    CHECK(root.Value()->NodeCount() == 1);
    CHECK(cache.Size() == 3);

    const ContentHash leftKey = scene.RootKey(cache, LookupLeft);
    const SharedPtr<const PrefabArchetype> cached = cache.Find(FixedId(LookupLeft), leftKey);
    REQUIRE(cached);
    auto left = Lookup(scene, cache, LookupLeft, &failure);
    REQUIRE(left);
    CHECK(left.Value().Get() == cached.Get());
    CHECK(cache.Size() == 3);

    // 다시 조회한 뿌리도, 배치 공급의 원형도 같은 뿌리 원형이다.
    auto again = Lookup(scene, cache, LookupRoot);
    REQUIRE(again);
    CHECK(again.Value().Get() == root.Value().Get());
    auto placed = MakePrefabPlacementArchetypes(scene.source)
                      .resolve(FixedId(LookupRoot), &failure, &scene.source);
    REQUIRE(placed);
    CHECK(placed.Value().archetype.Get() == root.Value().Get());
}

// 안쪽 holder의 펼치기 실패(범위 밖 crew index — CorruptData, asset = holder)는 뿌리 (AssetId, 뿌리
// 키)로 기억한다: 다시 조회하면 해석 없이 기억한 실패(asset = 뿌리)다. holder를 고치면 뿌리 키가
// 바뀌어 조회가 성공한다.
TEST(PrefabResolve_InnerFailureRememberedUnderRootKey) {
    ResolveScene scene("prefab-lookup-failure");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(LinkHolder(scene, FailHolder));
    REQUIRE(AddRow(scene, FailHolder, FieldOf<PrefabLinkActor>("crew"), true, OutOfRangeSlot,
                   LeafNode(scene)));
    REQUIRE(scene.Empty(FailRoot));
    REQUIRE(scene.AddNested(FailRoot, FailHolder, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    AssetDiagnostic failure;
    auto first = Lookup(scene, cache, FailRoot, &failure);
    REQUIRE(!first);
    CHECK(first.Error() == ErrorCode::CorruptData);
    CHECK(failure.error == ErrorCode::CorruptData);
    CHECK(failure.asset == FixedId(FailHolder));

    ContentHash rootKey;
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        rootKey = scene.RootKey(fresh, FailRoot);
    }

    CHECK(cache.FindFailure(FixedId(FailRoot), rootKey) == ErrorCode::CorruptData);
    // 기억한 실패는 모으기 실패 Error 로그를 남기지 않는다(첫 해석이 남겼다).
    LogCount collectLogs("could not be collected");
    REQUIRE(collectLogs.started);
    auto remembered = Lookup(scene, cache, FailRoot, &failure);
    REQUIRE(!remembered);
    CHECK(remembered.Error() == ErrorCode::CorruptData);
    CHECK(failure.asset == FixedId(FailRoot));
    CHECK(collectLogs.Count() == 0);

    // 고치기: 행을 지우고 저장을 흉내 낸다(holder 키 → 뿌리 키가 바뀐다).
    PrefabAsset* holder = scene.Mutable(FailHolder);
    REQUIRE(holder != nullptr);
    holder->crossReferences.Clear();
    scene.Touch(*holder);
    auto fixed = Lookup(scene, cache, FailRoot, &failure);
    REQUIRE(fixed);
    CHECK(fixed.Value()->NodeCount() == HolderNodes);
    CHECK(!(fixed.Value()->ResolvedRevision() == rootKey));
}

// 해석 진단 Warning은 해석 한 번에 한 줄이다: 지운 대상 행을 가진 holder를 조회 길로 두 번, 배치
// 공급으로 한 번 구해도 Warning은 하나이고 원형 진단도 하나다.
TEST(PrefabResolve_IssuesLoggedOncePerResolve) {
    LogCount logs("reported PrefabReferenceToRemovedNode");
    REQUIRE(logs.started);
    ResolveScene scene("prefab-lookup-issues");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(LinkHolder(scene, IssueHolder));
    REQUIRE(AddRow(scene, IssueHolder, FieldOf<PrefabLinkActor>("strong"), false, 0, AbsentNode));

    PrefabArchetypeCache cache(scene.env.allocator);
    auto first = Lookup(scene, cache, IssueHolder);
    REQUIRE(first);
    auto second = Lookup(scene, cache, IssueHolder);
    REQUIRE(second);
    CHECK(second.Value().Get() == first.Value().Get());
    AssetDiagnostic failure;
    auto placed = MakePrefabPlacementArchetypes(scene.source)
                      .resolve(FixedId(IssueHolder), &failure, &scene.source);
    REQUIRE(placed);
    CHECK(placed.Value().archetype.Get() == first.Value().Get());

    const Span<const PrefabArchetypeIssue> issues = first.Value()->ResolveIssues();
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].issue.code == AssetDiagnosticCode::PrefabReferenceToRemovedNode);
    CHECK(issues[0].issue.kind == PrefabOverrideEntryKind::CrossReference);
    CHECK(logs.Count() == 1);
}

// worker 계약: 입력을 모은 뒤 잎 패키지를 닫고 다른 스레드에서 펼쳐도(입력 byte와 types만 쓴다)
// 새 캐시의 Game 스레드 조회와 본문 byte·노드 정보·키·노드 수가 같다. 시험 allocator는
// SystemAllocator(thread-safe)이고 끝은 join으로 기다린다.
TEST(PrefabResolve_WorkerUsesCopiedBytesOnly) {
    ResolveScene scene("prefab-lookup-worker");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(LinkHolder(scene, WorkerHolder));
    REQUIRE(
        AddRow(scene, WorkerHolder, FieldOf<PrefabLinkActor>("strong"), false, 0, LeafNode(scene)));

    PrefabResolveInput input(scene.env.allocator);
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, WorkerHolder, input));
    }

    REQUIRE(scene.set->Close(FixedId(LeafFirst)));
    REQUIRE(scene.set->Find(FixedId(LeafFirst)) == nullptr);

    PrefabResolveOutput out(scene.env.allocator);
    WorkerJob job{&scene.env.allocator, &scene.env.types, &input, &out};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& work = *static_cast<WorkerJob*>(context);
                    auto made = ResolvePrefabResolveInput(*work.allocator, *work.types,
                                                          ClassDefaultsConfiguration::Editor,
                                                          Move(*work.input), *work.out);
                    work.error = made ? ErrorCode::None : made.Error();
                },
                &job) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    REQUIRE(job.error == ErrorCode::None);
    REQUIRE(out.root);

    PrefabArchetypeCache game(scene.env.allocator);
    auto looked = Lookup(scene, game, WorkerHolder);
    REQUIRE(looked);
    CHECK(looked.Value().Get() != out.root.Get());
    CHECK(looked.Value()->NodeCount() == HolderNodes);
    CHECK(SameArchetype(*out.root, *looked.Value()));
}

} // namespace prefab_lookup_tests_file
