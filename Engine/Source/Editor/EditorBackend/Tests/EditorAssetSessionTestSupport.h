#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Platform/File.h>

// 에디터 에셋 세션 시험 장면이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.7절): 디스크 임시
// 프로젝트·엔진 폴더, 마운트별 가짜 변경 원천, 수동 시계. EditorBackend 세션 시험과 AssetBrowser
// 모델 시험이 같이 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor_session_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using asset_fixture::EditableAsset;
using editor::EditorAssetSession;
using editor::EditorAssetSessionConfig;
using platform::DirectoryChangeKind;
using platform::DirectoryEntryKind;

inline constexpr int64 SessionStartTicks = 638000000000000000;
// 세션이 여는 프로젝트의 기술자다(플러그인 없음 — PluginSessionScene은 이 파일을 바꾼다).
inline constexpr const char* SessionProjectFile = "Scene.rocksproject";
inline constexpr const char* SessionProjectText =
    "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\" }\n";

// 결과의 오류다(성공이면 None).
template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 디스크에 path 파일이나 디렉터리가 있는지다.
inline bool FileExists(StringView path) noexcept {
    platform::FileInfo info;
    return static_cast<bool>(
        platform::PhysicalFileSystem().Stat(path.Data(), path.ByteCount(), info));
}

// 시험이 이벤트를 넣는 변경 원천이다(열기 실패를 고를 수 있다).
class SessionChangeSource final : public AssetChangeSource {
public:
    explicit SessionChangeSource(Allocator& allocator) noexcept
        : allocator_(&allocator), events_(allocator) {
    }

    bool Push(DirectoryChangeKind kind, StringView path) noexcept {
        Array<char> text(*allocator_);
        if (!text.TryAppend(Span<const char>(path.Data(), path.ByteCount())) ||
            !text.TryPushBack('\0')) {
            return false;
        }

        Event event{kind, Move(text)};
        return static_cast<bool>(events_.TryPushBack(Move(event)));
    }

    Result<void> Open(StringView root) noexcept override {
        (void)root;
        if (openError != ErrorCode::None) {
            return Result<void>::Failure(openError);
        }

        return Result<void>::Success();
    }

    Result<void> Poll(platform::DirectoryChangeVisitor visitor, void* context) noexcept override {
        usize consumed = 0;
        for (; consumed < events_.Size(); ++consumed) {
            platform::DirectoryChange change;
            change.kind = events_[consumed].kind;
            change.entry = DirectoryEntryKind::File;
            change.path = events_[consumed].path.Data();
            change.pathBytes = events_[consumed].path.Size() - 1;
            if (!visitor(change, context)) {
                break;
            }
        }

        for (usize at = 0; at < consumed; ++at) {
            (void)events_.TryRemoveAt(0);
        }

        return Result<void>::Success();
    }

    void Close() noexcept override {
        events_.Clear();
    }

    ErrorCode openError = ErrorCode::None;

private:
    struct Event {
        DirectoryChangeKind kind;
        Array<char> path;
    };

    Allocator* allocator_;
    Array<Event> events_;
};

// 세션 장면이다: 디스크 임시 프로젝트·엔진 폴더(빈 Content), 마운트별 가짜 원천, 수동 시계.
struct SessionScene {
    // sessionAllocator는 세션과 그 Registry가 쓰는 할당기다(할당 실패 시험 — null이면 env의 것).
    SessionScene(AssetEnv& env, const char* projectTag, const char* engineTag,
                 Allocator* sessionAllocator = nullptr) noexcept
        : allocator(env.allocator), project(projectTag), engine(engineTag),
          clock(SessionStartTicks), hooks(env.allocator, env.types), gameSource(env.allocator),
          engineSource(env.allocator),
          session(sessionAllocator != nullptr ? *sessionAllocator : env.allocator) {
        sources[AssetMountIndex(AssetMount::Game)] = &gameSource;
        sources[AssetMountIndex(AssetMount::Engine)] = &engineSource;
    }

    // 엔진 Content와 프로젝트 기술자를 만들고, sources가 있으면 프로젝트 Content에 시험 원본 다섯을
    // 쓴다.
    bool Prepare(AssetEnv& env, const Sources* sources) noexcept {
        if (!project.made || !engine.made || !MakeDirectory(engine.Root(), "/Content") ||
            !MakeDirectory(project.Root(), "/Content") ||
            !WriteText(project.Root(), SessionProjectFile, SessionProjectText)) {
            return false;
        }

        if (sources == nullptr) {
            return true;
        }

        return WriteContentFile(env.allocator, project, "Base.rasset", sources->base.View()) &&
               WriteContentFile(env.allocator, project, "Derived.rasset",
                                sources->derived.View()) &&
               WriteContentFile(env.allocator, project, "Hero.rasset", sources->hero.View()) &&
               WriteContentFile(env.allocator, project, "Villain.rasset",
                                sources->villain.View()) &&
               WriteContentFile(env.allocator, project, "Leaf.rasset", sources->leaf.View());
    }

    bool MakeDirectory(StringView root, StringView child) noexcept {
        String path(allocator);
        return path.TryAssign(root) && path.TryAppend(child) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.View().Data(),
                                           path.View().ByteCount());
    }

    // root 아래 relative 파일에 text를 쓴다(폴더는 있어야 한다).
    bool WriteText(StringView root, StringView relative, StringView text) noexcept {
        String path(allocator);
        platform::File file;
        return path.TryAssign(root) && path.TryAppend("/") && path.TryAppend(relative) &&
               file.Open(platform::PhysicalFileSystem(), path.View().Data(),
                         path.View().ByteCount(), platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    EditorAssetSessionConfig Config(AssetEnv& env, bool engineOnly = false) noexcept {
        EditorAssetSessionConfig config;
        config.projectRoot = engineOnly ? StringView() : project.Root();
        config.engineRoot = engine.Root();
        config.types = &env.types;
        config.names = &env.names;
        config.hooks = &hooks;
        config.sources = sources;
        config.clock = &clock;
        config.engineVersion = TestEngineVersion;
        return config;
    }

    bool Open(AssetEnv& env, bool engineOnly = false) noexcept {
        return static_cast<bool>(session.Open(Config(env, engineOnly)));
    }

    // 프로젝트 Content 아래 relative의 절대 경로다.
    String ContentPath(StringView relative) noexcept {
        String path(allocator);
        (void)(path.TryAssign(project.Root()) && path.TryAppend("/Content/") &&
               path.TryAppend(relative));
        return path;
    }

    const AssetIndexEntry* Entry(StringView text) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        if (!path) {
            return nullptr;
        }

        auto entry = session.Service().Index().FindByPath(path.Value());
        return entry ? entry.Value() : nullptr;
    }

    // EditableAsset 패키지를 text에 만들어 저장한다(열린 채 남는다).
    bool CreateSaved(StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        auto scope = session.BeginWrite();
        return path && scope &&
               session.Packages().Create(path.Value(), GeneratedType<EditableAsset>::Id(),
                                         FixedId(id)) &&
               session.Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
    }

    Allocator& allocator;
    TempProject project;
    TempProject engine;
    ManualAssetClock clock;
    AssetTypeHookTable hooks;
    SessionChangeSource gameSource;
    SessionChangeSource engineSource;
    // 마운트 번호 순서의 변경 원천이다(플러그인 마운트는 세션의 기본 원천을 쓴다).
    AssetChangeSource* sources[AssetMountIndex(AssetMount::FirstPlugin)] = {};
    EditorAssetSession session;
};

} // namespace rocks::editor_session_test

#endif
