#pragma once

#include "AssetDatabaseTestSupport.h"
#include "AssetImportTestSupport.h"
#include "AssetIndexCompare.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Time/DateTime.h>

// 임포트 서비스 시험 장면이다(Docs/Design/AssetSystem 7.1절 18 A2f·22 A2g — AssetImportTests와
// AssetImportFixedIdTests가 같이 쓴다).
namespace rocks::import_scene_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::import_test;
using reflection_text::TextAssignment;

inline constexpr StringView RockSource = "SourceArt/Rock.trock";

inline PackageReadOptions ReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    return options;
}

inline int64 StartTicks() noexcept {
    auto parsed = TryParseIso8601("2026-11-22T00:00:00Z");
    CHECK(parsed);
    return parsed ? parsed.Value().Ticks() : 0;
}

inline Span<const uint8> Bytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// 임포트 장면이다: 디스크 임시 루트(잠금)에 놓인 메모리 파일 시스템(Content·Config·SourceArt),
// Leaf 패키지, 임포터 표(TestImporter·CubeImporter).
struct ImportScene {
    ImportScene(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : root(tag), layout(env.allocator), files(env.allocator, Initialized(layout, root)),
          hooks(env.allocator, env.types), clock(StartTicks()), importers(env.allocator, env.types),
          test(TestImporterInfo()), cube(CubeImporterInfo()) {
        ready = root.made && !layout.Root().IsEmpty() && files.Ready() &&
                files.AddDirectory("Content") && files.AddDirectory("Config") &&
                files.AddDirectory("SourceArt") &&
                files.AddFile("Content/Leaf.rasset", sources.leaf.View()) &&
                static_cast<bool>(lock.Acquire(layout, 0));
        auto first = importers.Register(test);
        auto second = importers.Register(cube);
        ready = ready && first && second;
        if (first && second) {
            testToken = rocks::Move(first.Value());
            cubeToken = rocks::Move(second.Value());
        }
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& project) noexcept {
        return layout.Initialize(project.Root(), StringView()) ? layout.Root() : project.Root();
    }

    AssetServiceConfig Config(AssetEnv& env) noexcept {
        AssetServiceConfig config;
        config.packages.types = &env.types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = TestEngineVersion;
        config.packages.registryContext = ContextId{0x494d5054ull, 1};
        config.packages.registryOptions.names = &env.names;
        config.clock = &clock;
        config.importers = &importers;
        return config;
    }

    // 원본 파일을 둔다(SourceArt 아래).
    bool PutSource(StringView relative, StringView text) noexcept {
        files.Remove(relative);
        return files.AddFile(relative, Bytes(text));
    }

    // relative(루트 아래)의 절대 경로다.
    String Absolute(Allocator& allocator, StringView relative) noexcept {
        String out(allocator);
        CHECK(out.TryAppend(layout.Root()) && out.TryAppend("/") && out.TryAppend(relative));
        return out;
    }

    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    ManualAssetClock clock;
    AssetDatabaseLock lock;
    AssetImporterTable importers;
    TestImporter test;
    TestImporter cube;
    AssetImporterRegistration testToken;
    AssetImporterRegistration cubeToken;
    bool ready = false;
};

inline bool Matches(AssetEnv& env, ImportScene& scene, const AssetIndex& index) noexcept {
    AssetIndex fresh(env.allocator, scene.layout);
    return fresh.Rebuild(scene.files, ReadOptions()) && SameIndex(fresh, index);
}

// "<경로>=<값>" 대입 목록이다(번호는 순서).
struct Assignments {
    explicit Assignments(Allocator& allocator) noexcept : list(allocator) {
    }

    Assignments& Add(StringView text) noexcept {
        TextAssignment assignment;
        CHECK(reflection_text::MakeTextAssignment(text, static_cast<uint32>(list.Size()),
                                                  assignment) &&
              list.TryPushBack(assignment));
        return *this;
    }

    Array<TextAssignment> list;
};

inline Result<PackageContents> ReadFile(AssetEnv& env, ImportScene& scene,
                                        StringView relative) noexcept {
    return ReadPackage(env.allocator, scene.files.Bytes(relative), ReadOptions());
}

inline TestAsset* Representative(EditorPackageSet& set, AssetId id) noexcept {
    const EditorPackageInfo* info = set.Find(id);
    return info == nullptr ? nullptr : AssetOf(set, info->package);
}

inline bool HasText(Span<const uint8> bytes, StringView text) noexcept {
    for (usize at = 0; at + text.ByteCount() <= bytes.Size(); ++at) {
        if (StringView(reinterpret_cast<const char*>(bytes.Data()) + at, text.ByteCount()) ==
            text) {
            return true;
        }
    }

    return false;
}

// 메모리 파일 시스템의 Content 아래 .rasset 수다.
inline usize PackageFiles(ImportScene& scene) noexcept {
    usize count = 0;
    for (usize at = 0; at < scene.files.NodeCount(); ++at) {
        count += scene.files.NodeName(at).EndsWith(".rasset") ? 1 : 0;
    }

    return count;
}

} // namespace rocks::import_scene_test
