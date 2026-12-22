#include "../../AssetCooker/Tests/DeclaredReferenceProcessor.h"
#include "../../AssetDatabase/Tests/DerivedTestGenerator.h"
#include "EditorAssetSourceManagerSupport.h"
#include "EditorAssetSourceThreadSupport.h"

#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAssetRecipes.h>
#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 에디터 소스의 저장하지 않은 파생 에셋 시험이다(Docs/Design/AssetSystem 23.7절): 준비와 넘기기,
// 사용자 수, 놓는 순서, 오류, 다시 켜기, 색인 변화, 할당 실패, AssetManager 로드. 준비 방식에 따라
// 달라질 수 있는 것은 Inline과 Thread 둘 다로 돈다.
namespace rocks::test::editor_asset_source_derived_tests_file {

using namespace rocks::editor_source_test;
using cook_test::DeclaredReferenceProcessor;
using editor_set_test::AddTaggedAsset;
using editor_set_test::DerivedTestGenerator;
using editor_set_test::DerivedTestId;
using editor_set_test::DerivedTestName;
using editor_set_test::DerivedTestTagKey;
using editor_set_test::DerivedTestTagValue;

namespace {

constexpr uint64 DeclaringLevelId = 2860;
constexpr StringView DeclaringLevelPath = "Content/Declaring.rasset";
constexpr ContextId DerivedManagerContext{0x4445524d414e4147ull, 4};
constexpr uint64 MaxAcquireAttempts = 256;
constexpr EditorPrepareMode BothModes[] = {EditorPrepareMode::Inline, EditorPrepareMode::Thread};

DerivedAssetRecipeView LeafRecipe(StringView value) noexcept {
    return DerivedAssetRecipeView{DerivedTestName, FixedId(LeafId), value};
}

// 시험 생성기를 등록한 소스 장면이다.
struct DerivedSourceScene {
    DerivedSourceScene(AssetEnv& env, const char* tag, EditorPrepareMode prepareMode) noexcept
        : thread(env, tag), table(env.allocator, env.types, processor), mode(prepareMode) {
        ready = thread.scene.ready && table.AddDerivedGenerator(generator);
    }

    EditorAssetSourceConfig Config() noexcept {
        EditorAssetSourceConfig config = thread.ConfigFor(mode);
        config.processors = &table;
        return config;
    }

    // Leaf|value를 선언한 레벨을 더하고 색인을 다시 만든다.
    bool AddLevel(StringView value) noexcept {
        AssetEnv& env = thread.scene.env;
        const String text = DerivedTestTagValue(env.allocator, LeafId, value);
        const PackageTagInput tags[] = {{DerivedTestTagKey, text.View()}};
        return AddTaggedAsset(env.allocator, *env.source, thread.scene.project.files,
                              DeclaringLevelPath, FixedId(DeclaringLevelId), tags) &&
               thread.Reindex();
    }

    AssetIndex& Index() noexcept {
        return thread.scene.project.index;
    }

    ThreadScene thread;
    DerivedTestGenerator generator;
    DeclaredReferenceProcessor processor;
    CookProcessorTable table;
    EditorPrepareMode mode;
    bool ready = false;
};

// 소스와 client 한 벌이다(listener가 있으면 client보다 먼저 붙인다).
struct DerivedSourceRig {
    explicit DerivedSourceRig(Allocator& owner) noexcept : allocator(owner) {
    }

    ~DerivedSourceRig() {
        Close();
    }

    bool Open(const EditorAssetSourceConfig& config,
              EditorAssetSourceListener* listener = nullptr) noexcept {
        auto made = UniquePtr<EditorAssetSource>::TryMake(allocator);
        if (!made || !made.Value()->Initialize(config)) {
            return false;
        }

        source = Move(made.Value());
        if (listener != nullptr) {
            auto added = source->AddListener(*listener);
            if (!added) {
                return false;
            }

            token = added.Value();
        }

        auto created = source->CreateClient();
        client = created ? created.Value() : nullptr;
        return client != nullptr;
    }

    void Close() noexcept {
        if (source == nullptr) {
            return;
        }

        if (client != nullptr) {
            source->DestroyClient(*client);
            client = nullptr;
        }

        if (token.generation != 0) {
            source->RemoveListener(token);
            token = {};
        }

        source.Reset();
    }

