#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "../Private/PlumeCookCollectionReads.h"
#include "../Private/PlumeCookCollectionResolver.h"
#include "../Private/PlumeCookCollectionUse.h"
#include "PlumeSystemCookTestScene.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeCollectionReads.h>
#include <PlumeSchema/PlumeCollectionTags.h>

// PU11a1 컬렉션 태그·쿠킹 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.12절): 저장 태그 hook(컬렉션 namespace·시스템과
// 스크립트의 읽기·표지), 시스템 Build 의존의 slot 사본 호출 스크립트, 색인을 따라가는 쿠킹 의존
// 더하기, 쿠킹 컬렉션 찾기(미리 열기·없음·겹침·잘못됨·참조 방향·쿠킹 제외·포트 객체), 쿠킹 끝에서
// 끝(형식의 컬렉션 표·Hard 의존·없음이면 실패).
namespace rocks::plume_collection_cook_test {

using namespace rocks::plume_system_cook_test;

namespace {

// 컬렉션·스크립트·시스템 패키지 id 아래 값이다(장면의 1–3과 겹치지 않는다).
constexpr uint64 CollCookWindLow = 0x7a01;
constexpr uint64 CollCookWindTwinLow = 0x7a02;
constexpr uint64 CollCookGustLow = 0x7a03;
constexpr uint64 CollCookFogLow = 0x7a04;
constexpr uint64 CollCookRainLow = 0x7a05;
constexpr uint64 CollCookScriptLow = 0x7a11;
constexpr uint64 CollCookHardScriptLow = 0x7a12;
constexpr uint64 CollCookOtherSystemLow = 0x7a13;
// 스크립트 둘째 판 id 아래 값이다.
constexpr uint64 CollCookScriptVersionLow = 0x7a21;

struct CollCookParam {
    StringView name;
    StringView type;
    bool isStatic = false;
};

// 패키지 id 하나의 대표 에셋 hook 태그 사본이다.
Array<PackageTag> CollCookTags(SystemCookScene& scene, ObjectHandle object, TypeId type,
                               AssetId id) noexcept {
    AssetTypeHookTable hooks(scene.env.allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    Need(RegisterPlumeAssetHooks(hooks, tokens).IsOk(), "hooks were not registered");
    AssetTagSink sink(scene.env.allocator);
    Need(hooks.CollectTags(scene.Objects(), scene.Access(), object, type, id, sink).IsOk(),
         "tags were not collected");
    Array<PackageTag> out(scene.env.allocator);
    for (const PackageTag& tag : sink.Tags()) {
        PackageTag copy(scene.env.allocator);
        Need(copy.key.TryAssign(tag.key.View()).IsOk() &&
                 copy.value.TryAssign(tag.value.View()).IsOk() &&
                 out.TryPushBack(Move(copy)).IsOk(),
             "tag was not copied");
    }

    return out;
}

// tags의 key 값이 차례대로 values인가.
bool CollCookValuesAre(Span<const PackageTag> tags, StringView key,
                       std::initializer_list<StringView> values) noexcept {
    usize at = 0;
    for (const PackageTag& tag : tags) {
        if (tag.key.View() != key) {
            continue;
        }

        if (at >= values.size() || tag.value.View() != values.begin()[at]) {
            return false;
        }

        ++at;
    }

    return at == values.size();
}

// 표지(PlumeCollectionReadVersion=1)가 한 번 있는가.
bool CollCookMarked(Span<const PackageTag> tags) noexcept {
    return CollCookValuesAre(tags, PlumeCollectionReadVersionTagKey,
                             {PlumeCollectionReadVersionValue});
}

// 컬렉션 패키지(id low, namespace space — 비면 None)와 매개변수를 만든다.
ObjectHandle CollCookCollection(SystemCookScene& scene, uint64 low, StringView space,
                                std::initializer_list<CollCookParam> params,
                                RootRef<Package>& root) noexcept {
    const ObjectHandle made =
        scene.NewRepresentative(SystemCookId(low), TypeIdOf<PlumeParameterCollection>(), root);
    PlumeParameterCollection& value = scene.At<PlumeParameterCollection>(made);
    value.collectionNamespace = space.IsEmpty() ? Name{} : scene.env.Intern(space);
    for (const CollCookParam& param : params) {
        auto added = value.parameters.TryEmplaceBack(scene.env.allocator);
        Need(static_cast<bool>(added), "collection parameter was not added");
        added.Value()->name = scene.env.Intern(param.name);
        added.Value()->type = scene.env.Intern(param.type);
        added.Value()->isStatic = param.isStatic;
    }

    return made;
}

// 패키지를 에디터 패키지로 써 files에 더한다(tags와 dependencies를 그대로 저장한다).
bool CollCookAddFile(SystemCookScene& scene, asset_database_test::MemoryFileSystem& files,
                     StringView name, ObjectHandle package, Span<const PackageTag> tags,
                     Span<const PackageDependencyEntry> dependencies = {}) noexcept {
    Array<PackageTagInput> inputs(scene.env.allocator);
    for (const PackageTag& tag : tags) {
        if (!inputs.TryPushBack(PackageTagInput{tag.key.View(), tag.value.View()})) {
            return false;
        }
    }

    auto encoded = WritePackageTags(scene.env.allocator, inputs.View());
    if (!encoded) {
        return false;
    }

    PackageWriteOptions options = asset_test::EditorOptions();
    options.tags = encoded.Value().View();
    options.extraDependencies = dependencies;
    const Array<uint8> bytes =
        asset_test::Write(scene.env.allocator, scene.Objects(), package, options);
    return !bytes.IsEmpty() && files.AddFile(name, bytes.View());
}

// key=value 태그 목록이다.
Array<PackageTag> CollCookTagList(SystemCookScene& scene,
                                  std::initializer_list<const StringView*> pairs) noexcept {
    Array<PackageTag> out(scene.env.allocator);
    for (const StringView* pair : pairs) {
        PackageTag tag(scene.env.allocator);
        Need(tag.key.TryAssign(pair[0]).IsOk() && tag.value.TryAssign(pair[1]).IsOk() &&
                 out.TryPushBack(Move(tag)).IsOk(),
             "tag was not made");
    }

    return out;
}

// 메모리 Game Content와 그 색인이다.
struct CollCookIndex {
    explicit CollCookIndex(SystemCookScene& owner) noexcept
        : scene(owner), layout(owner.env.allocator),
          files(owner.env.allocator,
                layout.Initialize(asset_database_test::MemoryRoot, StringView())
                    ? layout.ContentDirectory(AssetMount::Game)
                    : StringView()),
          index(owner.env.allocator, layout) {
    }

    // 매개변수 컬렉션 패키지(package — 대표 에셋 collection)를 그 hook 태그로 더한다.
    bool AddCollection(StringView file, ObjectHandle collection, uint64 low,
                       ObjectHandle package) noexcept {
        const Array<PackageTag> tags = CollCookTags(
            scene, collection, TypeIdOf<PlumeParameterCollection>(), SystemCookId(low));
        return CollCookAddFile(scene, files, file, package, tags.View());
    }

    bool Rebuild() noexcept {
        return files.Ready() && index.Rebuild(files, PackageReadOptions{}).IsOk();
    }

    SystemCookScene& scene;
    ProjectLayout layout;
    asset_database_test::MemoryFileSystem files;
    AssetIndex index;
};

// 쿠킹 패키지 bytes의 asset Hard 의존 수다.
usize CollCookHardCount(Allocator& allocator, Span<const uint8> bytes, AssetId asset) noexcept {
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(allocator, bytes, read);
    Need(static_cast<bool>(contents), "cooked package was not read");
    usize count = 0;
    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        count += entry.asset == asset && entry.kind == PackageDependencyKind::Hard ? 1 : 0;
    }

    return count;
}

// 쿠킹 패키지의 Plume 결과 형식이다(압축하지 않은 bulk 가운데 형식으로 읽히는 것).
bool CollCookCompiled(Allocator& allocator, Span<const uint8> bytes,
                      PlumeCompiledSystemData& out) noexcept {
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(allocator, bytes, read);
    if (!contents) {
        return false;
    }

    for (const PackageBulkEntry& entry : contents.Value().bulkEntries) {
        if (entry.codec != BulkCodec::None ||
            entry.offset + entry.storedBytes > contents.Value().bulk.Size()) {
            continue;
        }

        const Span<const uint8> bulk = contents.Value().bulk.Slice(
            static_cast<usize>(entry.offset), static_cast<usize>(entry.storedBytes));
        PlumeCompiledSystemData data;
        if (ReadPlumeCompiledSystemData(bulk, data)) {
            out = Move(data);
            return true;
        }
    }

    return false;
}

// owner 항목의 읽기 태그(namespace 목록과 표지)를 둔다.
void CollCookReadTags(SystemCookScene& scene, AssetIndexEntry& entry,
                      std::initializer_list<StringView> spaces, bool marked = true) noexcept {
    entry.tags.Clear();
    for (const StringView space : spaces) {
        PackageTag tag(scene.env.allocator);
        Need(tag.key.TryAssign(PlumeCollectionReadTagKey).IsOk() &&
                 tag.value.TryAssign(space).IsOk() && entry.tags.TryPushBack(Move(tag)).IsOk(),
             "read tag was not added");
    }

    if (marked) {
        PackageTag tag(scene.env.allocator);
        Need(tag.key.TryAssign(PlumeCollectionReadVersionTagKey).IsOk() &&
                 tag.value.TryAssign(PlumeCollectionReadVersionValue).IsOk() &&
                 entry.tags.TryPushBack(Move(tag)).IsOk(),
             "marker was not added");
    }
}

bool CollCookHas(Span<const AssetId> ids, AssetId id) noexcept {
    usize count = 0;
    for (const AssetId each : ids) {
        count += each == id ? 1 : 0;
    }

    return count == 1;
}

} // namespace

// 컬렉션 태그: namespace를 ASCII 소문자로 한 번 낸다. namespace가 비면 내지 않는다.
TEST(PlumeCollectionCook_NamespaceTag) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    RootRef<Package> windPackage;
    const ObjectHandle wind =
        CollCookCollection(scene, CollCookWindLow, "WindZone", {}, windPackage);
    const Array<PackageTag> tags = CollCookTags(scene, wind, TypeIdOf<PlumeParameterCollection>(),
                                                SystemCookId(CollCookWindLow));
    CHECK(CollCookValuesAre(tags.View(), PlumeCollectionNamespaceTagKey, {"windzone"}));

