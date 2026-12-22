#include "MaterialCookProcessorTestSupport.h"

#include <Base/InitializerList.h>
#include <AssetCooker/CookConfig.h>
#include <Base/Compiler.h>
#include <MaterialCook/EditorSourceMaterialBundles.h>
#include <MaterialCook/MaterialShaderBundles.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>

// 에디터 소스 머티리얼 묶음 구독자 시험이다(Docs/Design/MaterialSystem 11.6절 "MDS-2 구현 세부"
// 시험, 개정 136). Collect는 처리기 시험 장면이 쿠킹한 실행 안 테이블로 진짜 돈다. 소스 대신 구독자
// 함수(Prepared·EntriesChanged)를 직접 부른다 — 소스가 그 자리에서 부르는 것은 AS5e1 시험이 본다.
namespace rocks::material_cook_test {

namespace {

// 머티리얼이 아닌 항목·Record가 없는 머티리얼 항목의 id다.
constexpr uint64 OtherEntryIdValue = 0x9d0;
constexpr uint64 MissingEntryIdValue = 0x9d1;
constexpr uint64 CorruptEntryIdValue = 0x9d2;
// 읽을 수 없는 traits byte다(MaterialShaderTraits 정규 바이트가 아니다).
constexpr uint8 CorruptTraitsByte = 0xff;
// 저장 뒤 cookKey를 처음 cookKey와 다르게 하는 byte 값이다.
constexpr uint8 SavedCookKeyMarker = 0x77;
// 묶음 하나를 찾는 형식이다(시험 장면 형식 둘 중 첫째).
constexpr StringView FirstTestFormat = "TEST_PC";
// Collect 전체를 실패시키는 모르는 렌더 경로 이름이다.
constexpr StringView UnknownRenderPath = "NoSuchRenderPath";

// 받은 묶음을 snapshot 사본으로 담는다(binding Collect 기준값).
class ExpectedSink final : public shader::MaterialShaderBundleSink {
public:
    explicit ExpectedSink(shader::DevelopmentMaterialBundleSnapshot& snapshot) noexcept
        : snapshot_(snapshot) {
    }

    Result<void> Add(const shader::MaterialShaderBundle& bundle) noexcept override {
        return snapshot_.Add(bundle);
    }

    Result<void> Report(const CookDiagnostic&) noexcept override {
        ++reports;
        return Result<void>::Success();
    }

