#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "PlumeSystemCookTestScene.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageTags.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeSchema/PlumeCollectionTags.h>

// 컬렉션 쿠킹 시험 도우미다(PlumeCollectionCookTests.cpp·PlumeCollectionLoadTests.cpp —
// Docs/Design/
// Plume/12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md 12.11.12절, 12.12.12절): 컬렉션
// 패키지 만들기, hook 태그, 에디터 패키지 파일, 메모리 색인, 읽기 태그.
namespace rocks::plume_collection_cook_test {

using namespace rocks::plume_system_cook_test;

struct CollCookParam {
    StringView name;
    StringView type;
    bool isStatic = false;
};

// 패키지 id 하나의 대표 에셋 hook 태그 사본이다.
inline Array<PackageTag> CollCookTags(SystemCookScene& scene, ObjectHandle object, TypeId type,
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

// 컬렉션 패키지(id low, namespace space — 비면 None)와 매개변수를 만든다.
inline ObjectHandle CollCookCollection(SystemCookScene& scene, uint64 low, StringView space,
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
inline bool CollCookAddFile(SystemCookScene& scene, asset_database_test::MemoryFileSystem& files,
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

// owner 항목의 읽기 태그(namespace 목록과 표지)를 둔다.
inline void CollCookReadTags(SystemCookScene& scene, AssetIndexEntry& entry,
                             std::initializer_list<StringView> spaces,
                             bool marked = true) noexcept {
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

} // namespace rocks::plume_collection_cook_test

#endif