    RootRef<Package> emptyPackage;
    const ObjectHandle empty = CollCookCollection(scene, CollCookFogLow, "", {}, emptyPackage);
    const Array<PackageTag> none = CollCookTags(scene, empty, TypeIdOf<PlumeParameterCollection>(),
                                                SystemCookId(CollCookFogLow));
    CHECK(CollCookValuesAre(none.View(), PlumeCollectionNamespaceTagKey, {}));
}

// 시스템 태그: 시스템 그래프·패키지 안 slot 사본의 판 그래프·그 인라인 스크립트의 읽기가 소문자로
// 정렬돼 한 번씩 들고(첫 마디 대소문자 무시 — npc.도), NPC. 꼴이 아닌 이름은 빠지며, 표지는 늘
// 한 번이다. 따로 패키지 이미터의 읽기는 시스템 태그에 없다(그 패키지 몫). 읽기가 없어도 표지는
// 있다.
TEST(PlumeCollectionCook_SystemReadTags) {
    {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        const StringView systemReads[] = {"NPC.Wind.Speed", "NPC.wind.Dir", "User.Other",
                                          "NPC.Bare"};
        const StringView emitterReads[] = {"NPC.Gust.X", "NPC.WIND.Y"};
        const StringView inlineReads[] = {"NPC.Rain.Rate", "npc.Fog.A"};
        SystemCookShape shape;
        shape.callScript = false;
        shape.systemReads = Span<const StringView>(systemReads);
        shape.emitterReads = Span<const StringView>(emitterReads);
        shape.inlineReads = Span<const StringView>(inlineReads);
        scene.Build(shape);
        const Array<PackageTag> tags =
            CollCookTags(scene, scene.system, TypeIdOf<PlumeSystem>(), scene.systemId);
        CHECK(CollCookValuesAre(tags.View(), PlumeCollectionReadTagKey,
                                {"fog", "gust", "rain", "wind"}));
        CHECK(CollCookMarked(tags.View()));
    }

    {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        const StringView systemReads[] = {"NPC.Wind.Speed"};
        const StringView emitterReads[] = {"NPC.Gust.X"};
        SystemCookShape shape;
        shape.callScript = false;
        shape.separateEmitter = true;
        shape.systemReads = Span<const StringView>(systemReads);
        shape.emitterReads = Span<const StringView>(emitterReads);
        scene.Build(shape);
        const Array<PackageTag> tags =
            CollCookTags(scene, scene.system, TypeIdOf<PlumeSystem>(), scene.systemId);
        CHECK(CollCookValuesAre(tags.View(), PlumeCollectionReadTagKey, {"wind"}));
        CHECK(CollCookMarked(tags.View()));
    }

    {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.callScript = false;
        scene.Build(shape);
        const Array<PackageTag> tags =
            CollCookTags(scene, scene.system, TypeIdOf<PlumeSystem>(), scene.systemId);
        CHECK(CollCookValuesAre(tags.View(), PlumeCollectionReadTagKey, {}));
        CHECK(CollCookMarked(tags.View()));
    }
}

