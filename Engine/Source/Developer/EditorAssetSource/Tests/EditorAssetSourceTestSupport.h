#pragma once

#include "../../AssetCooker/Tests/CookProjectTestSupport.h"

#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookRootLock.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorAssetSource/EditorAssetSource.h>
#include <Platform/Fatal.h>
#include <string.h>

// 에디터 원천 시험 장면이다(Docs/Design/AssetSystem 22.4절 5 "AS5d 세부"): 쿠킹 흐름 시험의
// 프로젝트 장면(Sources 여덟·메모리 파일 시스템·DB 잠금) 위에 호스트 프로필(Vulkan 하나)·hook
// 표·너겟 캐시· 원천 설정을 둔다. 게임 쿠킹 결과를 원천 기록으로 바꿔 쓰는 도움 함수와 로그 캡처가
// 있다.
namespace rocks::editor_source_test {

using namespace rocks::cook_project_test;

inline constexpr StringView SourceRoot = "Saved/EditorCooked/Windows";
inline constexpr StringView SourceRecord = "Saved/EditorCooked/Windows/EditorCookedManifest.rman";
inline constexpr StringView GameRoot = "Saved/Cooked/Windows";
inline constexpr StringView DeviceBackend = "Vulkan";
inline constexpr StringView DeviceFormats[] = {"VK_SM6"};
inline constexpr ContextId SourceContext{0x534f555243453031ull, 2};

// 로그 문구를 모은다(레벨·문구).
class SourceLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 1024;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            const usize bytes = event.message.ByteCount() < TextBytes - 1
                                    ? event.message.ByteCount()
                                    : TextBytes - 1;
            memcpy(messages[count], event.message.Data(), bytes);
            messages[count][bytes] = 0;
            levels[count] = event.level;
            ++count;
        }

        return Result<void>::Success();
    }

    char messages[MaxRecords][TextBytes]{};
    LogLevel levels[MaxRecords]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct SourceLogs {
    SourceLogs() noexcept : logs(allocator, MakeConfig()), installed(Started(logs, capture)) {
    }

    static LogSystem& Started(LogSystem& logs, SourceLogCapture& capture) noexcept {
        {
            SystemAllocator resetAllocator;
            LogSystem reset(resetAllocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }

        return logs;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    // level 기록 중 문구에 first·second가 모두 든 것의 수다.
    uint32 Count(LogLevel level, StringView first, StringView second = StringView()) noexcept {
        (void)logs.Pump();
        uint32 found = 0;
        for (uint32 index = 0; index < capture.count; ++index) {
            const StringView message(capture.messages[index]);
            if (capture.levels[index] == level &&
                message.Contains(first, StringComparison::CaseSensitive) &&
                message.Contains(second, StringComparison::CaseSensitive)) {
                ++found;
            }
        }

        return found;
    }

    // 모은 기록을 비운다.
    void Clear() noexcept {
        (void)logs.Pump();
        capture.count = 0;
    }

    SystemAllocator allocator;
    SourceLogCapture capture;
    LogSystem logs;
    LogInstallScope installed;
};

// 원천 장면이다.
struct SourceScene {
    SourceScene(AssetEnv& sceneEnv, const char* tag) noexcept
        : env(sceneEnv), project(sceneEnv, tag), hooks(sceneEnv.allocator, sceneEnv.types),
          host(sceneEnv.allocator), nuggets(sceneEnv.allocator, project.files, clock) {
        String backend(env.allocator);
        String key(env.allocator);
        String format(env.allocator);
        ShaderFormatList list(env.allocator);
        ready = project.ready && host.id.TryAssign("Windows") && backend.TryAssign(DeviceBackend) &&
                host.graphicsBackends.TryPushBack(Move(backend)) && key.TryAssign(DeviceBackend) &&
                format.TryAssign(DeviceFormats[0]) && list.formats.TryPushBack(Move(format)) &&
                host.shaderFormats.Insert(Move(key), Move(list));
    }

    EditorAssetSourceConfig Config() noexcept {
        EditorAssetSourceConfig config;
        config.types = &env.types;
        config.names = &env.names;
        config.files = &project.files;
        config.layout = &project.layout;
        config.index = &project.index;
        config.lock = &project.lock;
        config.hooks = &hooks;
        config.processors = &project.processors;
        config.nuggets = &nuggets;
        config.hostProfile = &host;
        config.settings = &project.settings;
        config.engineContent = &project.engineContent;
        config.deviceBackend = DeviceBackend;
        config.deviceShaderFormats = DeviceFormats;
        config.registryContext = SourceContext;
        config.engineConfigDirectory = "Engine/Config";
        config.projectConfigDirectory = "Config";
        config.cookedBy = TestEngineVersion;
        // 메모리 파일 시스템·셸과 같은 처리기 표라 Inline이다(22.4.2 1 — Thread 시험은
        // ThreadScene).
        config.prepareMode = EditorPrepareMode::Inline;
        return config;
    }

    // 게임 쿠킹(Saved/Cooked/Windows)을 하고, 그 매니페스트 머리를 header로 바꿔 원천 기록으로 쓰고
    // 패키지 파일을 원천 루트로 복사한다(edit가 있으면 쓰기 전에 항목을 고친다).
    template <class Edit>
    bool SeedRecord(const CookedManifest& header, Edit&& edit) noexcept {
        CookProjectResult result(env.allocator);
        if (!CookProject(env.allocator, project.Request(), result) || !result.published) {
            return false;
        }

        StringBuilder<128> gameManifest(env.allocator);
        if (!gameManifest.TryAppendFormat("{}/{}", GameRoot, CookedManifestFileName)) {
            return false;
        }

        auto read = ReadCookedManifest(env.allocator, project.files.Bytes(gameManifest.View()));
        if (!read) {
            return false;
        }

        CookedManifest& record = read.Value();
        record.profileSettings = header.profileSettings;
        record.cookSettings = header.cookSettings;
        record.engineContentSettings = header.engineContentSettings;
        record.shaderSettings = header.shaderSettings;
        record.cookerVersion = header.cookerVersion;
        record.cookedBy = header.cookedBy;
        record.backends.Clear();
        for (const CookedManifestBackend& backend : header.backends) {
            CookedManifestBackend& copy = *record.backends.TryEmplaceBack(env.allocator).Value();
            copy.preview = backend.preview;
            if (!copy.name.TryAssign(backend.name.View())) {
                return false;
            }

            for (const String& format : backend.formats) {
                String formatCopy(env.allocator);
                if (!formatCopy.TryAssign(format.View()) ||
                    !copy.formats.TryPushBack(Move(formatCopy))) {
                    return false;
                }
            }
        }

        edit(record);
        Array<uint8> bytes(env.allocator);
        if (!WriteCookedManifest(env.allocator, record, bytes)) {
            return false;
        }

        return CopyPackages() && WriteRecord(bytes.View());
    }

    bool SeedRecord(const CookedManifest& header) noexcept {
        return SeedRecord(header, [](CookedManifest&) noexcept {});
    }

    // 게임 루트 Packages 아래 노드를 원천 루트로 복사한다(디렉터리는 부모 먼저 — 노드 순서).
    bool CopyPackages() noexcept {
        StringBuilder<128> prefix(env.allocator);
        if (!prefix.TryAppendFormat("{}/Packages", GameRoot) ||
            !EnsureDirectory("Saved/EditorCooked") || !EnsureDirectory(SourceRoot)) {
            return false;
        }

        // 복사 중 노드가 늘어나므로 처음 수까지만 본다.
        const usize count = project.files.NodeCount();
        for (usize index = 0; index < count; ++index) {
            const StringView name = project.files.NodeName(index);
            if (!name.StartsWith(prefix.View(), StringComparison::CaseSensitive)) {
                continue;
            }

            StringBuilder<192> target(env.allocator);
            if (!target.TryAppendFormat("{}{}", SourceRoot,
                                        name.SliceBytes(GameRoot.ByteCount(),
                                                        name.ByteCount() - GameRoot.ByteCount()))) {
                return false;
            }

            // 노드 표가 자라면 내용 span이 무효일 수 있어 먼저 복사한다. 이미 있는 파일은 바꾼다.
            Array<uint8> bytes(env.allocator);
            if (!bytes.TryAppend(project.files.Bytes(name))) {
                return false;
            }

            if (bytes.IsEmpty()) {
                if (!EnsureDirectory(target.View())) {
                    return false;
                }

                continue;
            }

            project.files.Remove(target.View());
            if (!project.files.AddFile(target.View(), bytes.View())) {
                return false;
            }
        }

        return true;
    }

    bool EnsureDirectory(StringView relative) noexcept {
        return project.files.Has(relative) || project.files.AddDirectory(relative);
    }

    // Content 아래 relative에 T 대표 에셋 하나(id, 태그)의 패키지를 더한다(색인은 Reindex로 다시
    // 만든다).
    template <class T>
    bool AddAsset(StringView relative, uint64 id, Span<const PackageTagInput> tags) noexcept {
        RootRef<Package> package;
        ObjectRegistry& registry = *env.source;
        const ObjectHandle asset = MakeAsset<T>(registry, id, package);
        auto written = WritePackageTags(env.allocator, tags);
        if (asset.IsNull() || !written) {
            return false;
        }

        PackageWriteOptions options = EditorOptions();
        options.tags = written.Value().View();
        const Array<uint8> bytes = Write(env.allocator, registry, package.Handle(), options);
        return !bytes.IsEmpty() && project.files.AddFile(relative, bytes.View());
    }

    // PrimaryAsset 규칙 하나(type, 디렉터리 하나)를 쿠킹 설정에 더한다(원천 Initialize 전에).
    bool AddPrimaryRule(StringView type, StringView directory) noexcept {
        PrimaryAssetRule rule(env.allocator);
        String path(env.allocator);
        return rule.type.TryAssign(type) && path.TryAssign(directory) &&
               rule.directories.TryPushBack(Move(path)) &&
               project.settings.primaryAssets.TryPushBack(Move(rule));
    }

    bool Reindex() noexcept {
        return static_cast<bool>(project.index.Rebuild(project.files, ProjectScene::ReadOptions()));
    }

    bool WriteRecord(Span<const uint8> bytes, MemoryFault fault = MemoryFault::None) noexcept {
        project.files.Remove(SourceRecord);
        return EnsureDirectory("Saved/EditorCooked") && EnsureDirectory(SourceRoot) &&
               project.files.AddFile(SourceRecord, bytes, fault);
    }

    // 원천 루트 Packages 아래 파일 수다.
    usize SourcePackageFiles() const noexcept {
        StringBuilder<128> prefix(env.allocator);
        if (!prefix.TryAppendFormat("{}/Packages/", SourceRoot)) {
            return 0;
        }

        usize files = 0;
        for (usize index = 0; index < project.files.NodeCount(); ++index) {
            const StringView name = project.files.NodeName(index);
            if (name.StartsWith(prefix.View(), StringComparison::CaseSensitive) &&
                !project.files.Bytes(name).IsEmpty()) {
                ++files;
            }
        }

        return files;
    }

    // 원천 루트 잠금을 다른 객체가 잡을 수 있는지다(원천이 놓았는지).
    bool SourceLockFree() noexcept {
        CookRootLock other;
        const bool acquired =
            static_cast<bool>(other.Acquire(env.allocator, project.layout.SavedDirectory(),
                                            CookRootKind::EditorSource, "Windows", 0));
        other.Release();
        return acquired;
    }

    AssetEnv& env;
    ProjectScene project;
    AssetTypeHookTable hooks;
    TargetProfile host;
    NuggetSystemClock clock;
    NuggetCache nuggets;
    bool ready = false;
};

} // namespace rocks::editor_source_test
