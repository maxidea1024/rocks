#include "AssetTestSupport.h"

#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetTestFixtures/TestAssets.h>

// writer 참조 바꾸기 옵션 시험이다(Docs/Design/AssetSystem 7.1절 26 A2k — PackageWriteOptions::
// referenceRemap): Hard·EditorOnly 외부 참조(그 Outer 사슬 포함)의 import 패키지 id와 Soft 값이
// from이면 to로 쓰이고, Dependencies도 바꾼 id이며, import 차례는 바꾼 id로 정렬된다. 표에 없는
// 참조는 그대로다. 같은 입력이면 같은 byte다. 표 규칙 위반은 모두 InvalidArgument다.
using namespace rocks;
namespace package_remap_tests_file {

using namespace rocks::asset_test;

namespace {

// 원본 패키지와 참조 대상이다. 바꾸는 쪽(Hard·EditorOnly·Soft)의 사본 id는 원본 id보다 작게 둬서
// 정렬이 바뀐 id로 됐는지 보이게 한다.
constexpr uint64 SourceId = 0xe50;
constexpr uint64 CopyId = 0xe51;
constexpr uint64 HardId = 0xe60;
constexpr uint64 EditorId = 0xe61;
constexpr uint64 SoftId = 0xe62;
constexpr uint64 KeptId = 0xe63;
constexpr uint64 HardCopyId = 0xe10;
constexpr uint64 EditorCopyId = 0xe11;
constexpr uint64 SoftCopyId = 0xe12;
constexpr StringView PartName = "Part";

// id 패키지 아래 대표 TestAsset을 만든다(package는 뿌리로 쥔다).
ObjectHandle MakeRemapAsset(ObjectRegistry& registry, uint64 id,
                            RootRef<Package>& package) noexcept {
    auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Editor);
    if (!made) {
        return {};
    }

    package = Move(made.Value());
    return Make<TestAsset>(registry, GeneratedType<TestAsset>::Id(), package.Handle(), "");
}

// 원본을 remap 복제로 쓴다(실패면 빈 byte).
Array<uint8> WriteRemapped(AssetEnv& env, ObjectHandle package,
                           Span<const PackageAssetRemap> remap) noexcept {
    PackageWriteOptions options = EditorOptions();
    options.duplicateId = FixedId(CopyId);
    options.referenceRemap = remap;
    return Write(env.allocator, *env.source, package, options);
}

// options로 쓰면 InvalidArgument인지다.
bool RejectsRemap(AssetEnv& env, ObjectHandle package,
                  const PackageWriteOptions& options) noexcept {
    AssetDiagnostic failure;
    MemoryPackageSink sink(env.allocator);
    auto written = WritePackage(env.allocator, *env.source, env.source->OwnerAccess(), package,
                                options, sink, &failure);
    return !written && written.Error() == ErrorCode::InvalidArgument;
}

const PackageDependencyEntry* FindDependency(const PackageContents& contents,
                                             AssetId asset) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

TEST(AssetPackage_ReferenceRemap) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    RootRef<Package> sourcePackage;
    RootRef<Package> hardPackage;
    RootRef<Package> editorPackage;
    RootRef<Package> keptPackage;
    const ObjectHandle source = MakeRemapAsset(registry, SourceId, sourcePackage);
    const ObjectHandle hard = MakeRemapAsset(registry, HardId, hardPackage);
    const ObjectHandle editor = MakeRemapAsset(registry, EditorId, editorPackage);
    const ObjectHandle kept = MakeRemapAsset(registry, KeptId, keptPackage);
    REQUIRE(!source.IsNull() && !hard.IsNull() && !editor.IsNull() && !kept.IsNull());
    // Hard 대상 아래 하위 객체(import Outer 사슬이 바뀐 id로 이어지는지 본다).
    const ObjectHandle part =
        Make<TestPart>(registry, GeneratedType<TestPart>::Id(), hard, PartName);
    REQUIRE(!part.IsNull());