// 스크립트 태그: 모든 판 그래프의 핀 이름과 코드 노드 원문(주석 안 글 포함)의 읽기가 든다.
TEST(PlumeCollectionCook_ScriptReadTags) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    const StringView scriptReads[] = {"NPC.Wind.Speed"};
    SystemCookShape shape;
    shape.scriptReads = Span<const StringView>(scriptReads);
    scene.Build(shape);
    ScriptDoc second(scene.env);
    (void)ScriptCodeNode(scene.env, second, "Out = NPC.Rain.Drops.x; // NPC.Fog.Thick.", "float",
                         StringView());
    (void)scene.AddScriptVersion(scene.script, "V2", SystemCookVersion(CollCookScriptVersionLow),
                                 second);
    const Array<PackageTag> tags = CollCookTags(scene, scene.script, TypeIdOf<PlumeScript>(),
                                                SystemCookId(SystemCookScriptLow));
    CHECK(CollCookValuesAre(tags.View(), PlumeCollectionReadTagKey, {"fog", "rain", "wind"}));
    CHECK(CollCookMarked(tags.View()));
}

// 시스템 Build 의존: 패키지 안 slot 사본이 부르는 스크립트가 든다(PUD533 — 그 스크립트의 읽기
// 태그를 색인 따라가기가 본다).
TEST(PlumeCollectionCook_SlotCopyCallDependency) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build();
    AssetTypeHookTable hooks(scene.env.allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    REQUIRE(RegisterPlumeAssetHooks(hooks, tokens));
    AssetDependencySink sink(scene.env.allocator);
    REQUIRE(hooks.CollectBuildDependencies(scene.Objects(), scene.Access(), scene.system,
                                           TypeIdOf<PlumeSystem>(), scene.systemId, sink));
    REQUIRE(sink.Dependencies().Size() == 1);
    CHECK(sink.Dependencies()[0].asset == SystemCookId(SystemCookScriptLow));
    CHECK(sink.Dependencies()[0].kind == PackageDependencyKind::Build);
}