    // 준비를 시작하고 끝까지 돌려 sink로 넘긴 뒤 놓는다.
    bool Deliver(TestSink& sink, AssetId id) noexcept {
        auto begun = client->Begin(id, LoadPriority::Normal);
        if (!begun) {
            return false;
        }

        const bool delivered = Finish(sink, begun.Value());
        client->Release(begun.Value());
        return delivered;
    }

    bool Finish(TestSink& sink, AssetPrepareHandle handle) noexcept {
        return source->Tick() && HarvestThreadJob(*source) &&
               client->Pump(sink, AssetPrepareWork::Deliver) && IsReady(*client, handle);
    }

    // id를 준비할 수 있는가다(시작만 하고 놓는다).
    ErrorCode BeginError(AssetId id) noexcept {
        auto begun = client->Begin(id, LoadPriority::Normal);
        if (!begun) {
            return begun.Error();
        }

        client->Release(begun.Value());
        return ErrorCode::None;
    }

    Result<DerivedAssetUse> Acquire(StringView value) noexcept {
        return client->DerivedRecipes()->Acquire(LeafRecipe(value));
    }

    Allocator& allocator;
    UniquePtr<EditorAssetSource> source;
    EditorAssetSourceClient* client = nullptr;
    EditorAssetSourceListenerToken token{};
};

void CheckUses(const EditorAssetSource& source, usize recipes, usize uses) noexcept {
    const EditorAssetSourceStats stats = StatsOf(source);
    CHECK(stats.derivedRecipes == recipes && stats.derivedUses == uses);
}

void CheckLastCook(const EditorAssetSource& source, uint64 cooked, uint64 reused) noexcept {
    const EditorAssetSourceStats stats = StatsOf(source);
    CHECK(stats.lastCooked == cooked && stats.lastReused == reused);
}

} // namespace

// Acquire 바로 뒤에 준비할 수 있고, 놓으면 다음 요청부터 없는 에셋이다.
TEST(EditorAssetSourceDerived_PreparesUnsavedRecipe) {
    for (const EditorPrepareMode mode : BothModes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedSourceScene scene(env, "source-derived-prepare", mode);
        REQUIRE(scene.ready);
        DerivedSourceRig rig(env.allocator);
        REQUIRE(rig.Open(scene.Config()));
        const AssetId derived = DerivedTestId(LeafId, "1");
        CHECK(rig.BeginError(derived) == ErrorCode::NotFound);

        auto use = rig.Acquire("1");
        REQUIRE(use);
        CHECK(use.Value().IsValid() && use.Value().Id() == derived);
        CheckUses(*rig.source, 1, 1);
        TestSink sink(env.allocator);
        REQUIRE(rig.Deliver(sink, derived));
        CheckLastCook(*rig.source, 2, 0);
        CHECK(scene.generator.builds == 1);
        const CookedManifestEntry* entry = sink.FindEntry(derived);
        REQUIRE(entry != nullptr);
        CHECK(EntryReferences(*entry, FixedId(LeafId)));

        use.Value().Reset();
        CHECK(!use.Value().IsValid() && use.Value().Id().IsNull());
        CHECK(rig.BeginError(derived) == ErrorCode::NotFound);
        CheckUses(*rig.source, 0, 0);
    }
}

// 같은 레시피를 둘이 쓰면(World 둘) 하나가 놓아도 남는다.
TEST(EditorAssetSourceDerived_CountsUsers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedSourceScene scene(env, "source-derived-users", EditorPrepareMode::Inline);
    REQUIRE(scene.ready);
    DerivedSourceRig rig(env.allocator);
    REQUIRE(rig.Open(scene.Config()));
    auto other = rig.source->CreateClient();
    REQUIRE(other);
    CHECK(other.Value()->DerivedRecipes() == rig.client->DerivedRecipes());
    const AssetId derived = DerivedTestId(LeafId, "1");
    {
        auto first = rig.Acquire("1");
        auto second = other.Value()->DerivedRecipes()->Acquire(LeafRecipe("1"));
        auto third = rig.Acquire("2");
        REQUIRE(first && second && third);
        CheckUses(*rig.source, 2, 3);
        first.Value().Reset();
        CHECK(rig.BeginError(derived) == ErrorCode::None);
        CheckUses(*rig.source, 2, 2);

        // 이동하면 사용 수는 그대로다.
        DerivedAssetUse moved = Move(second.Value());
        CHECK(moved.Id() == derived && !second.Value().IsValid());
        CheckUses(*rig.source, 2, 2);
    }

    CHECK(rig.BeginError(derived) == ErrorCode::NotFound);
    CheckUses(*rig.source, 0, 0);
    rig.source->DestroyClient(*other.Value());
}

// 준비가 끝나기 전에 사용을 먼저 놓아도 그 준비는 끝까지 간다.
TEST(EditorAssetSourceDerived_UseReleasedBeforeRequest) {
    for (const EditorPrepareMode mode : BothModes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedSourceScene scene(env, "source-derived-order", mode);
        REQUIRE(scene.ready);
        DerivedSourceRig rig(env.allocator);
        REQUIRE(rig.Open(scene.Config()));
        const AssetId derived = DerivedTestId(LeafId, "1");
        auto use = rig.Acquire("1");
        REQUIRE(use);
        auto begun = rig.client->Begin(derived, LoadPriority::Normal);
        REQUIRE(begun);
        use.Value().Reset();
        // 다른 Begin이 색인을 맞춰도 준비 handle이 있는 레시피는 남는다.
        CHECK(rig.BeginError(FixedId(LeafId)) == ErrorCode::None);
        CheckUses(*rig.source, 1, 0);
        TestSink sink(env.allocator);
        CHECK(rig.Finish(sink, begun.Value()));
        CHECK(sink.FindEntry(derived) != nullptr);

        rig.client->Release(begun.Value());
        CHECK(rig.BeginError(derived) == ErrorCode::NotFound);
        CheckUses(*rig.source, 0, 0);
    }
}

// Acquire의 오류는 목록과 색인을 바꾸지 않는다.
TEST(EditorAssetSourceDerived_AcquireErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedSourceScene scene(env, "source-derived-errors", EditorPrepareMode::Inline);
    REQUIRE(scene.ready);
    REQUIRE(AddTaggedAsset(env.allocator, *env.source, scene.thread.scene.project.files,
                           "Content/Taken.rasset", DerivedTestId(LeafId, "7"), {}));
    REQUIRE(scene.thread.Reindex());
    DerivedSourceRig rig(env.allocator);
    REQUIRE(rig.Open(scene.Config()));
    DerivedAssetRecipes& recipes = *rig.client->DerivedRecipes();
    const uint64 revision = scene.Index().DerivedRevision();
    CHECK(rig.Acquire("x").Error() == ErrorCode::InvalidArgument);
    CHECK(rig.Acquire("7").Error() == ErrorCode::AlreadyExists);
    CHECK(recipes.Acquire({"Unregistered", FixedId(LeafId), "1"}).Error() == ErrorCode::NotFound);
    CHECK(recipes.Acquire({"", FixedId(LeafId), "1"}).Error() == ErrorCode::InvalidArgument);
    CHECK(recipes.Acquire({DerivedTestName, AssetId{}, "1"}).Error() == ErrorCode::InvalidArgument);

    struct Call {
        DerivedAssetRecipes* recipes = nullptr;
        ErrorCode error = ErrorCode::None;
    };
    Call call{&recipes};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<Call*>(context);
                    state.error = state.recipes->Acquire(LeafRecipe("1")).Error();
                },
                &call) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(call.error == ErrorCode::WrongThread);
    CheckUses(*rig.source, 0, 0);
    CHECK(scene.Index().DerivedRevision() == revision);
}

