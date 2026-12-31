#include "AssetIndexCompare.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/EditorDuplicateOptions.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>

// 있는 에셋을 사본으로 교체하는 복제와 임포트 기록을 버리는 복제의 시험이다
// (Docs/Design/AssetSystem 7.1절 31).
namespace rocks::test {
namespace asset_duplicate_overwrite_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

constexpr int32 EditedValue = 99;
constexpr StringView HeroFile = "Hero.rasset";

// 집합이 읽는 것과 같은 옵션이다.
PackageReadOptions EditorRead(const EditorPackageSetConfig& config) noexcept {
    PackageReadOptions options = config.read;
    options.expectedKind = PackageKind::Editor;
    return options;
}

// 열린 Leaf를 닫힌 Hero 위에 복제한다. Villain이 Hero를 가리킨다.
struct OverwriteScene {
    OverwriteScene(AssetEnv& env, Sources& sources) noexcept
        : env(env), scene(env, sources), before(env.allocator) {
        ready = scene.ready && scene.set.Open(FixedId(LeafId)).IsOk();
        TestAsset* const leaf = ready ? Value(LeafId) : nullptr;
        ready = leaf != nullptr;
        if (ready) {
            leaf->value = EditedValue;
            ready = scene.set.MarkDirty(FixedId(LeafId)).IsOk() && Remember();
        }
    }

    TestAsset* Value(uint64 id) noexcept {
        const EditorPackageInfo* const info = scene.set.Find(FixedId(id));
        return info != nullptr ? AssetOf(scene.set, info->package) : nullptr;
    }

    bool Remember() noexcept {
        before.Clear();
        nodes = scene.project.files.NodeCount();
        return before.TryAppend(scene.project.files.Bytes(HeroFile)).IsOk();
    }

    Result<void> Overwrite(StringView path, uint64 id, AssetDiagnostic* failure = nullptr,
                           uint64 source = LeafId) noexcept {
        auto target = scene.project.layout.ParsePath(path);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        EditorDuplicateOptions options;
        options.overwrites = true;
        return scene.set.Duplicate(FixedId(source), target.Value(), FixedId(id), options,
                                   scene.lock, nullptr, failure);
    }

    // Hero의 파일이 앞의 것인지다.
    bool IsKept() noexcept {
        const Span<const uint8> now = scene.project.files.Bytes(HeroFile);
        bool isSame = now.Size() == before.Size();
        for (usize index = 0; isSame && index < now.Size(); ++index) {
            isSame = now[index] == before[index];
        }

        return isSame;
    }

    // 파일의 수가 그대로이고, 임시 파일이 없고, 색인이 파일과 같은지다.
    bool IsClean() noexcept {
        AssetIndex fresh(env.allocator, scene.project.layout);
        return scene.project.files.NodeCount() == nodes && !HasTemporary(scene.project.files) &&
               fresh.Rebuild(scene.project.files, scene.Config(env).read) &&
               SameIndex(fresh, scene.project.index);
    }

    AssetEnv& env;
    SaveScene scene;
    Array<uint8> before;
    usize nodes = 0;
    bool ready = false;
};

// Leaf의 파일을 임포트 기록이 있는 것으로 바꾼다. isOwner면 Leaf가 임포트의 주인이고, 아니면
// Base의 임포트가 만든 것이다.
bool PutLeafRecord(AssetEnv& env, Sources& sources, SaveScene& scene, bool isOwner) noexcept {
    const ImportSourceInput recordSources[] = {{"source", "Raw", "Leaf.png", ContentHash{}, 1}};
    const ImportOutputInput outputs[] = {{"leaf", FixedId(LeafId), IdOf<TestAsset>()}};
    const PackageDependencyEntry owner[] = {
        {FixedId(BaseId), PackageDependencyKind::ImportOwner, TypeId{}, false}};
    ImportRecordInput input;
    input.owner = FixedId(isOwner ? LeafId : BaseId);
    PackageWriteOptions options = EditorOptions();
    if (isOwner) {
        input.importerId = Guid{0x494d50, 4};
        input.importerName = "LeafImporter";
        input.importerVersion = 2;
        input.sources = recordSources;
        input.outputs = outputs;
    } else {
        options.extraDependencies = owner;
    }

    auto record = WriteImportRecord(env.allocator, FixedId(LeafId), input);
    if (!record) {
        return false;
    }

    options.importRecord = record.Value().View();
    const Array<uint8> bytes =
        Write(env.allocator, *env.source, sources.packages[4].Handle(), options);
    scene.project.files.Remove("Leaf.rasset");
    return !bytes.IsEmpty() && scene.project.files.AddFile("Leaf.rasset", bytes.View()) &&
           scene.project.Rebuild();
}

} // namespace asset_duplicate_overwrite_tests_file

