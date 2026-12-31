#include "AssetTestSupport.h"

#include <AssetRuntime/PackageHardDependencies.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetTestFixtures/CombinationAssets.generated.h>
#include <AssetTestFixtures/CombinationAssets.h>
#include <AssetTestFixtures/TestAssets.h>

// 쿠킹 쓰기의 뺄 객체 옵션 시험이다(Docs/Design/AssetSystem/10-Cooker/10.6-ExcludedObjects.ko.md —
// PackageWriteOptions::excludedObjects, CollectPackageHardDependencies): 뺀 객체는 부분 트리째
// export에서 빠지고 그것만 가리키던 다른 패키지는 의존에서 빠진다. 남은 강한 참조는 null로 쓰고
// excludedReferences가 그 수다(weak는 세지 않는다). Required 위치는 거부된다. 중복·겹친 부분 트리는
// 같은 byte다. 에디터 쓰기·대표 에셋·패키지 자신·패키지 밖·null handle은 InvalidArgument다. 미리
// 보기는 실제 쓰기의 Hard 의존과 같다.
using namespace rocks;
namespace package_excluded_objects_tests_file {

using namespace rocks::asset_test;
using asset_fixture::ComboAsset;
using asset_fixture::ComboPart;

namespace {

constexpr uint64 SelfId = 0xE10;
constexpr uint64 GoneTargetId = 0xE11;
constexpr uint64 KeptTargetId = 0xE12;

// 시험 장면이다. 패키지 self의 대표 에셋(ComboAsset) 아래 Kept·Gone이 있고 Gone 아래 GoneChild가
// 있다. Gone은 패키지 goneTarget을, 대표 에셋은 keptTarget을 가리킨다. Kept는 Gone·GoneChild를
// 강하게, 대표 에셋은 Gone을 weak로 가리킨다.
struct Scene {
    RootRef<Package> self;
    RootRef<Package> goneTarget;
    RootRef<Package> keptTarget;
    ObjectHandle asset{};
    ObjectHandle kept{};
    ObjectHandle gone{};
    ObjectHandle goneChild{};
    ObjectHandle goneTargetAsset{};
    ObjectHandle keptTargetAsset{};
};

bool MakeTarget(ObjectRegistry& registry, uint64 id, RootRef<Package>& package,
                ObjectHandle& asset) noexcept {
    auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
    if (!made) {
        return false;
    }

    package = Move(made.Value());
    asset = Make<TestAsset>(registry, TestAssetType(), package.Handle(), "");
    return !asset.IsNull();
}

bool MakeScene(ObjectRegistry& registry, Scene& scene) noexcept {
    const ObjectAccessContext access = registry.OwnerAccess();
    if (!MakeTarget(registry, GoneTargetId, scene.goneTarget, scene.goneTargetAsset) ||
        !MakeTarget(registry, KeptTargetId, scene.keptTarget, scene.keptTargetAsset)) {
        return false;
    }

    auto self = NewPackage(registry, access, FixedId(SelfId), PackageKind::Cooked);
    if (!self) {
        return false;
    }

    scene.self = Move(self.Value());
    scene.asset =
        Make<ComboAsset>(registry, GeneratedType<ComboAsset>::Id(), scene.self.Handle(), "");
    if (scene.asset.IsNull()) {
        return false;
    }

    const TypeId part = GeneratedType<ComboPart>::Id();
    scene.kept = Make<ComboPart>(registry, part, scene.asset, "Kept");
    scene.gone = Make<ComboPart>(registry, part, scene.asset, "Gone");
    if (scene.kept.IsNull() || scene.gone.IsNull()) {
        return false;
    }

    scene.goneChild = Make<ComboPart>(registry, part, scene.gone, "GoneChild");
    if (scene.goneChild.IsNull()) {
        return false;
    }

    ComboPart* gone = Pointer<ComboPart>(registry, scene.gone);
    ComboPart* kept = Pointer<ComboPart>(registry, scene.kept);
    ComboAsset* asset = Pointer<ComboAsset>(registry, scene.asset);
    if (gone == nullptr || kept == nullptr || asset == nullptr) {
        return false;
    }

    return registry.SetReference(access, scene.gone, gone->refs.value, scene.goneTargetAsset) &&
           registry.SetReference(access, scene.kept, kept->refs.value, scene.gone) &&
           registry.SetReference(access, scene.kept, kept->refs.fixed[0], scene.goneChild) &&
           registry.SetReference(access, scene.asset, asset->fObjectRef, scene.keptTargetAsset) &&
           WithBorrow<ComboAsset>(registry, scene.asset, [&](ComboAsset& value) noexcept {
               value.fWeak = WeakObjectRef<Object>(scene.gone);
               return true;
           });
}

// 쓰기 결과와 byte다(실패하면 written이 실패다).
struct Written {
    explicit Written(Allocator& allocator) noexcept : bytes(allocator) {
    }