// OnPrepared에서 파생 패키지를 열 수 있다(셰이더 묶음을 다시 만드는 listener가 쓴다). 레시피를 새로
// 쓰지는 못한다.
class DerivedOpeningListener final : public EditorAssetSourceListener {
public:
    void OnPrepared(const CookArtifactRequest& request) noexcept override {
        opened = request.editorPackages->Open(asset).IsOk();
        acquireError = recipes->Acquire(LeafRecipe("3")).Error();
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const>) noexcept override {
    }

    DerivedAssetRecipes* recipes = nullptr;
    AssetId asset{};
    bool opened = false;
    ErrorCode acquireError = ErrorCode::None;
};

TEST(EditorAssetSourceDerived_ListenerOpensDerivedPackage) {
    for (const EditorPrepareMode mode : BothModes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedSourceScene scene(env, "source-derived-listener", mode);
        REQUIRE(scene.ready);
        DerivedOpeningListener listener;
        DerivedSourceRig rig(env.allocator);
        REQUIRE(rig.Open(scene.Config(), &listener));
        listener.recipes = rig.client->DerivedRecipes();
        listener.asset = DerivedTestId(LeafId, "1");
        auto use = rig.Acquire("1");
        REQUIRE(use);
        TestSink sink(env.allocator);
        CHECK(rig.Deliver(sink, listener.asset));
        CHECK(listener.opened);
        CHECK(
            listener.acquireError ==
            (mode == EditorPrepareMode::Thread ? ErrorCode::WrongThread : ErrorCode::WrongContext));
        CheckUses(*rig.source, 1, 1);
    }
}