    uint32 reports = 0;

private:
    shader::DevelopmentMaterialBundleSnapshot& snapshot_;
};

// 시험 머티리얼을 cookKey로 쿠킹해 Record를 table에 둔다.
bool CookWithKey(ProcessorScene& scene, MaterialShaderBundleTable& table,
                 const ContentHash& cookKey) noexcept {
    MaterialCookProcessor processor(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    processor.SetBundleTable(&table);
    CookOut out(scene.env.allocator);
    CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
    context.cookKey = cookKey;
    return processor.Cook(context).IsOk();
}

bool SameBundle(const shader::DevelopmentMaterialBundle& left,
                const shader::DevelopmentMaterialBundle& right) noexcept {
    if (left.vertexInputTypes.Size() != right.vertexInputTypes.Size()) {
        return false;
    }

    for (usize index = 0; index < left.vertexInputTypes.Size(); ++index) {
        if (left.vertexInputTypes[index] != right.vertexInputTypes[index]) {
            return false;
        }
    }

    return left.formatId.View() == right.formatId.View() && left.shaderSetId == right.shaderSetId &&
           left.source.View() == right.source.View() &&
           SameBytes(left.traits.View(), right.traits.View()) && left.asset == right.asset;
}

// 지금 snapshot에 그 집합 id의 첫 형식 묶음이 있는가.
bool SnapshotHolds(const shader::DevelopmentMaterialBundleTable& table,
                   const ContentHash& setId) noexcept {
    const shader::DevelopmentMaterialBundleCurrent current = table.Current();
    return current.snapshot &&
           current.snapshot->Contains(FirstTestFormat, shader::MaterialShaderBundleId(setId));
}

usize SnapshotSize(const shader::DevelopmentMaterialBundleTable& table) noexcept {
    const shader::DevelopmentMaterialBundleCurrent current = table.Current();
    return current.snapshot ? current.snapshot->Bundles().Size() : 0;
}

// cookKey byte 순서다(snapshot 순서 기대값).
bool CookKeyBefore(const ContentHash& left, const ContentHash& right) noexcept {
    for (usize index = 0; index < sizeof(left.bytes); ++index) {
        if (left.bytes[index] != right.bytes[index]) {
            return left.bytes[index] < right.bytes[index];
        }
    }

    return false;
}

CookedManifestEntry MakeEntry(Allocator& allocator, uint64 id, TypeId type,
                              const ContentHash& cookKey) noexcept {
    CookedManifestEntry entry(allocator);
    entry.asset = asset_test::FixedId(id);
    entry.type = type;
    entry.cookKey = cookKey;
    return entry;
}

using EntryList = Span<const CookedManifestEntry* const>;

using BundleList = Array<SharedPtr<const shader::DevelopmentMaterialBundle>>;

// 후보 묶음 사본이다(없으면 빈 배열).
BundleList CandidatesOf(Allocator& allocator, const EditorSourceMaterialBundles& bundles,
                        AssetId asset, const ContentHash& cookKey) noexcept {
    BundleList out(allocator);
    (void)bundles.CandidateBundles(asset, cookKey, out);
    return out;
}

// 다시 만들기 hook 안에서 gate로 멈춘다(Collect가 잠금 밖인지 본다). Record는 만들지 않는다.
class GateRebuilder final : public MaterialShaderSetRebuilder {
public:
    Result<bool> Rebuild(const CookArtifactRequest&, const CookedManifestEntry&,
                         MaterialShaderBundleRecord&) noexcept override {
        entered.Signal();
        (void)release.Wait();
        return Result<bool>::Success(false);
    }

    uint64 NodeRevision() const noexcept override {
        return 1;
    }

    platform::ManualResetEvent entered;
    platform::ManualResetEvent release;
};

// 부른 횟수를 세는 hook이다. fail이면 할당 실패, 아니면 "만들 수 없음"이다.
class CountingRebuilder final : public MaterialShaderSetRebuilder {
public:
    Result<bool> Rebuild(const CookArtifactRequest&, const CookedManifestEntry&,
                         MaterialShaderBundleRecord&) noexcept override {
        ++calls;
        return fail ? Result<bool>::Failure(ErrorCode::OutOfMemory) : Result<bool>::Success(false);
    }

    uint64 NodeRevision() const noexcept override {
        return revision;
    }

    uint64 revision = 1;
    uint32 calls = 0;
    bool fail = false;
};

// 다른 스레드에서 준비 하나를 돌린다.
struct PrepareRunner {
    EditorSourceMaterialBundles* bundles = nullptr;
    CookArtifactRequest request;
    bool ok = false;

    static void Entry(void* context) noexcept {
        auto& self = *static_cast<PrepareRunner*>(context);
        self.ok = self.bundles->Prepared(self.request).IsOk();
    }
};

// 시험 머티리얼의 두 판(처음·저장 뒤 — traits가 달라 셰이더 집합 id가 다르다)을 쿠킹한 장면이다.
struct SourceBundleScene {
    SourceBundleScene() noexcept
        : allocator(scene.env.allocator), types(allocator), table(allocator),
          oldKey(ContentHasher::Hash(Span<const uint8>())), newKey(oldKey),
          oldEntry(MakeEntry(allocator, MaterialIdValue, GeneratedType<Material>::Id(), oldKey)),
          newEntry(MakeEntry(allocator, MaterialIdValue, GeneratedType<Material>::Id(), oldKey)),
          otherEntry(MakeEntry(allocator, OtherEntryIdValue, TypeId{}, oldKey)),
          missingEntry(
              MakeEntry(allocator, MissingEntryIdValue, GeneratedType<Material>::Id(), oldKey)) {
        newKey.bytes[0] ^= SavedCookKeyMarker;
        newEntry.cookKey = newKey;
        ready = scene.ready && Cook();
    }

    bool Cook() noexcept {
        if (!types.Freeze()) {
            return false;
        }

        const bool usage = asset_test::WithBorrow<Material>(
            *scene.env.source, scene.material, [&](Material& value) noexcept {
                auto name =
                    scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
                return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
            });
        if (!usage || !CookWithKey(scene, table, oldKey)) {
            return false;
        }

        const bool saved = asset_test::WithBorrow<Material>(*scene.env.source, scene.material,
                                                            [](Material& value) noexcept {
                                                                value.traits.twoSided = true;
                                                                return true;
                                                            });
        return saved && CookWithKey(scene, table, newKey) && table.Size() == 2;
    }

    // 구독자 하나를 만든다(output은 시험 테이블).
    UniquePtr<EditorSourceMaterialBundles>
    Make(shader::DevelopmentMaterialBundleTable& output,
         MaterialShaderSetRebuilder* rebuilder = nullptr) noexcept {
        EditorSourceMaterialBundlesDesc desc;
        desc.table = &table;
        desc.rebuilder = rebuilder;
        desc.formats = Span<const shader::ShaderFormatFacts>(scene.formats);
        desc.shaderTypes = &types;
        desc.output = &output;
        auto made = EditorSourceMaterialBundles::TryCreate(desc);
        return made ? Move(made.Value()) : UniquePtr<EditorSourceMaterialBundles>();
    }

    CookArtifactRequest Request(EntryList packages) noexcept {
        CookArtifactRequest request;
        request.allocator = &allocator;
        request.profile = &scene.profile;
        request.packages = packages;
        return request;
    }

    ProcessorScene scene;
    Allocator& allocator;
    shader::ShaderTypeRegistry types;
    MaterialShaderBundleTable table;
    ContentHash oldKey;
    ContentHash newKey;
    CookedManifestEntry oldEntry;
    CookedManifestEntry newEntry;
    CookedManifestEntry otherEntry;
    CookedManifestEntry missingEntry;
    bool ready = false;
};

} // namespace

#if ROCKS_WITH_EDITOR_DATA
// TryCreate 오류, 준비 → 후보(binding Collect와 같은 묶음)·snapshot 없음·머티리얼이 아닌 항목은
// 후보 아님, 같은 준비는 Collect 없음, added → snapshot, 다른 client의 같은 항목 → 세대 그대로,
// 저장 뒤 준비 → 한 client만 덮기 → 옛·새 둘((AssetId, cookKey) 순), 다른 client도 덮기 → 옛 빠짐·
// 대체 후보 지움, client 파괴 둘 → 빈 snapshot·최신 판 후보는 남음. 전역 소스가 다른 binding으로
// Bind된 동안에도 준비가 돈다.
TEST(MaterialCook_EditorSourceBundlesFollowHeldEntries) {
    SourceBundleScene world;
    REQUIRE(world.ready);
    const Span<const shader::ShaderFormatFacts> formats(world.scene.formats);
    const CookedManifestEntry* prepared[] = {&world.oldEntry, &world.otherEntry};
    const CookedManifestEntry* oldOnly[] = {&world.oldEntry};
    const CookedManifestEntry* newOnly[] = {&world.newEntry};
    const CookedManifestEntry* otherOnly[] = {&world.otherEntry};

    EditorSourceMaterialBundlesDesc bad;
    bad.shaderTypes = &world.types;
    CHECK(EditorSourceMaterialBundles::TryCreate(bad).Error() == ErrorCode::InvalidArgument);
    bad.formats = formats;
    bad.shaderTypes = nullptr;
    CHECK(EditorSourceMaterialBundles::TryCreate(bad).Error() == ErrorCode::InvalidArgument);

    shader::DevelopmentMaterialBundleTable output;
    UniquePtr<EditorSourceMaterialBundles> made = world.Make(output);
    REQUIRE(made);
    EditorSourceMaterialBundles& bundles = *made;

    CookArtifactRequest request = world.Request(EntryList(prepared));
    MaterialShaderBundleTable globalTable(world.allocator);
    MaterialShaderBundles& global = MaterialCookShaderBundles();
    REQUIRE(global.Bind(&globalTable, nullptr, formats));
    const bool preparedOk = bundles.Prepared(request).IsOk();
    global.Unbind();
    REQUIRE(preparedOk);
    EditorSourceMaterialBundlesStats stats = bundles.Stats();
    CHECK(stats.candidates == 1);
    CHECK(stats.held == 0);
    CHECK(stats.collects == 1);
    CHECK(stats.collectedPackages == 1);
    CHECK(stats.reports == 0);
    CHECK(stats.publishes == 0);
    CHECK(stats.failures == 0);
    CHECK(output.Generation() == 0);
    CHECK(!bundles.HasCandidate(world.otherEntry.asset, world.oldKey));

    // 후보 묶음은 같은 항목을 binding Collect한 결과와 byte까지 같다.
    shader::DevelopmentMaterialBundleSnapshot expected(world.allocator);
    {
        MaterialShaderBundleBinding binding;
        binding.table = &world.table;
        binding.formats = formats;
        CookArtifactRequest single = world.Request(EntryList(oldOnly));
        ExpectedSink sink(expected);
        REQUIRE(CollectMaterialShaderBundles(binding, single, world.types, sink));
        CHECK(sink.reports == 0);
    }

    const auto oldBundles =
        CandidatesOf(world.allocator, bundles, world.oldEntry.asset, world.oldKey);
    REQUIRE(oldBundles.Size() == TestFormats);
    REQUIRE(expected.Bundles().Size() == TestFormats);
    for (usize index = 0; index < TestFormats; ++index) {
        CHECK(SameBundle(*oldBundles[index], *expected.Bundles()[index]));
    }

    const ContentHash oldSet = oldBundles[0]->shaderSetId;

    // 이미 본 항목만이면 Collect를 부르지 않는다.
    REQUIRE(bundles.Prepared(request));
    CHECK(bundles.Stats().collects == 1);

    // client A가 옛 판을 받는다 → snapshot. client B도 같은 항목 → 세대 그대로. 머티리얼이 아닌
    // 항목은 세지 않는다.
    REQUIRE(bundles.EntriesChanged(EntryList(), EntryList(oldOnly)));
    CHECK(output.Generation() == 1);
    CHECK(SnapshotHolds(output, oldSet));
    CHECK(SnapshotSize(output) == TestFormats);
    REQUIRE(bundles.EntriesChanged(EntryList(), EntryList(oldOnly)));
    REQUIRE(bundles.EntriesChanged(EntryList(otherOnly), EntryList(otherOnly)));
    CHECK(output.Generation() == 1);
    CHECK(bundles.Stats().held == 1);

    // 저장 뒤 준비 → 새 판은 후보만(넘기기 전 — snapshot 그대로).
    request.packages = EntryList(newOnly);
    REQUIRE(bundles.Prepared(request));
    CHECK(bundles.Stats().collects == 2);
    CHECK(bundles.Stats().collectedPackages == 2);
    CHECK(output.Generation() == 1);
    const auto newBundles =
        CandidatesOf(world.allocator, bundles, world.newEntry.asset, world.newKey);
    REQUIRE(newBundles.Size() == TestFormats);
    const ContentHash newSet = newBundles[0]->shaderSetId;
    CHECK(!(newSet == oldSet));
    // 옛 판은 쥐고 있으므로 대체돼도 남는다.
    CHECK(bundles.HasCandidate(world.oldEntry.asset, world.oldKey));

    // client A만 덮는다(B는 상주라 옛 판을 쥔다) → 옛·새 둘, (AssetId, cookKey) 순.
    REQUIRE(bundles.EntriesChanged(EntryList(oldOnly), EntryList(newOnly)));
    CHECK(output.Generation() == 2);
    CHECK(SnapshotHolds(output, oldSet));
    CHECK(SnapshotHolds(output, newSet));
    REQUIRE(SnapshotSize(output) == 2 * TestFormats);
    {
        const shader::DevelopmentMaterialBundleCurrent current = output.Current();
        const ContentHash firstSet = CookKeyBefore(world.oldKey, world.newKey) ? oldSet : newSet;
        CHECK(current.snapshot->Bundles()[0]->shaderSetId == firstSet);
    }

    // client B도 덮는다 → 옛 판 빠짐, 대체된 옛 후보는 지운다.
    REQUIRE(bundles.EntriesChanged(EntryList(oldOnly), EntryList(newOnly)));
    CHECK(output.Generation() == 3);
    CHECK(!SnapshotHolds(output, oldSet));
    CHECK(SnapshotHolds(output, newSet));
    CHECK(!bundles.HasCandidate(world.oldEntry.asset, world.oldKey));

    // client A 파괴 → B가 아직 쥐므로 그대로. B 파괴 → 빈 snapshot, 최신 판 후보는 남는다.
    REQUIRE(bundles.EntriesChanged(EntryList(newOnly), EntryList()));
    CHECK(output.Generation() == 3);
    REQUIRE(bundles.EntriesChanged(EntryList(newOnly), EntryList()));
    CHECK(output.Generation() == 4);
    CHECK(SnapshotSize(output) == 0);
    CHECK(bundles.HasCandidate(world.newEntry.asset, world.newKey));
    stats = bundles.Stats();
    CHECK(stats.candidates == 1);
    CHECK(stats.held == 0);
    CHECK(stats.publishes == 4);
    CHECK(stats.failures == 0);
}

// 리뷰 회귀 둘(개정 133): (1) client A가 쥔 판을 B가 준비(Collect 없음) → A가 놓음 → B가 받음 →
// snapshot에 그 묶음. (2) 후보 없이 받음(Error) → 뒤 준비가 후보를 만들면 그때 올림 → 다른 client가
// 받은 뒤 첫 client가 놓아도 남음.
TEST(MaterialCook_EditorSourceBundlesKeepHandedOverEntries) {
    SourceBundleScene world;
    REQUIRE(world.ready);
    const CookedManifestEntry* oldOnly[] = {&world.oldEntry};

    {
        shader::DevelopmentMaterialBundleTable output;
        UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output);
        REQUIRE(bundles);
        REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        const ContentHash oldSet =
            CandidatesOf(world.allocator, *bundles, world.oldEntry.asset, world.oldKey)[0]
                ->shaderSetId;
        CHECK(SnapshotHolds(output, oldSet));
        // B의 준비는 이미 본 항목이라 Collect가 없다.
        REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
        CHECK(bundles->Stats().collects == 1);
        // A가 놓는다 → 빈 snapshot, 최신 판 후보는 남는다.
        REQUIRE(bundles->EntriesChanged(EntryList(oldOnly), EntryList()));
        CHECK(SnapshotSize(output) == 0);
        CHECK(bundles->HasCandidate(world.oldEntry.asset, world.oldKey));
        // B가 받는다 → 다시 snapshot.
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        CHECK(SnapshotHolds(output, oldSet));
        CHECK(bundles->Stats().failures == 0);
    }