    ErrorCode error = ErrorCode::None;
    uint32 excludedReferences = 0;
    Array<uint8> bytes;
};

Written WriteWith(AssetEnv& env, ObjectHandle package,
                  const PackageWriteOptions& options) noexcept {
    Written out(env.allocator);
    MemoryPackageSink sink(env.allocator);
    auto written =
        WritePackage(env.allocator, *env.source, env.source->OwnerAccess(), package, options, sink);
    if (!written) {
        out.error = written.Error();
        return out;
    }

    out.excludedReferences = written.Value().excludedReferences;
    out.bytes = sink.Take();
    return out;
}

PackageWriteOptions CookedExcluding(Span<const ObjectHandle> excluded) noexcept {
    PackageWriteOptions options = CookedOptions();
    options.excludedObjects = excluded;
    return options;
}

// 파일의 Hard 의존 id다(파일 순 — (assetId, kind) 순이라 정렬돼 있다).
bool HardDependencies(AssetEnv& env, Span<const uint8> bytes, PackageKind kind,
                      Array<AssetId>& out) noexcept {
    auto read = ReadPackage(env.allocator, bytes, LoadOptions(kind).read);
    if (!read) {
        return false;
    }

    for (const PackageDependencyEntry& entry : read.Value().dependencies) {
        if (entry.kind == PackageDependencyKind::Hard && !out.TryPushBack(entry.asset)) {
            return false;
        }
    }

    return true;
}

bool SameIds(Span<const AssetId> left, Span<const AssetId> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

usize ExportCount(AssetEnv& env, Span<const uint8> bytes) noexcept {
    auto read = ReadPackage(env.allocator, bytes, LoadOptions(PackageKind::Cooked).read);
    return read ? read.Value().exports.Size() : 0;
}

} // namespace

// 부분 트리째 빠지고 그것만 가리키던 패키지가 의존에서 빠진다. 남은 강한 참조 둘(Kept → Gone,
// Kept → GoneChild)은 null이고 수가 2다. weak(대표 → Gone)는 세지 않는다. 중복·겹친 부분 트리·이미
// 빠지는 자식은 같은 byte다. 빈 값은 옵션을 주지 않은 쓰기와 같은 byte다.
TEST(AssetPackage_ExcludedObjectsSubtree) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene;
    REQUIRE(MakeScene(*env.source, scene));

    Written full = WriteWith(env, scene.self.Handle(), CookedOptions());
    REQUIRE(full.error == ErrorCode::None);
    CHECK(full.excludedReferences == 0);
    CHECK(ExportCount(env, full.bytes.View()) == 4);
    Array<AssetId> fullHard(env.allocator);
    REQUIRE(HardDependencies(env, full.bytes.View(), PackageKind::Cooked, fullHard));
    CHECK(fullHard.Size() == 2);

    Written empty = WriteWith(env, scene.self.Handle(), CookedExcluding({}));
    REQUIRE(empty.error == ErrorCode::None);
    CHECK(SameBytes(empty.bytes.View(), full.bytes.View()));