// 저장된 레벨의 조합은 레벨과 함께 준비되고 다시 켜도 쿠킹하지 않는다. 저장하지 않은 레시피의
// 기록은 다시 켤 때 지워진다.
TEST(EditorAssetSourceDerived_DeclaredRecipesSurviveRestart) {
    for (const EditorPrepareMode mode : BothModes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedSourceScene scene(env, "source-derived-restart", mode);
        REQUIRE(scene.ready && scene.AddLevel("1"));
        const AssetId declared = DerivedTestId(LeafId, "1");
        const AssetId unsaved = DerivedTestId(LeafId, "2");
        DerivedSourceRig rig(env.allocator);
        REQUIRE(rig.Open(scene.Config()));
        {
            // 레벨의 폐포에 선언한 조합이 있어 두 요청이 한 준비를 쓴다.
            auto level = rig.client->Begin(FixedId(DeclaringLevelId), LoadPriority::Normal);
            auto part = rig.client->Begin(declared, LoadPriority::Normal);
            REQUIRE(level && part);
            CHECK(StatsOf(*rig.source).pendingRecords == 1);
            TestSink sink(env.allocator);
            CHECK(rig.Finish(sink, level.Value()));
            CHECK(IsReady(*rig.client, part.Value()));
            CheckLastCook(*rig.source, 3, 0);
            rig.client->Release(level.Value());
            rig.client->Release(part.Value());

            auto use = rig.Acquire("2");
            REQUIRE(use);
            CHECK(rig.Deliver(sink, unsaved));
            CheckLastCook(*rig.source, 1, 1);
        }

        rig.Close();
        REQUIRE(rig.Open(scene.Config()));
        CHECK(rig.source->Record().Find(declared) != nullptr);
        CHECK(rig.source->Record().Find(unsaved) == nullptr);
        TestSink sink(env.allocator);
        CHECK(rig.Deliver(sink, FixedId(DeclaringLevelId)));
        CheckLastCook(*rig.source, 0, 3);
        auto use = rig.Acquire("2");
        REQUIRE(use);
        CHECK(rig.Deliver(sink, unsaved));
        CheckLastCook(*rig.source, 1, 1);
    }
}

