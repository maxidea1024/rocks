#include "DeclaredSubobjectTestSupport.h"
#include "ErrorLogCapture.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageClassDefaults.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/NFailAllocator.h>

// 패키지에 선언 subobject를 저장하는 시험이다(Docs/Design/AssetSystem 5.8절): 새 에셋과 읽은 에셋이
// 같은 객체를 갖는지, 왕복과 두 번 저장의 byte, 섹션 버전, 값 차이와 override, 깨진 파일의 규칙마다
// 하나, 빼는 객체, 선언 안의 선언, 저장 뒤 클래스가 바뀐 경우, 기본값 지문, 의존 목록, 할당 실패.
using namespace rocks;
namespace package_declared_subobject_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr int32 BodyDefault = 11;
constexpr int32 HandDefault = 22;
constexpr uint32 DeclaredFlag = static_cast<uint32>(PackageExportFlags::DeclaredSubobject);
constexpr uint32 ExportsSection = static_cast<uint32>(PackageSectionKind::Exports);

TypeId DeclaredAssetType() noexcept {
    return GeneratedType<DeclaredAsset>::Id();
}

// 저장 집합 밖 참조를 null로 쓰는 hook이다.
struct NullExternals final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Null);
    }
};

// 고친 값을 가진 에셋을 만든다. 구조: 대표 에셋 → body·hand·target(선언), extra(보통 객체).
bool MakeEdited(DeclaredEnv& env, uint64 id, DeclaredLive& live) noexcept {
    if (!NewDeclared(env, FixedId(id), DeclaredAssetType(), live)) {
        return false;
    }

    const ObjectHandle extra =
        Make<DeclaredPart>(*env.registry, GeneratedType<DeclaredPart>::Id(), live.asset, "extra");
    DeclaredAsset* asset = DeclaredOf(env, live);
    if (extra.IsNull() || asset == nullptr) {
        return false;
    }

    DeclaredPart* hand = PartOf(env, asset->arm.Handle());
    if (hand == nullptr) {
        return false;
    }

    asset->level = 5;
    hand->level = 99;
    return hand->soft.TryAssign(FixedId(id + 1), StringView()).IsOk() &&
           env.registry->SetReference(env.Access(), live.asset, asset->extra, extra).IsOk() &&
           env.registry
               ->SetReference(env.Access(), asset->arm.Handle(), hand->link, asset->body.Handle())
               .IsOk() &&
           env.registry
               ->SetReference(env.Access(), extra, PartOf(env, extra)->link, asset->arm.Handle())
               .IsOk();
}

// file의 Exports 섹션 버전이다(없으면 0).
uint32 ExportsVersion(Allocator& allocator, const Array<uint8>& file) noexcept {
    EditablePackage edit(allocator);
    if (!edit.Parse(file.View())) {
        return 0;
    }

    const EditableSection* section = edit.Find(PackageSectionKind::Exports);
    return section != nullptr ? section->schemaVersion : 0;
}

// file의 Exports를 entries와 version으로 바꾼 패키지다. cut은 섹션 끝에서 덜어 낼 byte 수다.
Array<uint8> WithExports(Allocator& allocator, const Array<uint8>& file,
                         Span<const PackageExportEntry> entries, uint32 version,
                         usize cut = 0) noexcept {
    EditablePackage edit(allocator);
    Array<uint8> bytes = ExportsBytes(allocator, entries, static_cast<uint32>(entries.Size()));
    if (!edit.Parse(file.View()) || bytes.Size() < cut ||
        !edit.Replace(PackageSectionKind::Exports, bytes.View().Slice(0, bytes.Size() - cut))) {
        return Array<uint8>(allocator);
    }

    edit.Find(PackageSectionKind::Exports)->schemaVersion = version;
    return edit.Build();
}

bool HasSoft(const PackageContents& contents, AssetId target) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == target && entry.kind == PackageDependencyKind::Soft) {
            return true;
        }
    }

    return false;
}

// 저장한 파일을 다른 모양의 클래스로 읽은 결과다.
struct Reopened {
    explicit Reopened(DeclaredShape shape) noexcept : env(shape) {
    }

    DeclaredEnv env;
    DeclaredLive live;
    AssetDiagnostic failure;
};

} // namespace

// 편집기가 새로 만든 에셋도 읽은 에셋처럼 선언 subobject를 가진다. 소유 클래스가 정한 값이 들어
// 있고, 이름은 도구 이름이다.
TEST(DeclaredSubobjectPackage_NewAssetHasThem) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(1), DeclaredAssetType(), live));
    const DeclaredAsset* asset = DeclaredOf(env, live);
    REQUIRE(asset != nullptr);
    CHECK(asset->declared.Size() == 3);
    CHECK(IsDeclaredObject(env, asset->body.Handle()));
    CHECK(IsDeclaredObject(env, asset->arm.Handle()));
    CHECK(IsDeclaredObject(env, asset->target.Handle()));
    REQUIRE(PartOf(env, asset->body.Handle()) != nullptr);
    REQUIRE(PartOf(env, asset->arm.Handle()) != nullptr);
    CHECK(PartOf(env, asset->body.Handle())->level == BodyDefault);
    CHECK(PartOf(env, asset->arm.Handle())->level == HandDefault);
    auto hand = env.registry->FindChild(env.Access(), live.asset, "hand");
    CHECK(hand && hand.Value() == asset->arm.Handle());
}