    {
        shader::DevelopmentMaterialBundleTable output;
        UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output);
        REQUIRE(bundles);
        // A가 후보 없이 받는다(Error 로그, 올리기 없음).
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        CHECK(bundles->Stats().failures == 1);
        CHECK(bundles->Stats().held == 1);
        CHECK(output.Generation() == 0);
        // 뒤 준비가 후보를 만든다 → 이미 쥔 항목이라 그때 올린다.
        REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
        CHECK(output.Generation() == 1);
        const ContentHash oldSet =
            CandidatesOf(world.allocator, *bundles, world.oldEntry.asset, world.oldKey)[0]
                ->shaderSetId;
        CHECK(SnapshotHolds(output, oldSet));
        // B가 받고 A가 놓아도 B가 쥐므로 남는다.
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        REQUIRE(bundles->EntriesChanged(EntryList(oldOnly), EntryList()));
        CHECK(output.Generation() == 1);
        CHECK(SnapshotHolds(output, oldSet));
        CHECK(bundles->Stats().failures == 1);
    }
}

// 실패 경로: Record 없는 머티리얼은 Report·묶음 없는 후보(받아도 Error 없음), Collect 전체 실패
// (모르는 렌더 경로)는 항목마다 다시 읽은 뒤 후보 없음·실패 수, 다음 준비가 다시 읽는다.
TEST(MaterialCook_EditorSourceBundlesReportFailures) {
    SourceBundleScene world;
    REQUIRE(world.ready);
    const CookedManifestEntry* missingOnly[] = {&world.missingEntry};
    const CookedManifestEntry* oldOnly[] = {&world.oldEntry};
    shader::DevelopmentMaterialBundleTable output;
    UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output);
    REQUIRE(bundles);

    REQUIRE(bundles->Prepared(world.Request(EntryList(missingOnly))));
    CHECK(bundles->Stats().reports == 1);
    CHECK(bundles->HasCandidate(world.missingEntry.asset, world.oldKey));
    CHECK(
        CandidatesOf(world.allocator, *bundles, world.missingEntry.asset, world.oldKey).IsEmpty());
    REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(missingOnly)));
    CHECK(output.Generation() == 0);
    CHECK(bundles->Stats().failures == 0);

    CookSettings settings(world.allocator);
    String path(world.allocator);
    REQUIRE(path.TryAssign(UnknownRenderPath));
    REQUIRE(settings.renderPaths.TryPushBack(Move(path)));
    CookArtifactRequest broken = world.Request(EntryList(oldOnly));
    broken.settings = &settings;
    // 요청 단위 오류는 항목마다 다시 읽지 않고 돌려준다(listener가 Error로 남긴다).
    CHECK(bundles->Prepared(broken).Error() == ErrorCode::InvalidArgument);
    EditorSourceMaterialBundlesStats stats = bundles->Stats();
    CHECK(stats.collects == 2);
    CHECK(stats.failures == 0);
    CHECK(!bundles->HasCandidate(world.oldEntry.asset, world.oldKey));

    REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
    CHECK(bundles->Stats().collects == 3);
    CHECK(CandidatesOf(world.allocator, *bundles, world.oldEntry.asset, world.oldKey).Size() ==
          TestFormats);
}