// 셸이 색인을 다시 읽거나 다른 쪽이 저장하지 않은 레시피 없이 풀어도 다음 준비가 되돌린다. 이미
// 선언된 레시피의 Acquire는 다시 풀지 않고, 선언이 사라진 뒤에도 쓰는 동안 남는다.
TEST(EditorAssetSourceDerived_FollowsIndexChanges) {
    for (const EditorPrepareMode mode : BothModes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedSourceScene scene(env, "source-derived-index", mode);
        REQUIRE(scene.ready && scene.AddLevel("1"));
        DerivedSourceRig rig(env.allocator);
        REQUIRE(rig.Open(scene.Config()));
        const AssetId declared = DerivedTestId(LeafId, "1");
        const AssetId unsaved = DerivedTestId(LeafId, "2");
        const uint32 opened = scene.generator.describes;
        auto held = rig.Acquire("1");
        REQUIRE(held);
        CHECK(scene.generator.describes == opened);
        auto use = rig.Acquire("2");
        REQUIRE(use);
        CHECK(scene.generator.describes == opened + 1);

        // 로드 없이 읽는 조회도 색인을 먼저 맞춘다(지연 명령은 Begin보다 먼저 타입을 묻는다).
        REQUIRE(ResolveDerivedAssets(scene.Index(), scene.table.DerivedGenerators(), {}));
        CHECK(!scene.Index().FindById(unsaved));
        auto type = rig.client->AssetType(unsaved);
        CHECK(type && type.Value() == IdOf<TestAsset>());
        REQUIRE(ResolveDerivedAssets(scene.Index(), scene.table.DerivedGenerators(), {}));
        AssetPrimaryInfo info(env.allocator);
        CHECK(rig.client->PrimaryInfo(unsaved, info));
        REQUIRE(ResolveDerivedAssets(scene.Index(), scene.table.DerivedGenerators(), {}));
        TestSink sink(env.allocator);
        CHECK(rig.Deliver(sink, unsaved));

        scene.thread.scene.project.files.Remove(DeclaringLevelPath);
        REQUIRE(scene.thread.Reindex());
        CHECK(rig.Deliver(sink, declared));
        CHECK(rig.BeginError(unsaved) == ErrorCode::None);
        held.Value().Reset();
        CHECK(rig.BeginError(declared) == ErrorCode::NotFound);
        CHECK(rig.BeginError(unsaved) == ErrorCode::None);
    }
}

// 레시피를 하나씩 여럿 쓰고 놓아도 생성기는 레시피마다 한 번만 불린다.
TEST(EditorAssetSourceDerived_AcquiresWithoutResolvingAll) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedSourceScene scene(env, "source-derived-single", EditorPrepareMode::Inline);
    REQUIRE(scene.ready && scene.AddLevel("1"));
    DerivedSourceRig rig(env.allocator);
    REQUIRE(rig.Open(scene.Config()));
    const uint32 opened = scene.generator.describes;
    {
        auto first = rig.Acquire("2");
        auto second = rig.Acquire("3");
        auto third = rig.Acquire("4");
        auto again = rig.Acquire("3");
        REQUIRE(first && second && third && again);
        CHECK(scene.generator.describes == opened + 3);
        CHECK(scene.Index().DerivedCount() == 4);
    }

    CHECK(rig.BeginError(DerivedTestId(LeafId, "3")) == ErrorCode::NotFound);
    CHECK(rig.BeginError(DerivedTestId(LeafId, "1")) == ErrorCode::None);
    CHECK(scene.Index().DerivedCount() == 1);
    CHECK(scene.generator.describes == opened + 3);
    CheckUses(*rig.source, 0, 0);
}

// 쥐고 있던 레시피를 레벨이 저장해 선언하면, 놓은 뒤에도 남는다.
TEST(EditorAssetSourceDerived_SavedDeclarationOutlivesUse) {
    for (const EditorPrepareMode mode : BothModes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedSourceScene scene(env, "source-derived-saved", mode);
        REQUIRE(scene.ready);
        DerivedSourceRig rig(env.allocator);
        REQUIRE(rig.Open(scene.Config()));
        const AssetId derived = DerivedTestId(LeafId, "1");
        auto use = rig.Acquire("1");
        REQUIRE(use);
        REQUIRE(scene.AddLevel("1"));
        CHECK(rig.BeginError(derived) == ErrorCode::None);
        const uint32 resolved = scene.generator.describes;
        use.Value().Reset();
        TestSink sink(env.allocator);
        CHECK(rig.Deliver(sink, derived));
        CHECK(scene.generator.describes == resolved);
        CheckUses(*rig.source, 0, 0);
    }
}