// 에디터와 쿠킹 패키지를 저장하고 읽는다. 객체를 새로 만들지 않고 소유 객체가 만든 것에 값을
// 넣으므로 출처와 목록이 그대로다. 읽은 것을 다시 저장하면 같은 byte다. 고친 Soft 참조와 소유
// 클래스가 정한 Soft 참조는 의존 목록에 있고, 하위 객체 타입의 기본값에만 있는 것은 없다.
TEST(DeclaredSubobjectPackage_RoundTrip) {
    const PackageKind kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    for (PackageKind kind : kinds) {
        DeclaredEnv env;
        REQUIRE(env.Ready());
        DeclaredLive live;
        REQUIRE(MakeEdited(env, 10, live));
        const Array<uint8> bytes = WriteDeclared(env, live, kind);
        REQUIRE(!bytes.IsEmpty());
        CHECK(ExportsVersion(env.allocator, bytes) == PackageExportsSubobjectSchemaVersion);
        auto contents = ReadStructure(env.allocator, bytes, kind);
        REQUIRE(contents);
        const Array<PackageExportEntry>& exports = contents.Value().exports;
        REQUIRE(exports.Size() == 5);
        const usize hand = FindExport(exports, "hand");
        const usize extra = FindExport(exports, "extra");
        REQUIRE(hand < exports.Size() && extra < exports.Size());
        CHECK(exports[hand].flags == DeclaredFlag);
        CHECK(exports[hand].subobjectId == DeclaredField("arm"));
        CHECK(exports[hand].type == GeneratedType<DeclaredPart>::Id());
        CHECK(exports[extra].flags == 0 && exports[extra].subobjectId == Guid{});
        CHECK(HasSoft(contents.Value(), FixedId(11)));
        CHECK(HasSoft(contents.Value(), asset_fixture::DeclaredSoftTarget));
        CHECK(!HasSoft(contents.Value(), asset_fixture::TestSoftDefaultTarget));

        DeclaredEnv other;
        REQUIRE(other.Ready());
        DeclaredLive loaded;
        REQUIRE(LoadDeclared(other, bytes, kind, loaded));
        CHECK(!loaded.readOnly);
        const DeclaredAsset* asset = DeclaredOf(other, loaded);
        REQUIRE(asset != nullptr);
        CHECK(asset->level == 5 && asset->declared.Size() == 3);
        const DeclaredPart* arm = PartOf(other, asset->arm.Handle());
        const DeclaredPart* body = PartOf(other, asset->body.Handle());
        const DeclaredPart* added = PartOf(other, asset->extra.Handle());
        REQUIRE(arm != nullptr && body != nullptr && added != nullptr);
        CHECK(IsDeclaredObject(other, asset->arm.Handle()));
        CHECK(!IsDeclaredObject(other, asset->extra.Handle()));
        CHECK(arm->level == 99 && body->level == BodyDefault);
        CHECK(arm->soft.asset == FixedId(11));
        REQUIRE(TargetOf(other, loaded) != nullptr);
        CHECK(TargetOf(other, loaded)->target.asset == asset_fixture::DeclaredSoftTarget);
        CHECK(arm->link.Handle() == asset->body.Handle());
        CHECK(added->link.Handle() == asset->arm.Handle());
        const Array<uint8> again = WriteDeclared(other, loaded, kind);
        CHECK(SameBytes(bytes.View(), again.View()));
    }
}

// 새로 만든 에셋을 저장하고, 다시 열어 고친 뒤 또 저장한다. 5.8절 이전에는 두 번째 저장이
// 거부됐다.
TEST(DeclaredSubobjectPackage_NewAssetSavesAgain) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(20), DeclaredAssetType(), live));
    const Array<uint8> first = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!first.IsEmpty());
    DeclaredEnv second;
    REQUIRE(second.Ready());
    DeclaredLive reopened;
    REQUIRE(LoadDeclared(second, first, PackageKind::Editor, reopened));
    REQUIRE(DeclaredOf(second, reopened) != nullptr);
    DeclaredPart* body = PartOf(second, DeclaredOf(second, reopened)->body.Handle());
    REQUIRE(body != nullptr);
    CHECK(body->level == BodyDefault);
    body->level = 77;
    const Array<uint8> edited = WriteDeclared(second, reopened, PackageKind::Editor);
    REQUIRE(!edited.IsEmpty());
    DeclaredEnv third;
    REQUIRE(third.Ready());
    DeclaredLive last;
    REQUIRE(LoadDeclared(third, edited, PackageKind::Editor, last));
    REQUIRE(DeclaredOf(third, last) != nullptr);
    CHECK(PartOf(third, DeclaredOf(third, last)->body.Handle())->level == 77);
    CHECK(PartOf(third, DeclaredOf(third, last)->arm.Handle())->level == HandDefault);
}

// 선언이 없는 패키지의 Exports는 버전 1 그대로다.
TEST(DeclaredSubobjectPackage_PlainPackageKeepsVersion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    auto package = NewPackage(*env.source, env.source->OwnerAccess(), FixedId(30));
    REQUIRE(package);
    REQUIRE(!Make<TestAsset>(*env.source, TestAssetType(), package.Value().Handle(), "").IsNull());
    const Array<uint8> bytes =
        Write(env.allocator, *env.source, package.Value().Handle(), EditorOptions());
    REQUIRE(!bytes.IsEmpty());
    CHECK(ExportsVersion(env.allocator, bytes) == PackageSectionSchemaVersion);
}