// 사본이 원본의 메모리 내용을 담고, 그 에셋을 가리키던 것은 다음에 열 때 새 내용을 본다. 파일의
// 이름은 디스크의 것 그대로다.
TEST(AssetDuplicateOverwrite_ReplacesTheContent) {
    using namespace asset_duplicate_overwrite_tests_file;
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    OverwriteScene test(env, sources);
    REQUIRE(test.ready);
    EditorPackageSet& set = test.scene.set;
    // bulk를 읽은 적이 있으면 파일을 쥔 핸들이 남아 있다.
    REQUIRE(set.Open(FixedId(HeroId)));
    const TestAsset* const old = test.Value(HeroId);
    REQUIRE(old != nullptr);
    CHECK(old->value == HeroValue);
    REQUIRE(set.Find(FixedId(HeroId))->store->Read(old->pixels));
    REQUIRE(set.Close(FixedId(HeroId)));

    AssetDiagnostic failure;
    REQUIRE(test.Overwrite("/Game/HERO", HeroId, &failure));
    CHECK(failure.error == ErrorCode::None);
    CHECK(!test.IsKept() && test.IsClean());
    CHECK(set.Find(FixedId(HeroId)) == nullptr);
    const EditorPackageInfo* const source = set.Find(FixedId(LeafId));
    REQUIRE(source != nullptr);
    CHECK(source->dirty && source->store->IsAttached());
    auto written = ReadPackage(env.allocator, test.scene.project.files.Bytes(HeroFile),
                               EditorRead(test.scene.Config(env)));
    REQUIRE(written);
    CHECK(written.Value().header.assetId == FixedId(HeroId));
    CHECK(written.Value().dependencies.IsEmpty());

    // Villain이 가리키는 것은 새 내용이다.
    REQUIRE(set.Open(FixedId(VillainId)));
    const TestAsset* const made = test.Value(HeroId);
    const TestAsset* const villain = test.Value(VillainId);
    REQUIRE(made != nullptr && villain != nullptr);
    CHECK(made->value == EditedValue);
    CHECK(villain->hard.Handle() == RepresentativeOf(set, HeroId));
    CHECK(villain->typed.Handle() == villain->hard.Handle());
}

// 바꿀 표를 함께 쓴다. 사본이 가리키는 것이 표를 따른다.
TEST(AssetDuplicateOverwrite_FollowsTheRemap) {
    using namespace asset_duplicate_overwrite_tests_file;
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready && scene.project.files.AddFile("Other.rasset", sources.cycleA.View()));
    REQUIRE(scene.project.files.AddFile("Next.rasset", sources.cycleB.View()));
    REQUIRE(scene.project.Rebuild() && scene.set.Open(FixedId(VillainId)));
    auto target = scene.project.layout.ParsePath("/Game/Leaf");
    REQUIRE(target);
    const PackageAssetRemap remap[] = {{FixedId(HeroId), FixedId(CycleAId)}};
    EditorDuplicateOptions options;
    options.remap = remap;
    options.overwrites = true;
    REQUIRE(scene.set.Duplicate(FixedId(VillainId), target.Value(), FixedId(LeafId), options,
                                scene.lock));
    auto written = ReadPackage(env.allocator, scene.project.files.Bytes("Leaf.rasset"),
                               EditorRead(scene.Config(env)));
    REQUIRE(written);
    CHECK(written.Value().header.assetId == FixedId(LeafId));
    REQUIRE(written.Value().dependencies.Size() == 1);
    CHECK(written.Value().dependencies[0].asset == FixedId(CycleAId));
}