// 저장하지 않은 파생 에셋으로 만든 파생 에셋을 준비하는 동안에는 원본의 사용을 놓아도 원본이
// 남는다.
TEST(EditorAssetSourceDerived_KeepsSourceOfPendingRecipe) {
    for (const EditorPrepareMode mode : BothModes) {
        AssetEnv env;
        REQUIRE(env.Ready());
        DerivedSourceScene scene(env, "source-derived-chain", mode);
        REQUIRE(scene.ready);
        DerivedSourceRig rig(env.allocator);
        REQUIRE(rig.Open(scene.Config()));
        const AssetId source = DerivedTestId(LeafId, "1");
        auto sourceUse = rig.Acquire("1");
        auto use = rig.client->DerivedRecipes()->Acquire({DerivedTestName, source, "2"});
        REQUIRE(sourceUse && use);
        const AssetId derived = use.Value().Id();
        auto begun = rig.client->Begin(derived, LoadPriority::Normal);
        REQUIRE(begun);
        sourceUse.Value().Reset();
        use.Value().Reset();
        CHECK(rig.BeginError(FixedId(LeafId)) == ErrorCode::None);
        CheckUses(*rig.source, 2, 0);
        TestSink sink(env.allocator);
        CHECK(rig.Finish(sink, begun.Value()));
        CHECK(sink.FindEntry(derived) != nullptr && sink.FindEntry(source) != nullptr);

        rig.client->Release(begun.Value());
        CHECK(rig.BeginError(derived) == ErrorCode::NotFound);
        CHECK(rig.BeginError(source) == ErrorCode::NotFound);
        CheckUses(*rig.source, 0, 0);
    }
}

// 준비 스레드가 쿠킹하는 동안에도 레시피를 쓰고 놓을 수 있다. 준비 스레드는 스냅숏만 읽는다.
TEST(EditorAssetSourceDerived_ChangesWhileJobRuns) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-derived-running");
    DerivedTestGenerator generator;
    REQUIRE(thread.scene.ready && thread.processors.AddDerivedGenerator(generator));
    PrepareGate gate;
    DerivedSourceRig rig(env.allocator);
    REQUIRE(rig.Open(thread.Config()));
    PrepareGateGuard openGate(gate);
    const AssetId derived = DerivedTestId(LeafId, "1");
    auto use = rig.Acquire("1");
    REQUIRE(use);
    thread.processor.Arm(1, &gate);
    auto begun = rig.client->Begin(derived, LoadPriority::Normal);
    REQUIRE(begun && rig.source->Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);

    use.Value().Reset();
    auto other = rig.Acquire("2");
    REQUIRE(other);
    CHECK(rig.BeginError(DerivedTestId(LeafId, "2")) == ErrorCode::None);
    CheckUses(*rig.source, 2, 1);
    other.Value().Reset();
    CHECK(rig.BeginError(DerivedTestId(LeafId, "2")) == ErrorCode::NotFound);
    CheckUses(*rig.source, 1, 0);

    gate.release.Signal();
    TestSink sink(env.allocator);
    CHECK(rig.Finish(sink, begun.Value()));
    CHECK(sink.FindEntry(derived) != nullptr);
    rig.client->Release(begun.Value());
    CHECK(rig.BeginError(derived) == ErrorCode::NotFound);
    CheckUses(*rig.source, 0, 0);
}

// 색인의 할당이 실패해도 쥐고 있는 레시피를 잃지 않는다. 색인을 다른 쪽이 다시 풀어 둔 상태라
// Acquire가 먼저 모두 다시 풀고 나서 새 레시피를 넣는다.
TEST(EditorAssetSourceDerived_IndexAllocationFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedSourceScene scene(env, "source-derived-index-nfail", EditorPrepareMode::Inline);
    REQUIRE(scene.ready && scene.AddLevel("1"));
    NFailAllocator failing(env.allocator);
    AssetIndex index(failing, scene.thread.scene.project.layout);
    REQUIRE(index.Rebuild(scene.thread.files, ProjectScene::ReadOptions()));
    EditorAssetSourceConfig config = scene.Config();
    config.index = &index;
    DerivedSourceRig rig(env.allocator);
    REQUIRE(rig.Open(config));
    const AssetId kept = DerivedTestId(LeafId, "2");
    const AssetId added = DerivedTestId(LeafId, "3");
    auto held = rig.Acquire("2");
    REQUIRE(held);
    bool succeeded = false;
    uint64 attempt = 1;
    for (; attempt <= MaxAcquireAttempts && !succeeded; ++attempt) {
        REQUIRE(ResolveDerivedAssets(index, scene.table.DerivedGenerators(), {}));
        failing.FailOnAttempt(attempt);
        auto use = rig.Acquire("3");
        failing.DisableFailure();
        succeeded = static_cast<bool>(use);
        CHECK(succeeded || use.Error() == ErrorCode::OutOfMemory);
        CheckUses(*rig.source, succeeded ? 2 : 1, succeeded ? 2 : 1);
        CHECK(rig.BeginError(kept) == ErrorCode::None);
        CHECK((index.FindDerivedRecipe(added) != nullptr) == succeeded);
    }

    CHECK(succeeded && attempt > 2);
    CHECK(rig.BeginError(added) == ErrorCode::NotFound);
    CHECK(rig.BeginError(kept) == ErrorCode::None);
    CheckUses(*rig.source, 1, 1);
}

