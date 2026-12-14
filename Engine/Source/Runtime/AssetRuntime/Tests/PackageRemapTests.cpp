#include "AssetTestSupport.h"

#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetTestFixtures/CombinationAssets.generated.h>
#include <AssetTestFixtures/CombinationAssets.h>
#include <AssetTestFixtures/TestAssets.h>

// writer 참조 바꾸기 옵션 시험이다(Docs/Design/AssetSystem 7.1절 26 A2k — PackageWriteOptions::
// referenceRemap): Hard·EditorOnly 외부 참조(그 Outer 사슬 포함)의 import 패키지 id와 Soft 값이
// from이면 to로 쓰이고, Dependencies도 바꾼 id이며, import 차례는 바꾼 id로 정렬된다. 표에 없는
// 참조는 그대로다. 같은 입력이면 같은 byte다. 표 규칙 위반은 모두 InvalidArgument다. Soft 값은 모든
// 자리(값·Array·고정 배열·Map 키·Map 값·Set — 중첩 struct 안, EditorOnly 필드)에서 바뀐다.
using namespace rocks;
namespace package_remap_tests_file {

using namespace rocks::asset_test;
using asset_fixture::ComboAsset;
using asset_fixture::ComboEditorAsset;
using asset_fixture::ComboSoft;

namespace {

// 원본 패키지와 참조 대상이다. 바꾸는 쪽(Hard·EditorOnly·Soft)의 사본 id는 원본 id보다 작게 두고
// 그대로 두는 Kept를 그 사이에 둬서 import 차례가 바뀐 id로 정렬됐는지 보이게 한다(원본 id로
// 정렬하면 Kept가 사본들 앞에 온다).
constexpr uint64 SourceId = 0xe50;
constexpr uint64 CopyId = 0xe51;
constexpr uint64 HardId = 0xe60;
constexpr uint64 EditorId = 0xe61;
constexpr uint64 SoftId = 0xe62;
constexpr uint64 KeptId = 0xe30;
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
    // 바뀐 id 순이면 HardCopy·EditorCopy(e10·e11)가 Kept(e30) 앞이다.
    REQUIRE(!contents.imports.IsEmpty());
    CHECK(contents.imports[0].asset == FixedId(HardCopyId));
    CHECK(contents.imports[contents.imports.Size() - 1].asset == FixedId(KeptId));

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
// 지금 id 항목의 to가 duplicateId가 아님·다른 항목의 to가 duplicateId·to 겹침·to가 다른 from·to가
// 지금 id·duplicateId 없음·쿠킹 패키지. 쓰기 때 to가 바꾸지 않은 import 대상 id면(두 패키지가 한
// id) InvalidArgument다. 지금 id → duplicateId 항목은 받는다(여러 사본이 같은 표를 쓴다).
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
    const PackageAssetRemap sameTarget[] = {{first, target}, {second, target}};
    const PackageAssetRemap ontoFrom[] = {{first, second}, {second, target}};
    const PackageAssetRemap ontoSource[] = {{first, FixedId(SourceId)}};
    const Span<const PackageAssetRemap> rejected[] = {unsorted, repeated,  nullFrom, nullTo,
                                                      inPlace,  self,      ontoCopy, sameTarget,
                                                      ontoFrom, ontoSource};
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

