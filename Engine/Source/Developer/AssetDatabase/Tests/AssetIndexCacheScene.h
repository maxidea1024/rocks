#pragma once

#include "../../../Runtime/AssetRuntime/Tests/PackageEditing.h"
#include "AssetDatabaseTestSupport.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/PackageTags.h>

// 색인 캐시·색인 복사 시험의 공용 장면이다(Docs/Design/AssetSystem 7.1절 16 A2d1, 22.4.2절 4
// AS5f1): 항목의 모든 칸(태그·ImportRecord·의존)과 같은 id·같은 경로·읽기 실패·태그 진단을 가진
// 프로젝트다.
namespace rocks::editor_set_test {

inline constexpr uint64 CacheSceneTaggedId = 2950;
inline constexpr uint64 CacheSceneBadTagsId = 2951;
inline const PackageTagInput CacheSceneTaggedTags[] = {{"Kind", "Champion"}, {"Rank", "A"}};
inline const Guid CacheSceneTaggedImporter{0x1A, 0x2B};

// 캐시 장면이다: 루트는 디스크 임시 디렉터리(잠금), 파일은 그 루트에 놓인 메모리 파일 시스템
// (Content·Intermediate 둘 다), Content에 Base·Derived·Hero·Villain·Leaf·Tagged(태그·ImportRecord)·
// BadTags(Tags 진단 — 항목 있음)·Copy(Leaf와 같은 id — 같은 id 진단)·derived.RASSET(Derived와 같은
// 경로 키·같은 id — 같은 경로 진단)·Junk(읽기 실패), 잡은 잠금.
struct CacheScene {
    CacheScene(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : root(tag), layout(env.allocator), files(env.allocator, Initialized(layout, root)),
          tagged(env.allocator), badTags(env.allocator) {
        ready = root.made && !layout.Root().IsEmpty() && files.Ready() && MakeExtra(env) &&
                files.AddDirectory("Content") && files.AddDirectory("Content/Sub") &&
                files.AddFile("Content/Base.rasset", sources.base.View()) &&
                files.AddFile("Content/Derived.rasset", sources.derived.View()) &&
                files.AddFile("Content/Hero.rasset", sources.hero.View()) &&
                files.AddFile("Content/Villain.rasset", sources.villain.View()) &&
                files.AddFile("Content/Sub/Leaf.rasset", sources.leaf.View()) &&
                files.AddFile("Content/Copy.rasset", sources.leaf.View()) &&
                files.AddFile("Content/Tagged.rasset", tagged.View()) &&
                files.AddFile("Content/BadTags.rasset", badTags.View()) &&
                files.AddFile("Content/Junk.rasset", JunkBytes()) &&
                files.AddFile("Content/derived.RASSET", sources.derived.View()) &&
                static_cast<bool>(lock.Acquire(layout, 0));
    }

    // layout을 root로 초기화하고 절대 루트를 준다(메모리 파일 시스템의 경로가 배치와 같게).
    static StringView Initialized(ProjectLayout& layout, const TempProject& root) noexcept {
        return layout.Initialize(root.Root(), StringView()) ? layout.Root() : root.Root();
    }

    static Span<const uint8> JunkBytes() noexcept {
        static const uint8 junk[] = {1, 2, 3, 4};
        return Span<const uint8>(junk, sizeof(junk));
    }

    bool MakeExtra(AssetEnv& env) noexcept {
        ObjectRegistry& registry = *env.source;
        RootRef<Package> taggedPackage;
        RootRef<Package> badPackage;
        if (MakeAsset<TestAsset>(registry, CacheSceneTaggedId, taggedPackage).IsNull() ||
            MakeAsset<TestAsset>(registry, CacheSceneBadTagsId, badPackage).IsNull()) {
            return false;
        }

        auto tags = WritePackageTags(env.allocator, CacheSceneTaggedTags);
        const ImportSourceInput sourcesIn[] = {{"source", "Raw", "Tagged.png", ContentHash{}, 1}};
        const ImportOutputInput outputs[] = {{"", FixedId(CacheSceneTaggedId), IdOf<TestAsset>()}};
        ImportRecordInput input;
        input.owner = FixedId(CacheSceneTaggedId);
        input.importerId = CacheSceneTaggedImporter;
        input.importerName = "TestImporter";
        input.importerVersion = 3;
        input.sources = sourcesIn;
        input.outputs = outputs;
        auto record = WriteImportRecord(env.allocator, FixedId(CacheSceneTaggedId), input);
        if (!tags || !record) {
            return false;
        }

        PackageWriteOptions taggedOptions = EditorOptions();
        taggedOptions.tags = tags.Value().View();
        taggedOptions.importRecord = record.Value().View();
        tagged = Write(env.allocator, registry, taggedPackage.Handle(), taggedOptions);
        const Array<uint8> broken = OneFieldRecord(env.allocator, PackageTagsSchema);
        PackageWriteOptions badOptions = EditorOptions();
        badOptions.tags = broken.View();
        badTags = Write(env.allocator, registry, badPackage.Handle(), badOptions);
        return !tagged.IsEmpty() && !badTags.IsEmpty();
    }

    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetDatabaseLock lock;
    Array<uint8> tagged;
    Array<uint8> badTags;
    bool ready = false;
};

inline PackageReadOptions CacheSceneReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    return options;
}

} // namespace rocks::editor_set_test