// Acquire의 할당이 어디서 실패해도 사용이 남지 않고, 다음 Acquire는 성공한다.
TEST(EditorAssetSourceDerived_AcquireAllocationFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedSourceScene scene(env, "source-derived-nfail", EditorPrepareMode::Inline);
    REQUIRE(scene.ready);
    NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    DerivedSourceRig rig(env.allocator);
    REQUIRE(rig.Open(config));
    bool succeeded = false;
    uint64 attempt = 1;
    for (; attempt <= MaxAcquireAttempts && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto use = rig.Acquire("1");
        failing.DisableFailure();
        succeeded = static_cast<bool>(use);
        CHECK(succeeded || use.Error() == ErrorCode::OutOfMemory);
        CHECK(StatsOf(*rig.source).derivedUses == (succeeded ? 1u : 0u));
        if (!succeeded) {
            CHECK(rig.BeginError(DerivedTestId(LeafId, "1")) == ErrorCode::NotFound);
        }
    }

    CHECK(succeeded && attempt > 2);
    CHECK(rig.BeginError(DerivedTestId(LeafId, "1")) == ErrorCode::NotFound);
    CheckUses(*rig.source, 0, 0);
}

// AssetManager로 끝까지 간다: DerivedRecipes → 요청 → 로드. 값은 원본 값 + 레시피의 숫자다.
// 매니페스트 모드와 시작 전, Shutdown 뒤의 AssetManager는 창구가 없다.
TEST(EditorAssetSourceDerived_ManagerLoadsUnsavedRecipe) {
    AssetEnv env;
    REQUIRE(env.Ready());
    DerivedSourceScene scene(env, "source-derived-manager", EditorPrepareMode::Inline);
    REQUIRE(scene.ready);
    DerivedSourceRig rig(env.allocator);
    REQUIRE(rig.Open(scene.Config()));
    SourcePackageIo io(env.allocator, scene.thread.scene.project.files);
    InlineLoaderWorker worker;
    AssetManagerConfig config;
    config.loader.allocator = &env.allocator;
    config.loader.types = &env.types;
    config.loader.manifest = &rig.source->Header();
    config.loader.cookedRoot = SourceRoot;
    config.loader.runtimeProfile = "Windows";
    config.loader.io = &io;
    config.loader.worker = &worker;
    config.registryContext = DerivedManagerContext;
    config.registryOptions.names = &env.names;
    {
        AssetManager cooked(config);
        REQUIRE(cooked.Initialize());
        CHECK(cooked.DerivedRecipes() == nullptr);
    }

    config.preparer = rig.client;
    AssetManager manager(config);
    CHECK(manager.DerivedRecipes() == nullptr);
    REQUIRE(manager.Initialize());
    DerivedAssetRecipes* recipes = manager.DerivedRecipes();
    REQUIRE(recipes != nullptr);
    {
        auto use = recipes->Acquire(LeafRecipe("5"));
        REQUIRE(use);
        AssetRequest request;
        request.id = use.Value().Id();
        auto lease = manager.LoadBlocking(request, "EditorSource.Derived");
        REQUIRE(lease);
        request.id = FixedId(LeafId);
        auto source = manager.LoadBlocking(request, "EditorSource.DerivedSource");
        REQUIRE(source);
        const TestAsset* derived =
            editor_set_test::Pointer<TestAsset>(manager.Registry(), lease.Value().Object());
        const TestAsset* leaf =
            editor_set_test::Pointer<TestAsset>(manager.Registry(), source.Value().Object());
        REQUIRE(derived != nullptr && leaf != nullptr);
        CHECK(derived->value == leaf->value + 5);
    }

    REQUIRE(manager.Shutdown());
    CHECK(manager.DerivedRecipes() == nullptr);
}

} // namespace rocks::test::editor_asset_source_derived_tests_file