    TestAsset* value = Pointer<TestAsset>(registry, source);
    REQUIRE(value != nullptr);
    REQUIRE(registry.SetReference(access, source, value->hard, hard));
    REQUIRE(registry.SetReference(access, source, value->editorRef, editor));
    REQUIRE(registry.SetReference(access, source, value->typed, kept));
    REQUIRE(WithBorrow<TestAsset>(registry, source, [&](TestAsset& held) noexcept {
        return static_cast<bool>(registry.AddReference(access, source, held.hardList, part));
    }));
    REQUIRE(value->soft.TryAssign(FixedId(SoftId), ""));

    const PackageAssetRemap remap[] = {{FixedId(HardId), FixedId(HardCopyId)},
                                       {FixedId(EditorId), FixedId(EditorCopyId)},
                                       {FixedId(SoftId), FixedId(SoftCopyId)}};
    const Array<uint8> copied = WriteRemapped(env, sourcePackage.Handle(), remap);
    REQUIRE(!copied.IsEmpty());
    auto read = ReadPackage(env.allocator, copied.View(), LoadOptions(PackageKind::Editor).read);
    REQUIRE(read);
    const PackageContents& contents = read.Value();
    CHECK(contents.header.assetId == FixedId(CopyId));

    // import: 원본 id는 남지 않고, 하위 객체는 바뀐 id 대표 import 아래 같은 이름이다.
    bool sawHardCopy = false;
    bool sawPart = false;
    bool sawEditorCopy = false;
    bool sawKept = false;
    for (usize index = 0; index < contents.imports.Size(); ++index) {
        const PackageImportEntry& entry = contents.imports[index];
        CHECK(!(entry.asset == FixedId(HardId)) && !(entry.asset == FixedId(EditorId)));
        sawEditorCopy = sawEditorCopy || entry.asset == FixedId(EditorCopyId);
        sawKept = sawKept || entry.asset == FixedId(KeptId);
        if (entry.asset == FixedId(HardCopyId)) {
            if (entry.name == PartName) {
                // outerImportIndex 0은 그 패키지(바뀐 id)의 대표 에셋이 Outer라는 뜻이다(AS 5.2절).
                CHECK(entry.outerImportIndex == 0);
                sawPart = true;
            } else {
                CHECK(entry.name.IsEmpty() && entry.outerImportIndex == 0);
                sawHardCopy = true;
            }
        }

        // 차례는 바뀐 id로 정렬한다(AS 5.2절 — assetId 오름차순).
        if (index != 0) {
            CHECK(!GuidLess(entry.asset.value, contents.imports[index - 1].asset.value));
        }
    }

    CHECK(sawHardCopy && sawPart && sawEditorCopy && sawKept);

    // Dependencies: 바뀐 id(종류 그대로), 표에 없는 참조는 원래 id, 원본 id는 없다.
    const PackageDependencyEntry* hardDependency = FindDependency(contents, FixedId(HardCopyId));
    const PackageDependencyEntry* editorDependency =
        FindDependency(contents, FixedId(EditorCopyId));
    const PackageDependencyEntry* softDependency = FindDependency(contents, FixedId(SoftCopyId));
    const PackageDependencyEntry* keptDependency = FindDependency(contents, FixedId(KeptId));
    REQUIRE(hardDependency != nullptr && editorDependency != nullptr && softDependency != nullptr &&
            keptDependency != nullptr);
    CHECK(hardDependency->kind == PackageDependencyKind::Hard &&
          hardDependency->expectedType == GeneratedType<TestAsset>::Id());
    CHECK(editorDependency->kind == PackageDependencyKind::EditorOnly);
    CHECK(softDependency->kind == PackageDependencyKind::Soft);
    CHECK(keptDependency->kind == PackageDependencyKind::Hard);
    CHECK(contents.dependencies.Size() == 4);
    CHECK(FindDependency(contents, FixedId(HardId)) == nullptr &&
          FindDependency(contents, FixedId(EditorId)) == nullptr &&
          FindDependency(contents, FixedId(SoftId)) == nullptr);