// 섞인 폐포: Record traits가 깨진 머티리얼 하나는 한꺼번에 읽기를 실패시키지만, 항목마다 다시
// 읽어 정상 머티리얼은 후보가 되고 깨진 것만 Error·후보 없음이다.
TEST(MaterialCook_EditorSourceBundlesReadEachAfterCorruptRecord) {
    SourceBundleScene world;
    REQUIRE(world.ready);
    const MaterialShaderBundleRecord* good = world.table.Find(world.oldEntry.asset, world.oldKey);
    REQUIRE(good != nullptr);
    Array<NuggetValue> parts(world.allocator);
    REQUIRE(WriteMaterialShaderBundleRecord(*good, parts));
    MaterialShaderBundleRecord corrupt(world.allocator);
    REQUIRE(ReadMaterialShaderBundleRecord(parts.View(), corrupt));
    REQUIRE(!corrupt.sets.IsEmpty());
    corrupt.sets[0].traits.Clear();
    REQUIRE(corrupt.sets[0].traits.TryPushBack(CorruptTraitsByte));
    const CookedManifestEntry corruptEntry = MakeEntry(world.allocator, CorruptEntryIdValue,
                                                       GeneratedType<Material>::Id(), world.oldKey);
    REQUIRE(world.table.Put(corruptEntry.asset, world.oldKey, Move(corrupt)));

    shader::DevelopmentMaterialBundleTable output;
    UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output);
    REQUIRE(bundles);
    const CookedManifestEntry* mixed[] = {&world.oldEntry, &corruptEntry};
    REQUIRE(bundles->Prepared(world.Request(EntryList(mixed))));
    const EditorSourceMaterialBundlesStats stats = bundles->Stats();
    // 한꺼번에 한 번 + 항목마다 둘이다. 실패는 한꺼번에 하나 + 깨진 항목 하나다.
    CHECK(stats.collects == 3);
    CHECK(stats.failures == 2);
    CHECK(CandidatesOf(world.allocator, *bundles, world.oldEntry.asset, world.oldKey).Size() ==
          TestFormats);
    CHECK(!bundles->HasCandidate(corruptEntry.asset, world.oldKey));
}