// 색인 따라가기 쿠킹 의존: 시스템 읽기와 Build로 부르는 스크립트의 읽기를 따라 컬렉션 id를 더한다.
// 겹친 namespace면 모두, 같은 id 파일 여럿은 한 번이다. Hard로만 닿는 스크립트와 Build로 닿는
// 스크립트 아닌 패키지의 읽기는 따라가지 않는다. 읽기 태그가 없으면 더하지 않는다.
TEST(PlumeCollectionCook_IndexedDependencies) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    RootRef<Package> packages[8];
    const ObjectHandle wind = CollCookCollection(scene, CollCookWindLow, "Wind", {}, packages[0]);
    const ObjectHandle twin =
        CollCookCollection(scene, CollCookWindTwinLow, "wind", {}, packages[1]);
    const ObjectHandle gust = CollCookCollection(scene, CollCookGustLow, "Gust", {}, packages[2]);
    const ObjectHandle fog = CollCookCollection(scene, CollCookFogLow, "Fog", {}, packages[3]);
    const ObjectHandle rain = CollCookCollection(scene, CollCookRainLow, "Rain", {}, packages[4]);
    (void)scene.NewRepresentative(SystemCookId(CollCookScriptLow), TypeIdOf<PlumeScript>(),
                                  packages[5]);
    (void)scene.NewRepresentative(SystemCookId(CollCookHardScriptLow), TypeIdOf<PlumeScript>(),
                                  packages[6]);
    (void)scene.NewRepresentative(SystemCookId(CollCookOtherSystemLow), TypeIdOf<PlumeSystem>(),
                                  packages[7]);

    CollCookIndex made(scene);
    const StringView gustRead[2] = {PlumeCollectionReadTagKey, "gust"};
    const StringView fogRead[2] = {PlumeCollectionReadTagKey, "fog"};
    const StringView rainRead[2] = {PlumeCollectionReadTagKey, "rain"};
    const StringView marker[2] = {PlumeCollectionReadVersionTagKey,
                                  PlumeCollectionReadVersionValue};
    REQUIRE(made.AddCollection("Wind.rasset", wind, CollCookWindLow, packages[0].Handle()));
    REQUIRE(made.AddCollection("WindTwin.rasset", twin, CollCookWindTwinLow, packages[1].Handle()));
    REQUIRE(made.AddCollection("Gust.rasset", gust, CollCookGustLow, packages[2].Handle()));
    REQUIRE(made.files.AddDirectory("Copy"));
    REQUIRE(made.AddCollection("Copy/Gust.rasset", gust, CollCookGustLow, packages[2].Handle()));
    REQUIRE(made.AddCollection("Fog.rasset", fog, CollCookFogLow, packages[3].Handle()));
    REQUIRE(made.AddCollection("Rain.rasset", rain, CollCookRainLow, packages[4].Handle()));
    REQUIRE(CollCookAddFile(scene, made.files, "Script.rasset", packages[5].Handle(),
                            CollCookTagList(scene, {gustRead, marker}).View()));
    REQUIRE(CollCookAddFile(scene, made.files, "HardScript.rasset", packages[6].Handle(),
                            CollCookTagList(scene, {fogRead, marker}).View()));
    REQUIRE(CollCookAddFile(scene, made.files, "Other.rasset", packages[7].Handle(),
                            CollCookTagList(scene, {rainRead, marker}).View()));
    REQUIRE(made.Rebuild());

    CollCookReadTags(scene, scene.entry, {"wind"});
    PackageDependencyEntry build;
    build.asset = SystemCookId(CollCookScriptLow);
    build.kind = PackageDependencyKind::Build;
    PackageDependencyEntry hard;
    hard.asset = SystemCookId(CollCookHardScriptLow);
    hard.kind = PackageDependencyKind::Hard;
    PackageDependencyEntry other;
    other.asset = SystemCookId(CollCookOtherSystemLow);
    other.kind = PackageDependencyKind::Build;
    REQUIRE(scene.entry.dependencies.TryPushBack(build));
    REQUIRE(scene.entry.dependencies.TryPushBack(hard));
    REQUIRE(scene.entry.dependencies.TryPushBack(other));

    Array<AssetId> out(scene.env.allocator);
    REQUIRE(scene.processor.AppendIndexedCookDependencies(scene.entry, made.index, out));
    CHECK(out.Size() == 3);
    CHECK(CollCookHas(out.View(), SystemCookId(CollCookWindLow)));
    CHECK(CollCookHas(out.View(), SystemCookId(CollCookWindTwinLow)));
    CHECK(CollCookHas(out.View(), SystemCookId(CollCookGustLow)));

    // 읽기 태그가 없으면 더하지 않는다(표지만 있어도 같다).
    scene.entry.dependencies.Clear();
    CollCookReadTags(scene, scene.entry, {});
    Array<AssetId> none(scene.env.allocator);
    REQUIRE(scene.processor.AppendIndexedCookDependencies(scene.entry, made.index, none));
    CHECK(none.IsEmpty());

    // 따라가기 결과: 표지가 없는 항목이 있으면 allMarked가 거짓이다.
    CollCookReadTags(scene, scene.entry, {"Gust"}, false);
    PlumeCookCollectionReads reads(scene.env.allocator);
    REQUIRE(CollectPlumeCookCollectionReads(scene.entry, made.index, reads));
    REQUIRE(reads.spaces.Size() == 1);
    CHECK(reads.spaces[0].View() == "gust");
    CHECK(!reads.allMarked);
}