    // 원본 객체는 바뀌지 않는다(저장은 객체를 바꾸지 않는다).
    CHECK(value->soft.asset == FixedId(SoftId));

    // 결정성: 같은 입력이면 같은 byte다.
    const Array<uint8> again = WriteRemapped(env, sourcePackage.Handle(), remap);
    REQUIRE(again.Size() == copied.Size());
    bool same = true;
    for (usize index = 0; index < copied.Size(); ++index) {
        same = same && copied[index] == again[index];
    }

    CHECK(same);

    // 빈 표의 복제는 원래 id를 쓴다.
    const Array<uint8> plain = WriteRemapped(env, sourcePackage.Handle(), {});
    auto plainRead =
        ReadPackage(env.allocator, plain.View(), LoadOptions(PackageKind::Editor).read);
    REQUIRE(plainRead);
    CHECK(FindDependency(plainRead.Value(), FixedId(HardId)) != nullptr &&
          FindDependency(plainRead.Value(), FixedId(SoftId)) != nullptr);
}

// 표 규칙 위반은 모두 InvalidArgument다: 정렬 아님·같은 from 둘·null from·null to·from == to·
// 지금 id 항목의 to가 duplicateId가 아님·다른 항목의 to가 duplicateId·duplicateId 없음·쿠킹
// 패키지. 지금 id → duplicateId 항목은 받는다(여러 사본이 같은 표를 쓴다).
TEST(AssetPackage_ReferenceRemapRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RootRef<Package> package;
    REQUIRE(!MakeRemapAsset(*env.source, SourceId, package).IsNull());

    const AssetId first = FixedId(HardId);
    const AssetId second = FixedId(EditorId);
    const AssetId target = FixedId(HardCopyId);
    const PackageAssetRemap unsorted[] = {{second, target}, {first, FixedId(EditorCopyId)}};
    const PackageAssetRemap repeated[] = {{first, target}, {first, FixedId(EditorCopyId)}};
    const PackageAssetRemap nullFrom[] = {{AssetId{}, target}};
    const PackageAssetRemap nullTo[] = {{first, AssetId{}}};
    const PackageAssetRemap inPlace[] = {{first, first}};
    const PackageAssetRemap self[] = {{FixedId(SourceId), target}};
    const PackageAssetRemap ontoCopy[] = {{first, FixedId(CopyId)}};
    const Span<const PackageAssetRemap> rejected[] = {unsorted, repeated, nullFrom, nullTo,
                                                      inPlace,  self,     ontoCopy};
    for (const Span<const PackageAssetRemap> remap : rejected) {
        PackageWriteOptions options = EditorOptions();
        options.duplicateId = FixedId(CopyId);
        options.referenceRemap = remap;
        CHECK(RejectsRemap(env, package.Handle(), options));
    }

    const PackageAssetRemap valid[] = {{first, target}};
    PackageWriteOptions withoutDuplicate = EditorOptions();
    withoutDuplicate.referenceRemap = valid;
    CHECK(RejectsRemap(env, package.Handle(), withoutDuplicate));
    PackageWriteOptions cooked = CookedOptions();
    cooked.referenceRemap = valid;
    CHECK(RejectsRemap(env, package.Handle(), cooked));

    // 맞는 표는 쓴다(대상이 없어도 — 참조가 없는 패키지). 지금 id → 사본 id 항목도 받는다.
    PackageWriteOptions accepted = EditorOptions();
    accepted.duplicateId = FixedId(CopyId);
    accepted.referenceRemap = valid;
    CHECK(!Write(env.allocator, *env.source, package.Handle(), accepted).IsEmpty());
    const PackageAssetRemap shared[] = {{FixedId(SourceId), FixedId(CopyId)}, {first, target}};
    accepted.referenceRemap = shared;
    CHECK(!Write(env.allocator, *env.source, package.Handle(), accepted).IsEmpty());
}

} // namespace package_remap_tests_file