// 재리뷰 회귀(개정 134): (1) A가 놓은 최신 판을 B가 준비 → 저장 뒤 C가 새 판 준비 → 옛 후보는
// 남아 B가 받으면 snapshot에 옛 판. (2) A가 쥔 옛 판을 B가 준비 → 저장 뒤 C가 새 판 준비 → A가
// 놓아 대체된 옛 후보가 지워짐 → B가 받음(Error·다시 읽을 목록) → 다음 준비(새 판만)가 옛 판을
// 다시 읽어 올림.
TEST(MaterialCook_EditorSourceBundlesKeepPendingAcrossSave) {
    SourceBundleScene world;
    REQUIRE(world.ready);
    const CookedManifestEntry* oldOnly[] = {&world.oldEntry};
    const CookedManifestEntry* newOnly[] = {&world.newEntry};

    {
        shader::DevelopmentMaterialBundleTable output;
        UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output);
        REQUIRE(bundles);
        REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        const ContentHash oldSet =
            CandidatesOf(world.allocator, *bundles, world.oldEntry.asset, world.oldKey)[0]
                ->shaderSetId;
        REQUIRE(bundles->EntriesChanged(EntryList(oldOnly), EntryList()));
        REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
        REQUIRE(bundles->Prepared(world.Request(EntryList(newOnly))));
        CHECK(bundles->HasCandidate(world.oldEntry.asset, world.oldKey));
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        CHECK(SnapshotHolds(output, oldSet));
        CHECK(bundles->Stats().failures == 0);
    }

    {
        shader::DevelopmentMaterialBundleTable output;
        UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output);
        REQUIRE(bundles);
        REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        const ContentHash oldSet =
            CandidatesOf(world.allocator, *bundles, world.oldEntry.asset, world.oldKey)[0]
                ->shaderSetId;
        REQUIRE(bundles->Prepared(world.Request(EntryList(newOnly))));
        REQUIRE(bundles->EntriesChanged(EntryList(oldOnly), EntryList()));
        CHECK(!bundles->HasCandidate(world.oldEntry.asset, world.oldKey));
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(oldOnly)));
        CHECK(bundles->Stats().failures == 1);
        CHECK(!SnapshotHolds(output, oldSet));
        const uint64 collects = bundles->Stats().collects;
        REQUIRE(bundles->Prepared(world.Request(EntryList(newOnly))));
        CHECK(bundles->Stats().collects == collects + 1);
        CHECK(SnapshotHolds(output, oldSet));
        // 놓으면 목록·후보도 정리되고 다음 준비가 다시 읽지 않는다.
        REQUIRE(bundles->EntriesChanged(EntryList(oldOnly), EntryList()));
        CHECK(!SnapshotHolds(output, oldSet));
        REQUIRE(bundles->Prepared(world.Request(EntryList(newOnly))));
        CHECK(bundles->Stats().collects == collects + 1);
    }
}