    const ObjectHandle one[] = {scene.gone};
    Written cut = WriteWith(env, scene.self.Handle(), CookedExcluding(one));
    REQUIRE(cut.error == ErrorCode::None);
    CHECK(cut.excludedReferences == 2);
    CHECK(ExportCount(env, cut.bytes.View()) == 2);
    Array<AssetId> cutHard(env.allocator);
    REQUIRE(HardDependencies(env, cut.bytes.View(), PackageKind::Cooked, cutHard));
    REQUIRE(cutHard.Size() == 1);
    CHECK(cutHard[0] == FixedId(KeptTargetId));

    const ObjectHandle overlapping[] = {scene.goneChild, scene.gone, scene.gone};
    Written again = WriteWith(env, scene.self.Handle(), CookedExcluding(overlapping));
    REQUIRE(again.error == ErrorCode::None);
    CHECK(again.excludedReferences == 2);
    CHECK(SameBytes(again.bytes.View(), cut.bytes.View()));

    // 자식만 빼면 Gone은 남고 Kept → GoneChild 하나만 null이다(Gone의 다른 패키지 의존도 남는다).
    const ObjectHandle child[] = {scene.goneChild};
    Written leaf = WriteWith(env, scene.self.Handle(), CookedExcluding(child));
    REQUIRE(leaf.error == ErrorCode::None);
    CHECK(leaf.excludedReferences == 1);
    CHECK(ExportCount(env, leaf.bytes.View()) == 3);
    Array<AssetId> leafHard(env.allocator);
    REQUIRE(HardDependencies(env, leaf.bytes.View(), PackageKind::Cooked, leafHard));
    CHECK(SameIds(leafHard.View(), fullHard.View()));
}

// 옵션 검사: 에디터 쓰기, 대표 에셋, 패키지 자신, 다른 패키지 객체, 패키지 밖 자유 객체, null
// handle은 InvalidArgument다.
TEST(AssetPackage_ExcludedObjectsValidation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    Scene scene;
    REQUIRE(MakeScene(registry, scene));
    const ObjectHandle package = scene.self.Handle();

    const ObjectHandle gone[] = {scene.gone};
    PackageWriteOptions editor = EditorOptions();
    editor.excludedObjects = gone;
    CHECK(WriteWith(env, package, editor).error == ErrorCode::InvalidArgument);

    const ObjectHandle representative[] = {scene.asset};
    CHECK(WriteWith(env, package, CookedExcluding(representative)).error ==
          ErrorCode::InvalidArgument);
    const ObjectHandle self[] = {package};
    CHECK(WriteWith(env, package, CookedExcluding(self)).error == ErrorCode::InvalidArgument);
    const ObjectHandle other[] = {scene.keptTargetAsset};
    CHECK(WriteWith(env, package, CookedExcluding(other)).error == ErrorCode::InvalidArgument);
    const ObjectHandle null[] = {ObjectHandle{}};
    CHECK(WriteWith(env, package, CookedExcluding(null)).error == ErrorCode::InvalidArgument);
    // 맞는 handle 뒤에 틀린 handle이 와도 거부한다.
    const ObjectHandle mixed[] = {scene.gone, scene.keptTargetAsset};
    CHECK(WriteWith(env, package, CookedExcluding(mixed)).error == ErrorCode::InvalidArgument);

    {
        // 패키지 밖 객체: 패키지 정책 Registry에서는 Outer 없는 객체를 패키지 타입으로만 만들 수
        // 있으므로 정책 없는 Registry에서 만든다(PackageWriterTests의 UnpackagedReference와 같다).
        RegistryOptions options;
        options.names = &env.names;
        auto plain = UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                                        ContextId{0x4153534554ull, 10}, options);
        REQUIRE(plain);
        ObjectRegistry& free = *plain.Value();
        auto freePackage =
            NewPackage(free, free.OwnerAccess(), FixedId(0xE13), PackageKind::Cooked);
        REQUIRE(freePackage);
        const ObjectHandle freeAsset =
            Make<TestAsset>(free, TestAssetType(), freePackage.Value().Handle(), "");
        auto loose =
            free.NewObject<TestAsset>(free.OwnerAccess(), TestAssetType(), ObjectHandle{}, "Loose");
        REQUIRE(!freeAsset.IsNull() && loose);
        const ObjectHandle unpackaged[] = {loose.Value().Handle()};
        MemoryPackageSink sink(env.allocator);
        CHECK(WritePackage(env.allocator, free, free.OwnerAccess(), freePackage.Value().Handle(),
                           CookedExcluding(unpackaged), sink)
                  .Error() == ErrorCode::InvalidArgument);
    }