    // Hard 참조 둘(HardId·KeptId)을 가진 패키지에서 HardId → KeptId면 두 import 패키지가 한 id다.
    ObjectRegistry& registry = *env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    RootRef<Package> referrerPackage;
    RootRef<Package> hardPackage;
    RootRef<Package> keptPackage;
    const ObjectHandle referrer = MakeRemapAsset(registry, SourceId + 1, referrerPackage);
    const ObjectHandle hard = MakeRemapAsset(registry, HardId, hardPackage);
    const ObjectHandle kept = MakeRemapAsset(registry, KeptId, keptPackage);
    REQUIRE(!referrer.IsNull() && !hard.IsNull() && !kept.IsNull());
    TestAsset* referrerValue = Pointer<TestAsset>(registry, referrer);
    REQUIRE(referrerValue != nullptr);
    REQUIRE(registry.SetReference(access, referrer, referrerValue->hard, hard));
    REQUIRE(registry.SetReference(access, referrer, referrerValue->typed, kept));
    const PackageAssetRemap merging[] = {{FixedId(HardId), FixedId(KeptId)}};
    PackageWriteOptions collide = EditorOptions();
    collide.duplicateId = FixedId(CopyId);
    collide.referenceRemap = merging;
    CHECK(RejectsRemap(env, referrerPackage.Handle(), collide));
}

// Soft 값의 모든 자리(중첩 struct 안 값·Array 원소·고정 배열·Map 키·Map 값·Set 원소, 클래스 필드)와
// EditorOnly Soft 필드가 표대로 바뀐다. 표에 없는 값(Kept)은 그대로이고, 공유 표의 자기 값은 사본
// id다(자기 항목 → duplicateId). Dependencies에는 바뀐 id와 Kept만 있다(자기 의존은 빠진다).
TEST(AssetPackage_ReferenceRemapSoftPlaces) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const AssetId self = FixedId(SourceId);
    const AssetId hard = FixedId(HardId);
    const AssetId soft = FixedId(SoftId);
    const AssetId kept = FixedId(KeptId);
    const AssetId copy = FixedId(CopyId);
    const AssetId hardCopy = FixedId(HardCopyId);
    const AssetId softCopy = FixedId(SoftCopyId);

    auto made = NewPackage(registry, access, self, PackageKind::Editor);
    REQUIRE(made);
    RootRef<Package> package = Move(made.Value());
    const ObjectHandle asset =
        Make<ComboAsset>(registry, GeneratedType<ComboAsset>::Id(), package.Handle(), "");
    REQUIRE(!asset.IsNull());
    const auto assign = [](SoftObjectRef<Object>& out, AssetId id) noexcept {
        return out.TryAssign(id, "").IsOk();
    };
    const auto temporary = [&env, &assign](AssetId id, bool& ok) noexcept {
        SoftObjectRef<Object> value(env.allocator);
        ok = ok && assign(value, id);
        return value;
    };
    REQUIRE(WithBorrow<ComboAsset>(registry, asset, [&](ComboAsset& value) noexcept {
        ComboSoft& places = value.values.cSoft;
        bool ok = assign(places.value, hard) && assign(places.fixed[0], soft) &&
                  assign(places.fixed[1], kept) && assign(value.fSoft, self);
        ok = ok && places.array.TryPushBack(temporary(hard, ok)).IsOk();
        ok = ok && places.array.TryPushBack(temporary(kept, ok)).IsOk();
        ok = ok && places.array.TryPushBack(temporary(self, ok)).IsOk();
        ok = ok && places.keyed.Insert(temporary(hard, ok), 1).IsOk();
        ok = ok && places.keyed.Insert(temporary(kept, ok), 2).IsOk();
        ok = ok && places.mapped.Insert(1, temporary(soft, ok)).IsOk();
        ok = ok && places.mapped.Insert(2, temporary(self, ok)).IsOk();
        ok = ok && places.set.Add(temporary(soft, ok)).IsOk();
        ok = ok && places.set.Add(temporary(kept, ok)).IsOk();
        return ok;
    }));

    const PackageAssetRemap remap[] = {{self, copy}, {hard, hardCopy}, {soft, softCopy}};
    Array<uint8> copied = WriteRemapped(env, package.Handle(), remap);
    REQUIRE(!copied.IsEmpty());
    {
        auto read =
            ReadPackage(env.allocator, copied.View(), LoadOptions(PackageKind::Editor).read);
        REQUIRE(read);
        const PackageContents& contents = read.Value();
        CHECK(FindDependency(contents, hardCopy) != nullptr &&
              FindDependency(contents, softCopy) != nullptr &&
              FindDependency(contents, kept) != nullptr);
        CHECK(FindDependency(contents, hard) == nullptr &&
              FindDependency(contents, soft) == nullptr &&
              FindDependency(contents, self) == nullptr &&
              FindDependency(contents, copy) == nullptr);
        CHECK(contents.dependencies.Size() == 3);
    }