// 값은 소유 클래스가 정한 기본값과 견준다. 그 값과 같으면 파일에 없고, 하위 객체 타입의 기본값으로
// 되돌린 값은 파일에 남는다. 편집기가 고친 것으로 적어 둔 필드는 기본값과 같아도 남는다.
TEST(DeclaredSubobjectPackage_SavesOnlyDifferences) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(40), DeclaredAssetType(), live));
    DeclaredAsset* asset = DeclaredOf(env, live);
    REQUIRE(asset != nullptr);
    const ObjectHandle bodyHandle = asset->body.Handle();
    // name export에 저장된 필드 수다.
    const auto stored = [&](const Array<uint8>& bytes, StringView name) noexcept {
        PackageLoadOptions options = LoadOptions(PackageKind::Editor);
        options.collectPresent = true;
        PackageLoadState state(env.allocator, *env.registry, env.types, env.Access(), options);
        if (!state.Prepare(Copy(env.allocator, bytes.View()))) {
            return MaxSize;
        }

        const usize node = FindExport(state.Contents().exports, name);
        usize count = 0;
        for (usize index = 0; index < state.PresentCount(); ++index) {
            count += state.PresentObject(index) == node ? 1 : 0;
        }

        return count;
    };
    const Array<uint8> untouched = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!untouched.IsEmpty());
    CHECK(stored(untouched, "body") == 0 && stored(untouched, "hand") == 0);

    // 편집기가 고친 것으로 적어 둔 필드.
    struct OneObject final : GraphOverrides {
        OneObject(ObjectHandle objectIn, const OverrideSet& setIn) noexcept
            : object(objectIn), set(setIn) {
        }

        const OverrideSet* Find(ObjectHandle asked) const noexcept override {
            return asked == object ? &set : nullptr;
        }

        ObjectHandle object;
        const OverrideSet& set;
    };

    Guid level{};
    for (const FieldSchema& field : GeneratedType<DeclaredPart>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("level")) {
            level = field.id;
        }
    }

    OverrideSet set(env.allocator);
    REQUIRE(set.Add(Span<const Guid>(&level, 1)));
    const OneObject overrides(bodyHandle, set);
    PackageWriteOptions options = EditorOptions();
    options.overrides = &overrides;
    const Array<uint8> kept = Write(env.allocator, *env.registry, live.root.Handle(), options);
    REQUIRE(!kept.IsEmpty());
    CHECK(stored(kept, "body") == 1 && stored(kept, "hand") == 0);

    // 타입의 기본값 0으로 되돌린다.
    PartOf(env, bodyHandle)->level = 0;
    const Array<uint8> reverted = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!reverted.IsEmpty());
    CHECK(stored(reverted, "body") == 1);
    DeclaredEnv other;
    REQUIRE(other.Ready());
    DeclaredLive loaded;
    REQUIRE(LoadDeclared(other, reverted, PackageKind::Editor, loaded));
    REQUIRE(DeclaredOf(other, loaded) != nullptr);
    CHECK(PartOf(other, DeclaredOf(other, loaded)->body.Handle())->level == 0);
}

// 선언 subobject의 Soft 참조는 소유 클래스가 정한 값과 견준다. 그 타입의 기본값으로 되돌리면
// 파일에 남고, 소유 클래스가 정한 대상은 의존 목록에서 빠진다. 비워도 같다.
TEST(DeclaredSubobjectPackage_SoftReferenceComparesWithTheOwner) {
    const PackageKind kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    const AssetId values[] = {asset_fixture::TestSoftDefaultTarget, AssetId{}};
    for (PackageKind kind : kinds) {
        for (AssetId value : values) {
            DeclaredEnv env;
            REQUIRE(env.Ready());
            DeclaredLive live;
            REQUIRE(NewDeclared(env, FixedId(50), DeclaredAssetType(), live));
            REQUIRE(TargetOf(env, live) != nullptr);
            REQUIRE(TargetOf(env, live)->target.TryAssign(value, StringView()));
            const Array<uint8> bytes = WriteDeclared(env, live, kind);
            REQUIRE(!bytes.IsEmpty());
            auto contents = ReadStructure(env.allocator, bytes, kind);
            REQUIRE(contents);
            CHECK(HasSoft(contents.Value(), asset_fixture::TestSoftDefaultTarget) ==
                  !value.IsNull());
            CHECK(!HasSoft(contents.Value(), asset_fixture::DeclaredSoftTarget));
            DeclaredEnv other;
            REQUIRE(other.Ready());
            DeclaredLive loaded;
            REQUIRE(LoadDeclared(other, bytes, kind, loaded));
            REQUIRE(TargetOf(other, loaded) != nullptr);
            CHECK(TargetOf(other, loaded)->target.asset == value);
        }
    }
}

// 소유 클래스가 정한 Soft 기본값이 저장 뒤에 바뀐다. 에디터 패키지는 새 기본값으로 열리고, 다시
// 저장하면 의존 목록이 새 대상으로 바뀐다. 쿠킹 패키지는 다시 쿠킹해야 한다.
TEST(DeclaredSubobjectPackage_ChangedSoftDefaultOpens) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(MakeEdited(env, 55, live));
    const Array<uint8> editor = WriteDeclared(env, live, PackageKind::Editor);
    const Array<uint8> cooked = WriteDeclared(env, live, PackageKind::Cooked);
    REQUIRE(!editor.IsEmpty() && !cooked.IsEmpty());
    DeclaredShape shape;
    shape.hook = &HookWithOtherSoft;
    DeclaredEnv other(shape);
    REQUIRE(other.Ready());
    DeclaredLive loaded;
    REQUIRE(LoadDeclared(other, editor, PackageKind::Editor, loaded));
    CHECK(!loaded.readOnly);
    REQUIRE(TargetOf(other, loaded) != nullptr);
    CHECK(TargetOf(other, loaded)->target.asset == OtherSoftTarget);
    const Array<uint8> again = WriteDeclared(other, loaded, PackageKind::Editor);
    REQUIRE(!again.IsEmpty());
    auto contents = ReadStructure(other.allocator, again, PackageKind::Editor);
    REQUIRE(contents);
    CHECK(HasSoft(contents.Value(), OtherSoftTarget));
    CHECK(HasSoft(contents.Value(), FixedId(56)));
    CHECK(!HasSoft(contents.Value(), asset_fixture::DeclaredSoftTarget));
    DeclaredLive refused;
    AssetDiagnostic failure;
    CHECK(!LoadDeclared(other, cooked, PackageKind::Cooked, refused, &failure));
    CHECK(failure.code == AssetDiagnosticCode::UnsupportedVersion);
}