    Array<AssetId> ids(env.allocator);
    CHECK(CollectPackageHardDependencies(env.allocator, registry, registry.OwnerAccess(), package,
                                         PackageKind::Editor, gone, ids)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(CollectPackageHardDependencies(env.allocator, registry, registry.OwnerAccess(), package,
                                         PackageKind::Cooked, representative, ids)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(CollectPackageHardDependencies(env.allocator, registry, registry.OwnerAccess(), package,
                                         static_cast<PackageKind>(7), {}, ids)
              .Error() == ErrorCode::InvalidArgument);
}

// Required 위치가 뺀 객체를 가리키면 Required 규칙으로 거부된다(빼지 않으면 쓴다).
TEST(AssetPackage_ExcludedObjectsRequired) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(0xE20), PackageKind::Cooked);
    REQUIRE(made);
    RootRef<Package> package = Move(made.Value());
    const ObjectHandle asset =
        Make<TestRequiredAsset>(registry, TestRequiredType(), package.Handle(), "");
    REQUIRE(!asset.IsNull());
    const ObjectHandle inner = Make<TestAsset>(registry, TestAssetType(), asset, "Inner");
    REQUIRE(!inner.IsNull());
    REQUIRE(registry.SetReference(registry.OwnerAccess(), asset,
                                  Pointer<TestRequiredAsset>(registry, asset)->target, inner));

    CHECK(WriteWith(env, package.Handle(), CookedOptions()).error == ErrorCode::None);
    const ObjectHandle excluded[] = {inner};
    CHECK(WriteWith(env, package.Handle(), CookedExcluding(excluded)).error ==
          ErrorCode::InvalidArgument);
}

// 미리 보기는 같은 상태·옵션의 실제 쓰기 Hard 의존과 같다(쿠킹 제외 있음·없음, 에디터).
TEST(AssetPackage_ExcludedObjectsHardDependencyPreview) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    Scene scene;
    REQUIRE(MakeScene(registry, scene));
    const ObjectHandle package = scene.self.Handle();
    const ObjectHandle gone[] = {scene.gone};

    struct Case {
        PackageKind kind;
        Span<const ObjectHandle> excluded;
        usize expected;
    };
    const Case cases[] = {
        {PackageKind::Cooked, {}, 2},
        {PackageKind::Cooked, gone, 1},
        {PackageKind::Editor, {}, 2},
    };
    for (const Case& entry : cases) {
        PackageWriteOptions options =
            entry.kind == PackageKind::Cooked ? CookedOptions() : EditorOptions();
        options.excludedObjects = entry.excluded;
        Written written = WriteWith(env, package, options);
        REQUIRE(written.error == ErrorCode::None);
        Array<AssetId> fromFile(env.allocator);
        REQUIRE(HardDependencies(env, written.bytes.View(), entry.kind, fromFile));

        Array<AssetId> preview(env.allocator);
        // out은 먼저 비운다.
        REQUIRE(preview.TryPushBack(FixedId(0xBAD)));
        REQUIRE(CollectPackageHardDependencies(env.allocator, registry, registry.OwnerAccess(),
                                               package, entry.kind, entry.excluded, preview));
        CHECK(preview.Size() == entry.expected);
        CHECK(SameIds(preview.View(), fromFile.View()));
    }
}

} // namespace package_excluded_objects_tests_file