// 스레드(개정 136): 다른 스레드의 준비가 Collect 안(다시 만들기 hook gate)에 멈춘 동안 Game
// 스레드의 EntriesChanged·Stats가 돌아온다(잠금 밖 Collect). gate를 풀면 후보가 들어가고, 그 사이
// 받은 항목이면 그때 올린다(Record 없는 머티리얼은 묶음이 없으므로 옛 판을 함께 쥔 client로 본다).
TEST(MaterialCook_EditorSourceBundlesCollectOutsideLock) {
    SourceBundleScene world;
    REQUIRE(world.ready);
    const CookedManifestEntry* oldOnly[] = {&world.oldEntry};
    const CookedManifestEntry* both[] = {&world.oldEntry, &world.missingEntry};
    shader::DevelopmentMaterialBundleTable output;
    GateRebuilder rebuilder;
    UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output, &rebuilder);
    REQUIRE(bundles);

    PrepareRunner runner;
    runner.bundles = bundles.Get();
    runner.request = world.Request(EntryList(both));
    platform::Thread thread;
    REQUIRE(thread.Start(&PrepareRunner::Entry, &runner, platform::ThreadOptions{}) ==
            platform::ThreadStatus::Success);
    (void)rebuilder.entered.Wait();
    // 준비가 Collect 안에 멈춘 동안 잠금은 비어 있다(아니면 멈추지 않고 실패로 끝낸다).
    if (!bundles->GateFreeForTest()) {
        rebuilder.release.Signal();
        (void)thread.Join();
        REQUIRE(false);
    }

    // 받은 항목은 후보가 없어 Error·다시 읽을 목록이다(아직 넣기 전).
    const bool changedWhileCollecting =
        bundles->EntriesChanged(EntryList(), EntryList(oldOnly)).IsOk();
    const EditorSourceMaterialBundlesStats during = bundles->Stats();
    rebuilder.release.Signal();
    (void)thread.Join();
    REQUIRE(runner.ok);
    CHECK(changedWhileCollecting);
    CHECK(during.held == 1);
    CHECK(during.candidates == 0);
    // 넣기에서 이미 쥔 항목의 후보가 생겨 그때 올렸다.
    const BundleList oldBundles =
        CandidatesOf(world.allocator, *bundles, world.oldEntry.asset, world.oldKey);
    REQUIRE(oldBundles.Size() == TestFormats);
    CHECK(output.Generation() == 1);
    CHECK(SnapshotHolds(output, oldBundles[0]->shaderSetId));
    CHECK(bundles->HasCandidate(world.missingEntry.asset, world.oldKey));
    // 후보가 생겼으므로 다시 읽을 목록에서 빠져 다음 준비가 읽지 않는다.
    const uint64 collects = bundles->Stats().collects;
    REQUIRE(bundles->Prepared(world.Request(EntryList(oldOnly))));
    CHECK(bundles->Stats().collects == collects);
}