// 교체할 수 없는 대상이면 아무것도 바꾸지 않고 까닭을 알린다.
TEST(AssetDuplicateOverwrite_RejectsOtherTargets) {
    using namespace asset_duplicate_overwrite_tests_file;
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    OverwriteScene test(env, sources);
    REQUIRE(test.ready);
    MemoryFileSystem& files = test.scene.project.files;
    PackageWriteOptions readOnly = EditorOptions();
    readOnly.customVersions = UnknownCustomVersions;
    const Array<uint8> derived =
        Write(env.allocator, *env.source, sources.packages[1].Handle(), readOnly);
    files.Remove("Derived.rasset");
    REQUIRE(!derived.IsEmpty() && files.AddFile("Derived.rasset", derived.View()));
    REQUIRE(files.AddFile("Twin.rasset", sources.villain.View()));
    REQUIRE(files.AddFile("Cycle.rasset", sources.cycleA.View()));
    REQUIRE(files.AddFile("CYCLE.rasset", sources.cycleB.View()));
    REQUIRE(test.scene.project.Rebuild() && test.Remember());
    const auto rejects = [&](StringView path, uint64 id, ErrorCode error,
                             AssetDiagnosticCode code) noexcept {
        AssetDiagnostic failure;
        const auto made = test.Overwrite(path, id, &failure);
        return !made && made.Error() == error && failure.code == code &&
               failure.asset == FixedId(LeafId) && failure.related == FixedId(id) &&
               test.IsKept() && test.IsClean();
    };
    CHECK(rejects("/Game/Leaf", LeafId, ErrorCode::InvalidArgument, AssetDiagnosticCode::None));
    CHECK(rejects("/Game/Hero", NowhereId, ErrorCode::NotFound, AssetDiagnosticCode::None));
    CHECK(rejects("/Game/Villain", VillainId, ErrorCode::AlreadyExists,
                  AssetDiagnosticCode::DuplicateAssetId));
    // 빈 자리와 다른 에셋의 자리다.
    CHECK(rejects("/Game/Hero2", HeroId, ErrorCode::AlreadyExists,
                  AssetDiagnosticCode::DuplicatePath));
    CHECK(rejects("/Game/Base", HeroId, ErrorCode::AlreadyExists,
                  AssetDiagnosticCode::DuplicatePath));
    // 대소문자만 다른 두 파일이 한 자리를 다툰다.
    CHECK(rejects("/Game/Cycle", CycleAId, ErrorCode::AlreadyExists,
                  AssetDiagnosticCode::DuplicatePath));
    CHECK(rejects("/Game/Derived", DerivedId, ErrorCode::Unsupported,
                  AssetDiagnosticCode::NewerVersion));
    CHECK(rejects("/Game/Base", BaseId, ErrorCode::TypeMismatch, AssetDiagnosticCode::None));
    REQUIRE(test.scene.set.Open(FixedId(HeroId)));
    CHECK(rejects("/Game/Hero", HeroId, ErrorCode::Busy, AssetDiagnosticCode::None));

    // 저장하지 않은 새 에셋도 열려 있는 것이다.
    auto fresh = test.scene.project.layout.ParsePath("/Game/Fresh");
    REQUIRE(fresh);
    REQUIRE(test.scene.set.Create(fresh.Value(), IdOf<TestAsset>(), FixedId(SoftOnlyId)));
    CHECK(rejects("/Game/Fresh", SoftOnlyId, ErrorCode::Busy, AssetDiagnosticCode::None));

    // 닫으면 된다.
    REQUIRE(test.scene.set.Close(FixedId(HeroId)));
    REQUIRE(test.Overwrite("/Game/Hero", HeroId));
    CHECK(!test.IsKept() && test.IsClean());
}