// 깨진 Exports다. 줄마다 규칙 하나를 어기고, 나머지는 옳다.
TEST(DeclaredSubobjectPackage_CorruptExports) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(MakeEdited(env, 60, live));
    const PackageKind kind = PackageKind::Cooked;
    const Array<uint8> file = WriteDeclared(env, live, kind);
    REQUIRE(!file.IsEmpty());
    auto contents = ReadStructure(env.allocator, file, kind);
    REQUIRE(contents);
    const Array<PackageExportEntry>& good = contents.Value().exports;
    const usize body = FindExport(good, "body");
    const usize extra = FindExport(good, "extra");
    const usize hand = FindExport(good, "hand");
    const usize target = FindExport(good, "target");
    REQUIRE(body == 1 && extra == 2 && hand == 3 && target == 4);
    // edit가 고친 항목을 version으로 다시 써서 읽는다.
    const auto read = [&](uint32 version, usize cut, auto&& edit, AssetDiagnostic& failure) {
        Array<PackageExportEntry> entries = CopyEntries(env.allocator, good);
        edit(entries);
        const Array<uint8> bytes = WithExports(env.allocator, file, entries.View(), version, cut);
        failure = {};
        return ReadStructure(env.allocator, bytes, kind, &failure).IsOk();
    };
    const auto corrupt = [&](uint32 version, usize cut, auto&& edit) {
        AssetDiagnostic failure;
        return !read(version, cut, edit, failure) &&
               failure.code == AssetDiagnosticCode::CorruptPackage &&
               failure.section == ExportsSection;
    };
    using Entries = Array<PackageExportEntry>;
    const auto same = [](Entries&) noexcept {};
    AssetDiagnostic failure;
    // 고치지 않은 것과, 선언 subobject 아래의 보통 객체는 읽힌다.
    CHECK(read(2, 0, same, failure));
    CHECK(read(2, 0, [&](Entries& entries) { entries[extra].outerIndex = 2; }, failure));

    // 버전과 비트의 짝.
    CHECK(corrupt(1, 0, same));
    CHECK(corrupt(2, 0, [&](Entries& entries) {
        for (PackageExportEntry& entry : entries) {
            entry.flags &= ~DeclaredFlag;
        }
    }));
    // 대표 에셋이면서 선언 subobject.
    CHECK(corrupt(2, 0, [&](Entries& entries) {
        entries[0].flags |= DeclaredFlag;
        entries[0].subobjectId = Guid{1, 2};
    }));
    CHECK(corrupt(2, 0, [&](Entries& entries) { entries[hand].subobjectId = Guid{}; }));
    // 소유 객체가 선언 subobject다.
    CHECK(corrupt(2, 0, [&](Entries& entries) {
        entries[extra].outerIndex = 2;
        entries[extra].flags = DeclaredFlag;
        entries[extra].subobjectId = Guid{1, 2};
    }));
    CHECK(corrupt(
        2, 0, [&](Entries& entries) { entries[target].subobjectId = entries[hand].subobjectId; }));
    // 이웃하지 않은 둘도 찾는다.
    CHECK(corrupt(
        2, 0, [&](Entries& entries) { entries[target].subobjectId = entries[body].subobjectId; }));
    CHECK(corrupt(2, 0, [&](Entries& entries) { entries[extra].flags = 8; }));
    // 마지막 항목의 Guid가 잘렸다.
    CHECK(corrupt(2, 8, same));
    CHECK(corrupt(2, 16, same));

    // 모르는 버전은 손상이 아니다.
    const uint32 versions[] = {0, 3};
    for (uint32 version : versions) {
        CHECK(!read(version, 0, same, failure));
        CHECK(failure.code == AssetDiagnosticCode::UnsupportedVersion);
    }
}

// 항목의 타입이 Record에 적힌 타입과 다르면 손상이다. 지금 클래스의 타입과 다른 것과 가려야 한다.
TEST(DeclaredSubobjectPackage_ExportTypeMustMatchTheRecord) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(70), DeclaredAssetType(), live));
    const Array<uint8> file = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!file.IsEmpty());
    auto contents = ReadStructure(env.allocator, file, PackageKind::Editor);
    REQUIRE(contents);
    Array<PackageExportEntry> entries = CopyEntries(env.allocator, contents.Value().exports);
    const usize hand = FindExport(entries, "hand");
    REQUIRE(hand < entries.Size());
    // 패키지에 이미 있는 타입으로 바꿔 타입 표의 검사를 지나게 한다.
    entries[hand].type = TestSoftDefaultPartType();
    const Array<uint8> bytes = WithExports(env.allocator, file, entries.View(), 2);
    REQUIRE(ReadStructure(env.allocator, bytes, PackageKind::Editor));
    DeclaredLive loaded;
    AssetDiagnostic failure;
    CHECK(!LoadDeclared(env, bytes, PackageKind::Editor, loaded, &failure));
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
}

