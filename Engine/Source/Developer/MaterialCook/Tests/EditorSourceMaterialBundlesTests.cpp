#include "MaterialCookProcessorTestSupport.h"

#include <MaterialCook/EditorSourceMaterialBundles.h>
#include <MaterialCook/MaterialShaderBundles.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>

// 에디터 원천 머티리얼 묶음 구독자 시험이다(Docs/Design/MaterialSystem 11.6절 "MDS-2 구현 세부"
// 시험). Collect는 처리기 시험 장면이 쿠킹한 실행 안 표로 진짜 돈다. 원천 대신 구독자 함수
// (Prepared·EntriesChanged)를 직접 부른다 — 원천이 그 자리에서 부르는 것은 AS5e1 시험이 본다.
namespace rocks::material_cook_test {

namespace {

// 머티리얼이 아닌 항목·후보가 없는 항목의 id다.
constexpr uint64 OtherEntryIdValue = 0x9d0;
constexpr uint64 UnknownEntryIdValue = 0x9d1;
// 저장 뒤 cookKey를 처음 cookKey와 다르게 하는 byte 값이다.
constexpr uint8 SavedCookKeyMarker = 0x77;
// 묶음 하나를 찾는 형식이다(시험 장면 형식 둘 중 첫째).
constexpr StringView FirstTestFormat = "TEST_PC";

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

    return left.formatId.View() == right.formatId.View() &&
           left.shaderSetId == right.shaderSetId && left.source.View() == right.source.View() &&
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

CookedManifestEntry MakeEntry(Allocator& allocator, uint64 id, TypeId type,
                              const ContentHash& cookKey) noexcept {
    CookedManifestEntry entry(allocator);
    entry.asset = asset_test::FixedId(id);
    entry.type = type;
    entry.cookKey = cookKey;
    return entry;
}

using EntryList = Span<const CookedManifestEntry* const>;

} // namespace

#if ROCKS_WITH_EDITOR_DATA
// TryCreate 오류, 준비 → 후보(binding Collect와 같은 묶음)·snapshot 없음, 같은 준비는 Collect 없음,
// added → snapshot, 다른 client의 같은 항목 → 세대 그대로, 후보 없는 항목 → 세대 그대로, 저장 뒤
// 준비 → 한 client만 덮기 → 옛·새 둘, 다른 client 파괴 → 옛 빠짐, 마지막 client 파괴 → 빈 snapshot.
// 전역 원천이 다른 binding으로 Bind된 동안에도 준비가 돈다.
TEST(MaterialCook_EditorSourceBundlesFollowHeldEntries) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    shader::ShaderTypeRegistry types(allocator);
    REQUIRE(types.Freeze());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto name = scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    MaterialShaderBundleTable table(allocator);
    const ContentHash oldKey = ContentHasher::Hash(Span<const uint8>());
    REQUIRE(CookWithKey(scene, table, oldKey));
    // 저장한 판: traits가 바뀌어 셰이더 집합 id가 다르다.
    REQUIRE(asset_test::WithBorrow<Material>(*scene.env.source, scene.material,
                                             [](Material& value) noexcept {
                                                 value.traits.twoSided = true;
                                                 return true;
                                             }));
    ContentHash newKey = oldKey;
    newKey.bytes[0] ^= SavedCookKeyMarker;
    REQUIRE(CookWithKey(scene, table, newKey));
    REQUIRE(table.Size() == 2);

    const TypeId materialType = GeneratedType<Material>::Id();
    const CookedManifestEntry oldEntry = MakeEntry(allocator, MaterialIdValue, materialType, oldKey);
    const CookedManifestEntry newEntry = MakeEntry(allocator, MaterialIdValue, materialType, newKey);
    const CookedManifestEntry otherEntry = MakeEntry(allocator, OtherEntryIdValue, TypeId{}, oldKey);
    const CookedManifestEntry unknownEntry =
        MakeEntry(allocator, UnknownEntryIdValue, materialType, oldKey);
    const CookedManifestEntry* prepared[] = {&oldEntry, &otherEntry};
    const CookedManifestEntry* oldOnly[] = {&oldEntry};
    const CookedManifestEntry* newOnly[] = {&newEntry};
    const CookedManifestEntry* unknownOnly[] = {&unknownEntry};
    const Span<const shader::ShaderFormatFacts> formats(scene.formats);

    EditorSourceMaterialBundlesDesc bad;
    bad.shaderTypes = &types;
    CHECK(EditorSourceMaterialBundles::TryCreate(bad).Error() == ErrorCode::InvalidArgument);
    bad.formats = formats;
    bad.shaderTypes = nullptr;
    CHECK(EditorSourceMaterialBundles::TryCreate(bad).Error() == ErrorCode::InvalidArgument);

    shader::DevelopmentMaterialBundleTable output;
    EditorSourceMaterialBundlesDesc desc;
    desc.table = &table;
    desc.formats = formats;
    desc.shaderTypes = &types;
    desc.output = &output;
    auto made = EditorSourceMaterialBundles::TryCreate(desc);
    REQUIRE(made);
    EditorSourceMaterialBundles& bundles = *made.Value();

