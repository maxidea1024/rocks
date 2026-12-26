#pragma once

#include "AssetDatabaseTestSupport.h"
#include "AssetIndexCompare.h"
#include "EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/PluginMountDesc.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>

// 플러그인 콘텐츠 마운트 시험(Docs/Design/AssetSystem 4.8절)의 공용 장면이다. 플러그인은 넷이다:
//
// | 이름 | 소유자 | 게임 기능 | 기술자에 적은 의존 |
// |---|---|---|---|
// | Fishing | 프로젝트 | 예 | Racing, Water |
// | Racing | 프로젝트 | 아니오 | 없음 |
// | Ocean | 엔진 | 아니오 | Water |
// | Water | 엔진 | 아니오 | 없음 |
//
// 번호는 이름 순서라 Fishing 2, Ocean 3, Racing 4, Water 5다.
namespace rocks::plugin_mount_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;

inline constexpr AssetMount FishingMount = AssetMountAt(2);
inline constexpr AssetMount OceanMount = AssetMountAt(3);
inline constexpr AssetMount RacingMount = AssetMountAt(4);
inline constexpr AssetMount WaterMount = AssetMountAt(5);
inline constexpr usize SceneMountCount = 6;

// layout(Initialize한 배치 — 엔진 디렉터리가 있어야 한다)에 플러그인 넷을 건다.
inline bool MountScenePlugins(ProjectLayout& layout) noexcept {
    Allocator& allocator = layout.GetAllocator();
    auto fishing = TryFormat(allocator, "{}/Plugins/Fishing", layout.Root());
    auto racing = TryFormat(allocator, "{}/Plugins/Racing", layout.Root());
    auto ocean = TryFormat(allocator, "{}/Plugins/Ocean", layout.EngineDirectory());
    auto water = TryFormat(allocator, "{}/Plugins/Water", layout.EngineDirectory());
    if (!fishing || !racing || !ocean || !water) {
        return false;
    }

    const StringView fishingNeeds[] = {"Racing", "Water"};
    const StringView oceanNeeds[] = {"Water"};
    // 의존 순서로 준다(배치가 이름 순서로 바꾼다).
    const PluginMountDesc plugins[] = {
        {.name = "Water", .directory = water.Value().View(), .owner = AssetMountOwner::Engine},
        {.name = "Racing", .directory = racing.Value().View()},
        {.name = "Fishing",
         .directory = fishing.Value().View(),
         .gameFeature = true,
         .dependencies = fishingNeeds},
        {.name = "Ocean",
         .directory = ocean.Value().View(),
         .owner = AssetMountOwner::Engine,
         .dependencies = oceanNeeds}};
    return static_cast<bool>(layout.SetPlugins(plugins));
}

inline PackageReadOptions PluginReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = TestEngineVersion;
    return options;
}

inline Span<const uint8> TextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// 편집 장면이다: 루트는 디스크 임시 디렉터리(잠금 파일), 엔진 디렉터리는 그 아래 `Engine`, 콘텐츠는
// 루트에 놓인 메모리 파일 시스템(모든 마운트의 빈 Content). 시험이 파일을 넣고 서비스를 만든다.
struct PluginEditScene {
    PluginEditScene(AssetEnv& env, const char* tag) noexcept
        : root(tag), layout(env.allocator),
          files(env.allocator, Initialized(env.allocator, layout, root)),
          hooks(env.allocator, env.types) {
        auto started = TryParseIso8601("2026-12-01T00:00:00Z");
        clock.now = started ? started.Value().Ticks() : 0;
        ready = root.made && started && layout.MountCount() == SceneMountCount && files.Ready();
        const StringView folders[] = {"Content",
                                      "Config",
                                      "Engine",
                                      "Engine/Content",
                                      "Engine/Config",
                                      "Engine/Plugins",
                                      "Engine/Plugins/Ocean",
                                      "Engine/Plugins/Ocean/Content",
                                      "Engine/Plugins/Water",
                                      "Engine/Plugins/Water/Content",
                                      "Plugins",
                                      "Plugins/Fishing",
                                      "Plugins/Fishing/Content",
                                      "Plugins/Racing",
                                      "Plugins/Racing/Content"};
        for (const StringView folder : folders) {
            ready = ready && files.AddDirectory(folder);
        }

        ready = ready && lock.Acquire(layout, 0);
    }

    // 배치를 정하고 그 루트를 준다(메모리 파일 시스템의 루트).
    static StringView Initialized(Allocator& allocator, ProjectLayout& layout,
                                  const TempProject& project) noexcept {
        auto engine = TryFormat(allocator, "{}/Engine", project.Root());
        if (!engine || !layout.Initialize(project.Root(), engine.Value().View()) ||
            !MountScenePlugins(layout)) {
            return project.Root();
        }

        return layout.Root();
    }

    // path("/Fishing/Leaf")의 파일 이름("Plugins/Fishing/Content/Leaf.rasset" — 장면 루트
    // 기준)이다.
    String FileOf(StringView path) noexcept {
        Allocator& allocator = layout.GetAllocator();
        String out(allocator);
        String full(allocator);
        auto parsed = layout.ParsePath(path);
        CHECK(parsed);
        if (parsed && layout.TryMakeFilePath(parsed.Value(), full)) {
            const usize skip = layout.Root().ByteCount() + 1;
            CHECK(out.TryAssign(full.View().SliceBytes(skip, full.View().ByteCount() - skip)));
        }

        return out;
    }

    // 파일을 넣는다. 없는 상위 폴더도 만든다(폴더가 없으면 훑기가 그 파일을 만나지 못한다).
    bool Put(StringView path, const Array<uint8>& bytes) noexcept {
        const String file = FileOf(path);
        const StringView name = file.View();
        for (usize at = 1; at < name.ByteCount(); ++at) {
            const StringView folder = name.SliceBytes(0, at);
            if (name.Data()[at] == '/' && !files.Has(folder) && !files.AddDirectory(folder)) {
                return false;
            }
        }

        return files.AddFile(name, bytes.View());
    }

    bool Has(StringView path) noexcept {
        return files.Has(FileOf(path).View());
    }

    AssetServiceConfig Config(AssetEnv& env) noexcept {
        AssetServiceConfig config;
        config.packages.types = &env.types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = TestEngineVersion;
        config.packages.registryContext = ContextId{0x504c47454449ull, 1};
        config.packages.registryOptions.names = &env.names;
        config.packages.engineWriteWaitMilliseconds = 0;
        config.clock = &clock;
        return config;
    }

    // index가 새로 훑은 색인과 같은지다.
    bool Matches(AssetEnv& env, const AssetIndex& index) noexcept {
        AssetIndex fresh(env.allocator, layout);
        return fresh.Rebuild(files, PluginReadOptions()) && SameIndex(fresh, index);
    }

    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    ManualAssetClock clock{0};
    AssetDatabaseLock lock;
    bool ready = false;
};

// target의 필드를 text("value=5")로 바꿔 저장한다.
inline bool SetValue(AssetEnv& env, AssetService& service, const AssetDatabaseLock& lock,
                     StringView target, StringView text,
                     AssetDiagnostic* failure = nullptr) noexcept {
    Array<reflection_text::TextAssignment> assignments(env.allocator);
    reflection_text::TextAssignment assignment;
    reflection_text::TextDiagnostics diagnostics(env.allocator);
    return reflection_text::MakeTextAssignment(text, 0, assignment) &&
           assignments.TryPushBack(assignment) &&
           static_cast<bool>(
               service.Set(lock, target, assignments.View(), false, diagnostics, nullptr, failure));
}

} // namespace rocks::plugin_mount_test