// 바꿀 파일이 없어진 에셋을 가리켜도 된다. 저장은 되지 않는다. 읽기 전용이면 둘 다 안 된다.
TEST(AssetDuplicateOverwrite_LooksAtTheFileFirst) {
    using namespace asset_duplicate_overwrite_tests_file;
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    OverwriteScene test(env, sources);
    REQUIRE(test.ready);
    test.scene.project.files.Remove("Base.rasset");
    REQUIRE(test.scene.project.Rebuild());
    EditorPackageSet& set = test.scene.set;
    const AssetId hero = FixedId(HeroId);
    REQUIRE(set.CheckReplaceable(hero).Error() == ErrorCode::NotFound);
    REQUIRE(set.Open(hero));
    REQUIRE(!set.Find(hero)->openUnresolved.IsEmpty());
    AssetDiagnostic failure;
    CHECK(set.CheckWritable(hero, &failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(set.CheckReplaceable(hero));
    test.scene.project.files.faults.readOnlyPath = HeroFile.Data();
    CHECK(set.CheckReplaceable(hero, &failure).Error() == ErrorCode::PermissionDenied);
    test.scene.project.files.faults.readOnlyPath = nullptr;
}

// 어디서 실패해도 앞의 파일이 그대로 있다.
TEST(AssetDuplicateOverwrite_KeepsTheFileWhenItFails) {
    using namespace asset_duplicate_overwrite_tests_file;
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    OverwriteScene test(env, sources);
    REQUIRE(test.ready);
    MemoryFileSystem& files = test.scene.project.files;
    platform::FileStatus MemoryFaults::* const steps[] = {
        &MemoryFaults::create, &MemoryFaults::flush, &MemoryFaults::close, &MemoryFaults::replace};
    for (const auto step : steps) {
        files.faults.*step = MemoryError;
        CHECK(!test.Overwrite("/Game/Hero", HeroId));
        files.faults = {};
        CHECK(test.IsKept() && test.IsClean());
    }

    // 쓰다가 실패하는 것과 말없이 망가지는 것이다. 첫 쓰기는 나중에 덮는 헤더의 자리라 망가져도
    // 저장된다.
    for (uint32 MemoryFaults::* const fault :
         {&MemoryFaults::failWriteCall, &MemoryFaults::corruptWriteCall}) {
        files.faults.*fault = files.WriteCalls() + 2;
        CHECK(!test.Overwrite("/Game/Hero", HeroId));
        files.faults = {};
        CHECK(test.IsKept() && test.IsClean());
    }

    REQUIRE(test.Overwrite("/Game/Hero", HeroId));
    CHECK(!test.IsKept() && test.IsClean());
}

TEST(AssetDuplicateOverwrite_KeepsTheFileWithoutMemory) {
    using namespace asset_duplicate_overwrite_tests_file;
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SaveScene scene(env, sources);
    REQUIRE(scene.ready);
    auto target = scene.project.layout.ParsePath("/Game/Hero");
    REQUIRE(target);
    EditorDuplicateOptions options;
    options.overwrites = true;
    options.dropsImportRecord = true;
    uint32 failures = 0;
    bool isDone = false;
    for (uint64 attempt = 1; !isDone; ++attempt) {
        TaggedFailAllocator failing(env.allocator);
        EditorPackageSet set(failing, scene.Config(env));
        REQUIRE(set.Initialize() && set.Open(FixedId(LeafId)));
        failing.FailOnAttempt(attempt);
        const auto made =
            set.Duplicate(FixedId(LeafId), target.Value(), FixedId(HeroId), options, scene.lock);
        isDone = !failing.Failed();
        const bool isSwallowed = failing.FailedTag() == GcReferenceTableTag;
        failing.DisableFailure();
        CHECK(made.IsOk() == (isDone || isSwallowed));
        CHECK(made || made.Error() == ErrorCode::OutOfMemory);
        CHECK(!HasTemporary(scene.project.files));
        const usize bytes = scene.project.files.Bytes(HeroFile).Size();
        CHECK((bytes == sources.hero.Size()) == !made);
        AssetIndex fresh(env.allocator, scene.project.layout);
        REQUIRE(fresh.Rebuild(scene.project.files, scene.Config(env).read));
        CHECK(SameIndex(fresh, scene.project.index));
        failures += made ? 0 : 1;
        if (made && !isDone) {
            scene.project.files.Remove(HeroFile);
            REQUIRE(scene.project.files.AddFile(HeroFile, sources.hero.View()));
            REQUIRE(scene.project.Rebuild());
        }
    }

    CHECK(failures != 0);
}

// 버리라고 하면 임포트 기록도, 기록을 버렸다는 경고도 없다. 원본은 그대로다.
TEST(AssetDuplicate_DropsTheImportRecordWhenAsked) {
    using namespace asset_duplicate_overwrite_tests_file;
    for (const bool isOwner : {true, false}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        Sources sources(env.allocator);
        REQUIRE(MakeSources(env, sources));
        SaveScene scene(env, sources);
        REQUIRE(scene.ready && PutLeafRecord(env, sources, scene, isOwner));
        REQUIRE(scene.set.Open(FixedId(LeafId)));
        EditorDuplicateOptions options;
        options.dropsImportRecord = true;
        for (const bool overwrites : {false, true}) {
            options.overwrites = overwrites;
            auto target =
                scene.project.layout.ParsePath(overwrites ? "/Game/Hero" : "/Game/LeafCopy");
            REQUIRE(target);
            const AssetId id = FixedId(overwrites ? HeroId : NowhereId);
            Array<EditorWarning> warnings(env.allocator);
            REQUIRE(scene.set.Duplicate(FixedId(LeafId), target.Value(), id, options, scene.lock,
                                        &warnings));
            CHECK(warnings.IsEmpty());
            auto entry = scene.project.index.FindById(id);
            REQUIRE(entry);
            CHECK(!entry.Value()->importRecord.present);
            CHECK(entry.Value()->dependencies.IsEmpty());
        }

        auto kept = scene.project.index.FindById(FixedId(LeafId));
        REQUIRE(kept);
        CHECK(kept.Value()->importRecord.present);
    }
}

} // namespace rocks::test