    CookArtifactRequest request;
    request.allocator = &allocator;
    request.profile = &scene.profile;
    request.packages = EntryList(prepared);
    MaterialShaderBundleTable globalTable(allocator);
    MaterialShaderBundles& global = MaterialCookShaderBundles();
    REQUIRE(global.Bind(&globalTable, nullptr, formats));
    const bool preparedOk = bundles.Prepared(request).IsOk();
    global.Unbind();
    REQUIRE(preparedOk);
    EditorSourceMaterialBundlesStats stats = bundles.Stats();
    CHECK(stats.candidates == 2);
    CHECK(stats.held == 0);
    CHECK(stats.collects == 1);
    CHECK(stats.collectedPackages == 2);
    CHECK(stats.reports == 0);
    CHECK(stats.publishes == 0);
    CHECK(output.Generation() == 0);
    CHECK(bundles.HasCandidate(otherEntry.asset, oldKey));
    CHECK(bundles.CandidateBundles(otherEntry.asset, oldKey).IsEmpty());

    // 후보 묶음은 같은 항목을 binding Collect한 결과와 byte까지 같다.
    shader::DevelopmentMaterialBundleSnapshot expected(allocator);
    {
        MaterialShaderBundleBinding binding;
        binding.table = &table;
        binding.formats = formats;
        CookArtifactRequest single = request;
        single.packages = EntryList(oldOnly);
        ExpectedSink sink(expected);
        REQUIRE(CollectMaterialShaderBundles(binding, single, types, sink));
        CHECK(sink.reports == 0);
    }

    const auto oldBundles = bundles.CandidateBundles(oldEntry.asset, oldKey);
    REQUIRE(oldBundles.Size() == TestFormats);
    REQUIRE(expected.Bundles().Size() == TestFormats);
    for (usize index = 0; index < TestFormats; ++index) {
        CHECK(SameBundle(*oldBundles[index], *expected.Bundles()[index]));
    }

    const ContentHash oldSet = oldBundles[0]->shaderSetId;

    // 이미 본 항목만이면 Collect를 부르지 않는다.
    REQUIRE(bundles.Prepared(request));
    CHECK(bundles.Stats().collects == 1);

    // client A가 옛 판을 받는다 → snapshot. client B도 같은 항목 → 세대 그대로.
    REQUIRE(bundles.EntriesChanged(EntryList(), EntryList(oldOnly)));
    CHECK(output.Generation() == 1);
    CHECK(SnapshotHolds(output, oldSet));
    CHECK(SnapshotSize(output) == TestFormats);
    REQUIRE(bundles.EntriesChanged(EntryList(), EntryList(oldOnly)));
    CHECK(output.Generation() == 1);
    CHECK(bundles.Stats().held == 1);

    // 저장 뒤 준비 → 새 판은 후보만(넘기기 전 — snapshot 그대로).
    request.packages = EntryList(newOnly);
    REQUIRE(bundles.Prepared(request));
    CHECK(bundles.Stats().collects == 2);
    CHECK(bundles.Stats().collectedPackages == 3);
    CHECK(output.Generation() == 1);
    const auto newBundles = bundles.CandidateBundles(newEntry.asset, newKey);
    REQUIRE(newBundles.Size() == TestFormats);
    const ContentHash newSet = newBundles[0]->shaderSetId;
    CHECK(!(newSet == oldSet));

    // 후보가 없는 항목은 건너뛴다(세대 그대로). 넘기지 않은 새 판 후보는 남는다.
    REQUIRE(bundles.EntriesChanged(EntryList(unknownOnly), EntryList(unknownOnly)));
    CHECK(output.Generation() == 1);
    CHECK(bundles.HasCandidate(newEntry.asset, newKey));

    // client A만 덮는다(B는 상주라 옛 판을 쥔다) → 옛·새 둘.
    REQUIRE(bundles.EntriesChanged(EntryList(oldOnly), EntryList(newOnly)));
    CHECK(output.Generation() == 2);
    CHECK(SnapshotHolds(output, oldSet));
    CHECK(SnapshotHolds(output, newSet));
    CHECK(SnapshotSize(output) == 2 * TestFormats);

    // client B 파괴(그 항목 전부 removed) → 옛 판 빠짐.
    REQUIRE(bundles.EntriesChanged(EntryList(oldOnly), EntryList()));
    CHECK(output.Generation() == 3);
    CHECK(!SnapshotHolds(output, oldSet));
    CHECK(SnapshotHolds(output, newSet));
    CHECK(!bundles.HasCandidate(oldEntry.asset, oldKey));

    // 마지막 client 파괴 → 빈 snapshot.
    REQUIRE(bundles.EntriesChanged(EntryList(newOnly), EntryList()));
    CHECK(output.Generation() == 4);
    CHECK(SnapshotSize(output) == 0);
    stats = bundles.Stats();
    CHECK(stats.candidates == 1);
    CHECK(stats.held == 0);
    CHECK(stats.publishes == 4);
    CHECK(stats.failures == 0);
}
#endif

} // namespace rocks::material_cook_test