// 쿠킹 찾기: 미리 연 namespace는 대소문자를 무시하고 답한다(asset·컬렉션 철자·선언). 없음은
// NotFound, 겹침은 AlreadyExists, 잘못된 컬렉션(이름 꼴·static·모르는 타입·겹친 이름)·열기
// 실패·쿠킹 제외·참조 방향 위반·미리 열지 않은 namespace·색인 없음은 CorruptData다.
TEST(PlumeCollectionCook_Resolver) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    RootRef<Package> packages[6];
    const ObjectHandle wind = CollCookCollection(scene, CollCookWindLow, "Wind",
                                                 {{"NPC.Wind.Speed", "float"}}, packages[0]);
    const ObjectHandle twin = CollCookCollection(scene, CollCookWindTwinLow, "Twin",
                                                 {{"NPC.Twin.A", "float"}}, packages[1]);
    const ObjectHandle twinCopy =
        CollCookCollection(scene, CollCookGustLow, "twin", {{"NPC.twin.B", "float"}}, packages[2]);
    const ObjectHandle badName =
        CollCookCollection(scene, CollCookFogLow, "Fog", {{"NPC.Mist.A", "float"}}, packages[3]);
    const ObjectHandle badStatic = CollCookCollection(scene, CollCookRainLow, "Rain",
                                                      {{"NPC.Rain.A", "float", true}}, packages[4]);
    const ObjectHandle badType =
        CollCookCollection(scene, CollCookScriptLow, "Snow",
                           {{"NPC.Snow.A", "float"}, {"NPC.Snow.B", "notAType"}}, packages[5]);

    CollCookIndex made(scene);
    REQUIRE(made.AddCollection("Wind.rasset", wind, CollCookWindLow, packages[0].Handle()));
    REQUIRE(made.AddCollection("Twin.rasset", twin, CollCookWindTwinLow, packages[1].Handle()));
    REQUIRE(made.AddCollection("TwinCopy.rasset", twinCopy, CollCookGustLow, packages[2].Handle()));
    REQUIRE(made.AddCollection("Fog.rasset", badName, CollCookFogLow, packages[3].Handle()));
    REQUIRE(made.AddCollection("Rain.rasset", badStatic, CollCookRainLow, packages[4].Handle()));
    REQUIRE(made.AddCollection("Snow.rasset", badType, CollCookScriptLow, packages[5].Handle()));
    REQUIRE(made.Rebuild());

    SystemCookOpener opener;
    opener.Add(SystemCookId(CollCookWindLow), packages[0].Handle());
    opener.Add(SystemCookId(CollCookFogLow), packages[3].Handle());
    opener.Add(SystemCookId(CollCookRainLow), packages[4].Handle());
    opener.Add(SystemCookId(CollCookScriptLow), packages[5].Handle());
    const auto open = [&](std::initializer_list<StringView> spaces,
                          PlumeCookCollectionResolver& resolver) noexcept {
        PlumeCookCollectionReads reads(scene.env.allocator);
        for (const StringView space : spaces) {
            Need(AddPlumeCollectionSpace(space, scene.env.allocator, reads.spaces).IsOk(),
                 "space was not added");
        }

        SortPlumeCollectionReads(reads.spaces);
        return resolver.Open(reads).IsOk();
    };

    scene.entry.id = scene.systemId;
    PlumeCookCollectionResolver resolver(scene.env.allocator, scene.Objects(), scene.Access(),
                                         opener, scene.systemId, &made.index, &scene.entry, {});
    REQUIRE(open({"wind", "twin", "calm", "fog", "rain", "snow"}, resolver));
    auto found = resolver.ResolveCollection("WIND");
    REQUIRE(found);
    CHECK(found.Value().asset == SystemCookId(CollCookWindLow));
    auto spelling = scene.env.names.Acquire(found.Value().collectionNamespace);
    REQUIRE(spelling);
    CHECK(spelling.Value().View() == "Wind");
    REQUIRE(found.Value().parameters.Size() == 1);
    CHECK(found.Value().parameters[0].name == scene.env.Intern("NPC.Wind.Speed"));
    CHECK(found.Value().parameters[0].type == PlumeTypes::Float);
    const auto errorOf = [&](StringView space) noexcept {
        auto answer = resolver.ResolveCollection(space);
        return answer ? ErrorCode::None : answer.Error();
    };

    CHECK(errorOf("Twin") == ErrorCode::AlreadyExists);
    CHECK(errorOf("calm") == ErrorCode::NotFound);
    CHECK(errorOf("fog") == ErrorCode::CorruptData);
    CHECK(errorOf("rain") == ErrorCode::CorruptData);
    CHECK(errorOf("snow") == ErrorCode::CorruptData);
    // 미리 열지 않은 namespace다(두 번 물어도 같은 답 — 로그는 한 번).
    CHECK(errorOf("Hail") == ErrorCode::CorruptData);
    CHECK(errorOf("hail") == ErrorCode::CorruptData);
    PlumeCookCollectionUse use(scene.env.allocator);
    REQUIRE(resolver.CopyUse(use));
    REQUIRE(use.assets.Size() == 1);
    CHECK(use.assets[0].asset == SystemCookId(CollCookWindLow));
    CHECK(use.assets[0].collection == wind);

    // 열기 실패(opener가 모르는 id)는 CorruptData다.
    SystemCookOpener empty;
    PlumeCookCollectionResolver closed(scene.env.allocator, scene.Objects(), scene.Access(), empty,
                                       scene.systemId, &made.index, &scene.entry, {});
    REQUIRE(open({"wind"}, closed));
    auto unopened = closed.ResolveCollection("wind");
    REQUIRE(!unopened);
    CHECK(unopened.Error() == ErrorCode::CorruptData);

    // 쿠킹에서 뺀 컬렉션이다.
    const AssetId excluded[] = {SystemCookId(CollCookWindLow)};
    PlumeCookCollectionResolver cut(scene.env.allocator, scene.Objects(), scene.Access(), opener,
                                    scene.systemId, &made.index, &scene.entry,
                                    Span<const AssetId>(excluded));
    REQUIRE(open({"wind"}, cut));
    auto outside = cut.ResolveCollection("wind");
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::CorruptData);

    // 참조 방향: Engine 마운트 시스템은 Game 컬렉션을 읽지 못한다.
    AssetIndexEntry engineEntry(scene.env.allocator);
    engineEntry.id = scene.systemId;
    engineEntry.mount = AssetMount::Engine;
    PlumeCookCollectionResolver upward(scene.env.allocator, scene.Objects(), scene.Access(), opener,
                                       scene.systemId, &made.index, &engineEntry, {});
    REQUIRE(open({"wind"}, upward));
    auto direction = upward.ResolveCollection("wind");
    REQUIRE(!direction);
    CHECK(direction.Error() == ErrorCode::CorruptData);

    // 색인 없음: 미리 열 것이 없고(열지 않음) 모든 답이 CorruptData다.
    const uint32 openedBefore = opener.opened;
    PlumeCookCollectionResolver blind(scene.env.allocator, scene.Objects(), scene.Access(), opener,
                                      scene.systemId, nullptr, nullptr, {});
    REQUIRE(open({"wind"}, blind));
    auto noIndex = blind.ResolveCollection("wind");
    REQUIRE(!noIndex);
    CHECK(noIndex.Error() == ErrorCode::CorruptData);
    CHECK(opener.opened == openedBefore);
}