// 다시 읽을 항목은 키를 만든 때와 노드 번호가 같을 때만 다시 만든다(지형 14.6.1절): 번호가 다르면
// 옛 키 아래에 새 셰이더가 놓이므로 없는 묶음으로 보고하고 끝낸다. 준비에 나온 적이 없는 키도
// 다시 만들지 않는다.
TEST(MaterialCook_EditorSourceBundlesRebuildOnlyWithSameNodes) {
    SourceBundleScene world;
    REQUIRE(world.ready);
    const CookedManifestEntry* missingOnly[] = {&world.missingEntry};
    for (const uint64 later : {uint64{1}, uint64{2}}) {
        shader::DevelopmentMaterialBundleTable output;
        CountingRebuilder rebuilder;
        UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output, &rebuilder);
        REQUIRE(bundles);
        // 할당 실패로 후보가 되지 못한 항목을 client가 받는다.
        rebuilder.fail = true;
        CHECK(bundles->Prepared(world.Request(EntryList(missingOnly))).Error() ==
              ErrorCode::OutOfMemory);
        CHECK(rebuilder.calls == 1);
        REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(missingOnly)));
        rebuilder.fail = false;
        rebuilder.revision = later;
        REQUIRE(bundles->Prepared(world.Request(EntryList())));
        CHECK(rebuilder.calls == (later == 1 ? 2u : 1u));
        CHECK(bundles->Stats().reports == 1);
        CHECK(bundles->HasCandidate(world.missingEntry.asset, world.oldKey));
        // 끝난 항목은 다시 읽지 않는다.
        const uint64 collects = bundles->Stats().collects;
        REQUIRE(bundles->Prepared(world.Request(EntryList())));
        CHECK(bundles->Stats().collects == collects);
        // 같은 키가 준비에 다시 나왔다(모듈을 다시 등록했다). 만들지 않고 비워 둔 후보만 읽는다.
        REQUIRE(bundles->Prepared(world.Request(EntryList(missingOnly))));
        CHECK(rebuilder.calls == 2);
        CHECK(bundles->Stats().collects == collects + (later == 1 ? 0u : 1u));
        REQUIRE(bundles->Prepared(world.Request(EntryList(missingOnly))));
        CHECK(rebuilder.calls == 2);
    }

    shader::DevelopmentMaterialBundleTable output;
    CountingRebuilder rebuilder;
    UniquePtr<EditorSourceMaterialBundles> bundles = world.Make(output, &rebuilder);
    REQUIRE(bundles);
    REQUIRE(bundles->EntriesChanged(EntryList(), EntryList(missingOnly)));
    REQUIRE(bundles->Prepared(world.Request(EntryList())));
    CHECK(rebuilder.calls == 0);
    CHECK(bundles->HasCandidate(world.missingEntry.asset, world.oldKey));
}
#endif

} // namespace rocks::material_cook_test