// 쿠킹에서 뺄 객체에 선언 subobject를 직접 넣으면 거부한다. 읽을 때 기본값으로 다시 생기기
// 때문이다. 소유 객체를 빼면 함께 빠지고, 빼지 않으면 대표 에셋이 아닌 소유 객체도 왕복한다.
TEST(DeclaredSubobjectPackage_ExcludedObjects) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(80), DeclaredAssetType(), live));
    ObjectHandle holder;
    ObjectHandle inner;
    RootRef<Object> holderRoot;
    {
        ConstructionContext transaction(*env.registry, env.Access());
        auto made = transaction.Create<DeclaredHolder>(GeneratedType<DeclaredHolder>::Id(),
                                                       live.asset, "holder");
        REQUIRE(made);
        ObjectHandle parts[MaxClassSubobjects];
        auto count = transaction.CreateDeclaredSubobjects(made.Value(), parts);
        REQUIRE(count && count.Value() == 1);
        holder = made.Value();
        inner = parts[0];
        auto committed = transaction.Commit();
        REQUIRE(committed);
        holderRoot = Move(committed.Value());
    }

    PartOf(env, inner)->level = 8;
    const auto write = [&](Span<const ObjectHandle> excluded, Array<uint8>& bytes) noexcept {
        PackageWriteOptions options = CookedOptions();
        options.excludedObjects = excluded;
        MemoryPackageSink sink(env.allocator);
        auto written = WritePackage(env.allocator, *env.registry, env.Access(), live.root.Handle(),
                                    options, sink);
        bytes = sink.Take();
        return written ? ErrorCode::None : written.Error();
    };
    Array<uint8> bytes(env.allocator);
    const ObjectHandle hand[] = {DeclaredOf(env, live)->arm.Handle()};
    CHECK(write(hand, bytes) == ErrorCode::InvalidArgument);
    const ObjectHandle innerOnly[] = {inner};
    CHECK(write(innerOnly, bytes) == ErrorCode::InvalidArgument);

    // 소유 객체와 함께 넣으면 순서와 상관없이 소유 객체만 넣은 것과 같다.
    const ObjectHandle whole[] = {holder};
    const ObjectHandle ownerFirst[] = {holder, inner};
    const ObjectHandle ownerLast[] = {inner, holder};
    const Span<const ObjectHandle> lists[] = {whole, ownerFirst, ownerLast};
    for (const Span<const ObjectHandle>& list : lists) {
        REQUIRE(write(list, bytes) == ErrorCode::None);
        auto without = ReadStructure(env.allocator, bytes, PackageKind::Cooked);
        REQUIRE(without);
        CHECK(without.Value().exports.Size() == 4);
        CHECK(FindExport(without.Value().exports, "inner") == 4);
    }

    // 다른 객체를 함께 빼는 것은 소유 객체를 빼는 것이 아니다.
    const ObjectHandle unrelated[] = {holder, DeclaredOf(env, live)->arm.Handle()};
    CHECK(write(unrelated, bytes) == ErrorCode::InvalidArgument);

    REQUIRE(write({}, bytes) == ErrorCode::None);
    DeclaredEnv other;
    REQUIRE(other.Ready());
    DeclaredLive loaded;
    REQUIRE(LoadDeclared(other, bytes, PackageKind::Cooked, loaded));
    auto found = other.registry->FindObject(other.Access(), loaded.root.Handle(), "holder.inner");
    REQUIRE(found);
    CHECK(IsDeclaredObject(other, found.Value()));
    CHECK(PartOf(other, found.Value())->level == 8);
}

// 선언 subobject가 다시 선언 subobject를 가지면 두 저장이 모두 거부한다. 읽는 쪽은 소유 객체가
// 보통 객체인 것만 받는다.
TEST(DeclaredSubobjectPackage_NestedDeclarationIsRefused) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    ConstructionContext transaction(*env.registry, env.Access());
    auto package = NewPackage(transaction, FixedId(90), PackageKind::Editor);
    REQUIRE(package);
    auto asset = NewRepresentativeAsset(transaction, package.Value(),
                                        GeneratedType<NestedDeclaredAsset>::Id());
    REQUIRE(asset);
    auto holder = transaction.DeclaredSubobject(asset.Value(), 0);
    REQUIRE(holder);
    ObjectHandle parts[MaxClassSubobjects];
    REQUIRE(transaction.CreateDeclaredSubobjects(holder.Value(), parts));
    auto root = transaction.Commit();
    REQUIRE(root);
    MemoryPackageSink sink(env.allocator);
    CHECK(WritePackage(env.allocator, *env.registry, env.Access(), root.Value().Handle(),
                       EditorOptions(), sink)
              .Error() == ErrorCode::InvalidArgument);
    const ObjectHandle set[] = {asset.Value(), holder.Value(), parts[0]};
    ObjectGraphSaveOptions table;
    table.writeNodeTable = true;
    CHECK(SaveObjectGraphSet(env.allocator, *env.registry, env.Access(), set, table).Error() ==
          ErrorCode::InvalidArgument);
    // 안쪽 선언을 뺀 집합은 저장된다(뺀 객체를 가리키는 값은 null로 쓴다). 거부한 것이 중첩
    // 때문임을 가린다.
    NullExternals nulls;
    table.externals = GraphExternalPolicy::Admit;
    table.hooks = &nulls;
    CHECK(SaveObjectGraphSet(env.allocator, *env.registry, env.Access(),
                             Span<const ObjectHandle>(set, 2), table));
}

// 저장한 뒤 클래스에서 선언이 사라졌다. 값을 조용히 버리지 않고, 깨진 파일이 아니라 읽지 못하는
// 버전이라고 알린다. 로그에 저장한 이름과 소유 타입이 있다.
TEST(DeclaredSubobjectPackage_RemovedDeclarationIsReported) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(100), DeclaredAssetType(), live));
    const Array<uint8> bytes = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!bytes.IsEmpty());
    auto contents = ReadStructure(env.allocator, bytes, PackageKind::Editor);
    REQUIRE(contents);
    DeclaredShape shape;
    shape.withoutHand = true;
    Reopened reopened(shape);
    REQUIRE(reopened.env.Ready());
    ErrorLogCapture logs;
    CHECK(LoadDeclared(reopened.env, bytes, PackageKind::Editor, reopened.live, &reopened.failure)
              .Error() == ErrorCode::Unsupported);
    CHECK(reopened.failure.code == AssetDiagnosticCode::UnsupportedVersion);
    CHECK(reopened.failure.asset == FixedId(100));
    CHECK(reopened.failure.section == ExportsSection);
    CHECK(reopened.failure.detail == FindExport(contents.Value().exports, "hand") + 1);
    CHECK(logs.AnyErrorHas("hand", "DeclaredAsset"));
    CHECK(reopened.env.registry->Stats().liveObjects == 0);
}