// 쿠킹 찾기 포트: 객체·포트 타입 매개변수는 컬렉션 parameterObjects의 그 자리 객체를 주고, 기본
// 인스턴스에 같은 이름 override가 있으면 그 객체가 앞선다. 값 타입 매개변수는 자리가 없다.
TEST(PlumeCollectionCook_ResolverPorts) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    const StringView objectType = PlumeTypeRegistry::Name(PlumeTypes::Object);
    RootRef<Package> package;
    const ObjectHandle collection = CollCookCollection(scene, CollCookWindLow, "Wind",
                                                       {{"NPC.Wind.Speed", "float"},
                                                        {"NPC.Wind.Thing", objectType},
                                                        {"NPC.Wind.Other", objectType}},
                                                       package);
    const ObjectHandle first = scene.NewInner<PlumeParameterCollectionInstance>(collection, "A");
    const ObjectHandle second = scene.NewInner<PlumeParameterCollectionInstance>(collection, "B");
    const ObjectHandle chosen = scene.NewInner<PlumeParameterCollectionInstance>(collection, "C");
    scene.AddRef(collection, &PlumeParameterCollection::parameterObjects, first);
    scene.AddRef(collection, &PlumeParameterCollection::parameterObjects, second);
    const ObjectHandle instance =
        scene.NewInner<PlumeParameterCollectionInstance>(collection, "Default");
    REQUIRE(scene.Objects().SetReference(
        scene.Access(), collection, scene.At<PlumeParameterCollection>(collection).defaultInstance,
        instance));
    PlumeParameterCollectionInstance& overrides =
        scene.At<PlumeParameterCollectionInstance>(instance);
    auto added = overrides.overrides.TryEmplaceBack(scene.env.allocator);
    REQUIRE(added);
    added.Value()->name = scene.env.Intern("NPC.Wind.Other");
    added.Value()->type = scene.env.Intern(objectType);
    scene.AddRef(instance, &PlumeParameterCollectionInstance::overrideObjects, chosen);

    CollCookIndex made(scene);
    REQUIRE(made.AddCollection("Wind.rasset", collection, CollCookWindLow, package.Handle()));
    REQUIRE(made.Rebuild());
    SystemCookOpener opener;
    opener.Add(SystemCookId(CollCookWindLow), package.Handle());
    PlumeCookCollectionReads reads(scene.env.allocator);
    REQUIRE(AddPlumeCollectionSpace("wind", scene.env.allocator, reads.spaces));
    scene.entry.id = scene.systemId;
    PlumeCookCollectionResolver resolver(scene.env.allocator, scene.Objects(), scene.Access(),
                                         opener, scene.systemId, &made.index, &scene.entry, {});
    REQUIRE(resolver.Open(reads));
    const Span<const PlumeCookCollectionPort> ports = resolver.Ports();
    REQUIRE(ports.Size() == 2);
    CHECK(ports[0].name.View() == "NPC.Wind.Thing");
    CHECK(ports[0].object == first);
    CHECK(ports[1].name.View() == "NPC.Wind.Other");
    CHECK(ports[1].object == chosen);
    PlumeCookCollectionUse use(scene.env.allocator);
    REQUIRE(resolver.CopyUse(use));
    CHECK(use.ports.Size() == 2);
}