    // 읽어 들인 값으로 자리마다 본다(Soft만 있어 해석기가 필요 없다).
    Array<uint8> files[] = {Move(copied)};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(LoadAll(env, *env.target, files, PackageKind::Editor, nullptr, roots, handles));
    auto representative = env.target->FindObject(env.target->OwnerAccess(), handles[0], "");
    REQUIRE(representative);
    const ComboAsset* loaded = Pointer<ComboAsset>(*env.target, representative.Value());
    REQUIRE(loaded != nullptr);
    const ComboSoft& places = loaded->values.cSoft;
    CHECK(places.value.asset == hardCopy);
    CHECK(places.fixed[0].asset == softCopy && places.fixed[1].asset == kept);
    REQUIRE(places.array.Size() == 3);
    CHECK(places.array[0].asset == hardCopy && places.array[1].asset == kept &&
          places.array[2].asset == copy);
    CHECK(loaded->fSoft.asset == copy);
    usize keys = 0;
    bool keyedRight = true;
    places.keyed.ForEach([&](const SoftObjectRef<Object>& key, const int32& number) noexcept {
        keyedRight = keyedRight &&
                     ((key.asset == hardCopy && number == 1) || (key.asset == kept && number == 2));
        ++keys;
    });
    CHECK(keys == 2 && keyedRight);
    usize mappedCount = 0;
    bool mappedRight = true;
    places.mapped.ForEach([&](const int32& number, const SoftObjectRef<Object>& item) noexcept {
        mappedRight = mappedRight && ((number == 1 && item.asset == softCopy) ||
                                      (number == 2 && item.asset == copy));
        ++mappedCount;
    });
    CHECK(mappedCount == 2 && mappedRight);
    usize members = 0;
    bool setRight = true;
    places.set.ForEach([&](const SoftObjectRef<Object>& member) noexcept {
        setRight = setRight && (member.asset == softCopy || member.asset == kept);
        ++members;
    });
    CHECK(members == 2 && setRight);

    // EditorOnly Soft 필드도 바뀌고 EditorOnly 의존이다.
    auto editorMade = NewPackage(registry, access, FixedId(SourceId + 2), PackageKind::Editor);
    REQUIRE(editorMade);
    RootRef<Package> editorPackage = Move(editorMade.Value());
    const ObjectHandle editorAsset = Make<ComboEditorAsset>(
        registry, GeneratedType<ComboEditorAsset>::Id(), editorPackage.Handle(), "");
    REQUIRE(!editorAsset.IsNull());
    REQUIRE(
        WithBorrow<ComboEditorAsset>(registry, editorAsset, [&](ComboEditorAsset& value) noexcept {
            return assign(value.fSoft, soft);
        }));
    const PackageAssetRemap editorRemap[] = {{soft, softCopy}};
    const Array<uint8> editorCopied = WriteRemapped(env, editorPackage.Handle(), editorRemap);
    REQUIRE(!editorCopied.IsEmpty());
    auto editorRead =
        ReadPackage(env.allocator, editorCopied.View(), LoadOptions(PackageKind::Editor).read);
    REQUIRE(editorRead);
    const PackageDependencyEntry* editorDependency = FindDependency(editorRead.Value(), softCopy);
    REQUIRE(editorDependency != nullptr);
    CHECK(editorDependency->kind == PackageDependencyKind::EditorOnly);
    CHECK(FindDependency(editorRead.Value(), soft) == nullptr);
}

} // namespace package_remap_tests_file