// 도구 이름만 바뀌었다. 값은 새 이름의 객체로 간다.
TEST(DeclaredSubobjectPackage_RenamedDeclarationKeepsValues) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(MakeEdited(env, 110, live));
    const Array<uint8> bytes = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!bytes.IsEmpty());
    DeclaredShape shape;
    shape.handName = "grip";
    Reopened reopened(shape);
    REQUIRE(reopened.env.Ready());
    REQUIRE(LoadDeclared(reopened.env, bytes, PackageKind::Editor, reopened.live));
    const DeclaredAsset* asset = DeclaredOf(reopened.env, reopened.live);
    REQUIRE(asset != nullptr);
    CHECK(PartOf(reopened.env, asset->arm.Handle())->level == 99);
    auto grip =
        reopened.env.registry->FindChild(reopened.env.Access(), reopened.live.asset, "grip");
    CHECK(grip && grip.Value() == asset->arm.Handle());
    CHECK(!reopened.env.registry->FindChild(reopened.env.Access(), reopened.live.asset, "hand"));
    // 다시 저장하면 새 이름으로 적힌다.
    const Array<uint8> again = WriteDeclared(reopened.env, reopened.live, PackageKind::Editor);
    auto contents = ReadStructure(env.allocator, again, PackageKind::Editor);
    REQUIRE(contents);
    const usize index = FindExport(contents.Value().exports, "grip");
    REQUIRE(index < contents.Value().exports.Size());
    CHECK(contents.Value().exports[index].subobjectId == DeclaredField("arm"));
}

// 지금 선언의 이름이 파일의 보통 객체와 겹친다(대소문자는 가리지 않는다). 선언이 새로 생긴 경우와
// 이름이 바뀐 경우 모두 두 이름을 로그에 적고 열지 않는다.
TEST(DeclaredSubobjectPackage_NameTakenByAnOrdinaryObject) {
    struct Case {
        DeclaredShape saved;
        DeclaredShape current;
        StringView ordinary;
        StringView declared;
    };

    Case cases[2];
    cases[0].saved.withoutHand = true;
    cases[0].ordinary = "HAND";
    cases[0].declared = "hand";
    cases[1].current.handName = "Grip";
    cases[1].ordinary = "grip";
    cases[1].declared = "Grip";
    for (const Case& one : cases) {
        DeclaredEnv env(one.saved);
        REQUIRE(env.Ready());
        DeclaredLive live;
        REQUIRE(NewDeclared(env, FixedId(120), DeclaredAssetType(), live));
        REQUIRE(!Make<DeclaredPart>(*env.registry, GeneratedType<DeclaredPart>::Id(), live.asset,
                                    one.ordinary)
                     .IsNull());
        const Array<uint8> bytes = WriteDeclared(env, live, PackageKind::Editor);
        REQUIRE(!bytes.IsEmpty());
        auto contents = ReadStructure(env.allocator, bytes, PackageKind::Editor);
        REQUIRE(contents);
        Reopened reopened(one.current);
        REQUIRE(reopened.env.Ready());
        ErrorLogCapture logs;
        CHECK(!LoadDeclared(reopened.env, bytes, PackageKind::Editor, reopened.live,
                            &reopened.failure));
        CHECK(reopened.failure.code == AssetDiagnosticCode::UnsupportedVersion);
        CHECK(reopened.failure.section == ExportsSection);
        CHECK(reopened.failure.detail == FindExport(contents.Value().exports, one.ordinary) + 1);
        CHECK(logs.AnyErrorHas(one.ordinary, one.declared));
    }
}

// 선언의 타입이 바뀌었다. 필드는 id로 옮긴다. 새 타입에 없는 값을 버려야 하면 읽기 전용으로 연다.
TEST(DeclaredSubobjectPackage_ChangedTypeMovesFields) {
    DeclaredShape wide;
    wide.wideHand = true;
    {
        DeclaredEnv env;
        REQUIRE(env.Ready());
        DeclaredLive live;
        REQUIRE(MakeEdited(env, 130, live));
        const Array<uint8> bytes = WriteDeclared(env, live, PackageKind::Editor);
        REQUIRE(!bytes.IsEmpty());
        Reopened reopened(wide);
        REQUIRE(reopened.env.Ready());
        REQUIRE(LoadDeclared(reopened.env, bytes, PackageKind::Editor, reopened.live));
        CHECK(!reopened.live.readOnly);
        const ObjectHandle hand = DeclaredOf(reopened.env, reopened.live)->arm.Handle();
        const auto* part = Pointer<DeclaredWidePart>(*reopened.env.registry, hand);
        REQUIRE(part != nullptr);
        CHECK(part->level == 99 && part->width == 0);
    }

    DeclaredEnv env(wide);
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(MakeEdited(env, 140, live));
    const int32 widths[] = {0, 7};
    for (int32 width : widths) {
        Pointer<DeclaredWidePart>(*env.registry, DeclaredOf(env, live)->arm.Handle())->width =
            width;
        const Array<uint8> bytes = WriteDeclared(env, live, PackageKind::Editor);
        REQUIRE(!bytes.IsEmpty());
        Reopened reopened(DeclaredShape{});
        REQUIRE(reopened.env.Ready());
        REQUIRE(LoadDeclared(reopened.env, bytes, PackageKind::Editor, reopened.live));
        CHECK(reopened.live.readOnly == (width != 0));
        const ObjectHandle hand = DeclaredOf(reopened.env, reopened.live)->arm.Handle();
        CHECK(PartOf(reopened.env, hand)->level == 99);
        CHECK(Pointer<DeclaredWidePart>(*reopened.env.registry, hand) == nullptr);
    }
}

// 저장한 뒤 새로 생긴 선언은 클래스대로 만든다.
TEST(DeclaredSubobjectPackage_NewDeclarationAppears) {
    DeclaredShape before;
    before.withoutHand = true;
    DeclaredEnv env(before);
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(150), DeclaredAssetType(), live));
    CHECK(DeclaredOf(env, live)->arm.Handle().IsNull());
    const Array<uint8> bytes = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!bytes.IsEmpty());
    Reopened reopened(DeclaredShape{});
    REQUIRE(reopened.env.Ready());
    REQUIRE(LoadDeclared(reopened.env, bytes, PackageKind::Editor, reopened.live));
    const DeclaredAsset* asset = DeclaredOf(reopened.env, reopened.live);
    CHECK(asset->declared.Size() == 3 && IsDeclaredObject(reopened.env, asset->arm.Handle()));
    CHECK(PartOf(reopened.env, asset->arm.Handle())->level == HandDefault);
}