// 쿠킹 끝에서 끝: 입자 갱신이 NPC.Gust.Speed를 읽는 시스템을 색인·의존 열기와 쿠킹하면 형식에
// 컬렉션 표(asset·컬렉션 철자·매개변수)가 들고 쿠킹 패키지가 컬렉션을 Hard로 참조한다. 컬렉션을
// 색인에서 빼면 쿠킹이 실패한다.
TEST(PlumeCollectionCook_EndToEnd) {
    const auto cook = [](bool withCollection, PlumeCompiledSystemData* compiled) noexcept {
        SystemCookScene scene;
        Need(scene.ready, "scene was not ready");
        SystemCookShape shape;
        shape.callScript = false;
        shape.collectionRead = "NPC.gust.Speed";
        scene.Build(shape);
        RootRef<Package> package;
        const ObjectHandle gust = CollCookCollection(scene, CollCookGustLow, "Gust",
                                                     {{"NPC.Gust.Speed", "float"}}, package);
        CollCookIndex made(scene);
        Need(!withCollection ||
                 made.AddCollection("Gust.rasset", gust, CollCookGustLow, package.Handle()),
             "collection file was not added");
        Need(made.Rebuild(), "index was not built");
        SystemCookOpener opener;
        opener.Add(SystemCookId(CollCookGustLow), package.Handle());
        CollCookReadTags(scene, scene.entry, {"gust"});
        SystemCookOut out(scene.env.allocator);
        CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
        context.index = &made.index;
        auto cooked = scene.processor.Cook(context);
        if (!cooked) {
            return false;
        }

        Need(CollCookHardCount(scene.env.allocator, out.sink.Bytes(),
                               SystemCookId(CollCookGustLow)) == 1,
             "collection is not a hard dependency");
        Need(compiled != nullptr &&
                 CollCookCompiled(scene.env.allocator, out.sink.Bytes(), *compiled),
             "compiled data was not read");
        return true;
    };

    PlumeCompiledSystemData compiled;
    REQUIRE(cook(true, &compiled));
    REQUIRE(compiled.collections.Size() == 1);
    CHECK(compiled.collections[0].asset == SystemCookId(CollCookGustLow));
    CHECK(compiled.collections[0].collectionNamespace.View() == "Gust");
    REQUIRE(compiled.collectionParameters.Size() == 1);
    CHECK(compiled.collectionParameters[0].name.View() == "NPC.Gust.Speed");
    CHECK(compiled.collectionParameters[0].type == PlumeTypes::Float);
    CHECK(!cook(false, nullptr));
}

} // namespace rocks::plume_collection_cook_test

#endif