// 기본값 지문이다. 소유 타입의 행 하나가 선언의 기본값, 이름, 타입, 수를 모두 덮는다. 선언이 없는
// 타입은 그 클래스 기본값의 지문 그대로다.
TEST(DeclaredSubobjectPackage_FingerprintCoversTheDeclarations) {
    const ClassDefaultsConfiguration configurations[] = {ClassDefaultsConfiguration::Editor,
                                                         ClassDefaultsConfiguration::Cooked};
    DeclaredShape shapes[6];
    shapes[1].handName = "grip";
    shapes[2].withoutHand = true;
    shapes[3].wideHand = true;
    shapes[4].hook = &HookWithOtherHand;
    shapes[5].reversed = true;
    for (ClassDefaultsConfiguration configuration : configurations) {
        ContentHash found[6];
        for (usize index = 0; index < 6; ++index) {
            DeclaredEnv env(shapes[index]);
            REQUIRE(env.Ready());
            auto lease = env.types.Acquire(DeclaredAssetType());
            REQUIRE(lease);
            auto state =
                ResolvePackageClassDefaults(env.types, lease.Value(), configuration, env.allocator);
            REQUIRE(state);
            CHECK(state.Value().availability == ClassDefaultsAvailability::Present);
            found[index] = state.Value().fingerprint;
            auto part = env.types.Acquire(GeneratedType<DeclaredPart>::Id());
            REQUIRE(part);
            auto plain =
                ResolvePackageClassDefaults(env.types, part.Value(), configuration, env.allocator);
            auto record = AcquireClassDefaults(part.Value(), env.allocator);
            REQUIRE(plain && record);
            CHECK(plain.Value().fingerprint == record.Value()->Fingerprint(configuration));
        }

        for (usize index = 1; index < 5; ++index) {
            CHECK(!(found[index] == found[0]));
        }

        // 선언의 순서는 값의 뜻을 바꾸지 않는다.
        CHECK(found[5] == found[0]);
    }

    // 클래스 기본값을 만들 수 없는 소유 타입도 선언이 있으면 행이 있다. 이름이 바뀐 것을 알아야
    // 한다.
    DeclaredShape incomplete[2];
    incomplete[0].incomplete = true;
    incomplete[1].incomplete = true;
    incomplete[1].handName = "grip";
    ContentHash rows[2];
    for (usize index = 0; index < 2; ++index) {
        DeclaredEnv env(incomplete[index]);
        REQUIRE(env.Ready());
        auto lease = env.types.Acquire(DeclaredAssetType());
        REQUIRE(lease);
        auto own = ClassifyClassDefaults(lease.Value(), env.allocator);
        REQUIRE(own && own.Value().availability == ClassDefaultsAvailability::WithoutRecord);
        auto state = ResolvePackageClassDefaults(env.types, lease.Value(),
                                                 ClassDefaultsConfiguration::Editor, env.allocator);
        REQUIRE(state && state.Value().availability == ClassDefaultsAvailability::Present);
        rows[index] = state.Value().fingerprint;
    }

    CHECK(!(rows[0] == rows[1]));
}

// 저장한 행은 같은 함수의 값이고, 읽을 때 그것과 견준다. 선언의 기본값만 바꾼 클래스로 읽으면
// 쿠킹 패키지는 다시 쿠킹하라고 알리고, 에디터 패키지는 지금 기본값으로 읽고 바뀐 타입을 적는다.
TEST(DeclaredSubobjectPackage_ChangedDefaultsAreNoticed) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(NewDeclared(env, FixedId(160), DeclaredAssetType(), live));
    DeclaredShape shape;
    shape.hook = &HookWithOtherHand;
    const PackageKind kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    for (PackageKind kind : kinds) {
        const bool cooked = kind == PackageKind::Cooked;
        const Array<uint8> bytes = WriteDeclared(env, live, kind);
        REQUIRE(!bytes.IsEmpty());
        auto contents = ReadStructure(env.allocator, bytes, kind);
        REQUIRE(contents);
        auto lease = env.types.Acquire(DeclaredAssetType());
        REQUIRE(lease);
        auto expected = ResolvePackageClassDefaults(env.types, lease.Value(),
                                                    cooked ? ClassDefaultsConfiguration::Cooked
                                                           : ClassDefaultsConfiguration::Editor,
                                                    env.allocator);
        REQUIRE(expected);
        usize rows = 0;
        for (const PackageClassDefaults& row : contents.Value().summary.classDefaults) {
            if (row.type == DeclaredAssetType()) {
                ++rows;
                CHECK(row.fingerprint == expected.Value().fingerprint);
            }
        }

        CHECK(rows == 1);
        Reopened reopened(shape);
        REQUIRE(reopened.env.Ready());
        auto loaded = LoadDeclared(reopened.env, bytes, kind, reopened.live, &reopened.failure);
        if (cooked) {
            CHECK(!loaded);
            CHECK(reopened.failure.code == AssetDiagnosticCode::UnsupportedVersion);
            CHECK(reopened.failure.section == static_cast<uint32>(PackageSectionKind::Summary));
            continue;
        }

        REQUIRE(loaded);
        CHECK(!reopened.live.readOnly);
        const ObjectHandle hand = DeclaredOf(reopened.env, reopened.live)->arm.Handle();
        CHECK(PartOf(reopened.env, hand)->level == 33);
        PackageReadOptions options;
        options.expectedKind = kind;
        options.engineVersion = TestEngineVersion;
        options.types = &reopened.env.types;
        auto judged = ReadPackage(env.allocator, bytes.View(), options);
        REQUIRE(judged);
        REQUIRE(judged.Value().changedDefaults.Size() == 1);
        CHECK(judged.Value().changedDefaults[0] == DeclaredAssetType());
    }
}

// 기본값 레코드를 만들지 못하게 된 클래스로 읽는다. 에디터 패키지는 파일의 값과 객체에 준
// 기본값으로 열리고 그 타입을 적는다. 쿠킹 패키지는 받지 않는다.
TEST(DeclaredSubobjectPackage_UnavailableDefaultsOpen) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(MakeEdited(env, 165, live));
    const Array<uint8> editor = WriteDeclared(env, live, PackageKind::Editor);
    const Array<uint8> cooked = WriteDeclared(env, live, PackageKind::Cooked);
    REQUIRE(!editor.IsEmpty() && !cooked.IsEmpty());
    DeclaredShape shape;
    shape.hook = &HookWithoutRecord;
    Reopened reopened(shape);
    REQUIRE(reopened.env.Ready());
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    options.types = &reopened.env.types;
    auto judged = ReadPackage(env.allocator, editor.View(), options);
    REQUIRE(judged);
    CHECK(judged.Value().changedDefaults.IsEmpty());
    REQUIRE(judged.Value().unavailableDefaults.Size() == 1);
    CHECK(judged.Value().unavailableDefaults[0].type == DeclaredAssetType());
    REQUIRE(LoadDeclared(reopened.env, editor, PackageKind::Editor, reopened.live));
    CHECK(!reopened.live.readOnly);
    const DeclaredAsset* asset = DeclaredOf(reopened.env, reopened.live);
    REQUIRE(asset != nullptr);
    CHECK(PartOf(reopened.env, asset->arm.Handle())->level == 99);
    CHECK(PartOf(reopened.env, asset->body.Handle())->level == BodyDefault);
    REQUIRE(TargetOf(reopened.env, reopened.live) != nullptr);
    CHECK(TargetOf(reopened.env, reopened.live)->target.asset == asset_fixture::DeclaredSoftTarget);
    DeclaredLive refused;
    CHECK(!LoadDeclared(reopened.env, cooked, PackageKind::Cooked, refused, &reopened.failure));
    CHECK(reopened.failure.code == AssetDiagnosticCode::UnsupportedVersion);
}

// 새 에셋을 만들 때와 읽은 패키지를 객체로 만들 때 Registry의 할당을 하나씩 실패시킨다. 실패하면
// 아무것도 남지 않고, 같은 환경에서 다시 하면 된다.
TEST(DeclaredSubobjectPackage_ObjectAllocationFailures) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(MakeEdited(env, 180, live));
    const Array<uint8> bytes = WriteDeclared(env, live, PackageKind::Editor);
    REQUIRE(!bytes.IsEmpty());
    for (uint32 way = 0; way < 2; ++way) {
        DeclaredEnv other;
        REQUIRE(other.Ready());
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            DeclaredLive made;
            other.objects.FailOnAttempt(attempt);
            const Result<void> result =
                way == 0 ? NewDeclared(other, FixedId(181), DeclaredAssetType(), made)
                         : LoadDeclared(other, bytes, PackageKind::Editor, made);
            const bool failed = other.objects.Attempts() >= attempt;
            other.objects.DisableFailure();
            if (!failed) {
                REQUIRE(result);
                const DeclaredAsset* asset = DeclaredOf(other, made);
                REQUIRE(asset != nullptr);
                CHECK(PartOf(other, asset->arm.Handle())->level == (way == 0 ? HandDefault : 99));
                break;
            }

            CHECK(!result && result.Error() == ErrorCode::OutOfMemory);
            CHECK(made.root.Handle().IsNull());
            ++failures;
        }

        CHECK(failures > 5);
    }
}

// 저장, 읽기, 로드 준비의 할당을 하나씩 실패시킨다. 모두 OutOfMemory로 끝나고 진단을 만들지
// 않는다.
TEST(DeclaredSubobjectPackage_AllocationFailures) {
    DeclaredEnv env;
    REQUIRE(env.Ready());
    DeclaredLive live;
    REQUIRE(MakeEdited(env, 170, live));
    test::NFailAllocator failing(env.allocator);
    const PackageKind kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    for (PackageKind kind : kinds) {
        const PackageWriteOptions options =
            kind == PackageKind::Cooked ? CookedOptions() : EditorOptions();
        Array<uint8> bytes(env.allocator);
        // 성공할 때까지 n번째 할당을 실패시키며 부르고, 실패한 횟수를 돌려준다.
        const auto every = [&](auto&& call) {
            uint32 failures = 0;
            for (uint64 attempt = 1;; ++attempt) {
                failing.FailOnAttempt(attempt);
                AssetDiagnostic failure;
                const Result<void> result = call(failure);
                if (failing.Attempts() < attempt) {
                    REQUIRE(result);
                    break;
                }

                CHECK(!result && result.Error() == ErrorCode::OutOfMemory);
                CHECK(failure.code == AssetDiagnosticCode::None);
                ++failures;
            }

            failing.DisableFailure();
            CHECK(failures > 5);
        };
        every([&](AssetDiagnostic& failure) noexcept {
            MemoryPackageSink sink(env.allocator);
            auto written = WritePackage(failing, *env.registry, env.Access(), live.root.Handle(),
                                        options, sink, &failure);
            if (!written) {
                return Result<void>::Failure(written.Error());
            }

            bytes = sink.Take();
            return Result<void>::Success();
        });
        every([&](AssetDiagnostic& failure) noexcept {
            PackageReadOptions read;
            read.expectedKind = kind;
            read.engineVersion = TestEngineVersion;
            read.types = &env.types;
            auto contents = ReadPackage(failing, bytes.View(), read, &failure);
            return contents ? Result<void>::Success() : Result<void>::Failure(contents.Error());
        });
        every([&](AssetDiagnostic& failure) noexcept {
            PackageLoadState state(failing, *env.registry, env.types, env.Access(),
                                   LoadOptions(kind));
            return state.Prepare(Copy(env.allocator, bytes.View()), &failure);
        });
    }
}

} // namespace package_declared_subobject_tests_file
