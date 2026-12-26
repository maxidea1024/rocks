#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellUnsavedEdits.h"
#include "../Private/Shell/ShellUnsavedEditsHost.h"

#include <Base/Compiler.h>
#include <Core/Delegate.h>
#include <Core/FileRead.h>
#include <TestSupport/Test.h>

// 저장하지 않은 에셋 변경 보이기 시험의 공용 재료다: 원천과 viewport를 대신하는 host, 저장한 에셋
// 둘이 열린 세션.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::shell_unsaved_edits_test {

using namespace rocks::editor_session_test;
using editor::ShellUnsavedEdits;
using editor::ShellUnsavedEditsHost;

inline constexpr uint64 HeroEditId = 3290;
inline constexpr uint64 OtherEditId = 3291;
inline constexpr uint64 NewEditId = 3292;
inline constexpr uint64 PreviewEditId = 3293;
inline constexpr uint64 PreviewBaseEditId = 3294;
inline constexpr StringView HeroEditPath = "/Game/ShellEdits/Hero";
inline constexpr StringView OtherEditPath = "/Game/ShellEdits/Other";
inline constexpr StringView NewEditPath = "/Game/ShellEdits/New";
inline constexpr StringView EditsFolder = "/EditorPreview";

// 원천과 viewport 대신이다: 에셋마다 지금 읽는 사본을 적고, 정한 오류로 거부한다.
class FakeEditsHost final : public ShellUnsavedEditsHost {
public:
    struct Copy {
        AssetId asset;
        String path;
        // 미리보기 에셋이면 원래 에셋이다(아니면 null).
        AssetId original{};
        // 미리보기 에셋을 보이는 에셋이다(없으면 null).
        AssetCopyUse use{};
    };

    explicit FakeEditsHost(Allocator& allocator) noexcept
        : allocator(allocator), copies(allocator), refreshed(allocator) {
    }

    bool IsEditing() const noexcept override {
        return isEditing;
    }

    bool IsUpdating() const noexcept override {
        return isUpdating;
    }

    bool HasShownSaved(AssetId, const PackageFingerprint&) const noexcept override {
        return hasShownSaved;
    }

    Result<void> PrepareCopy(AssetId asset) noexcept override {
        ++prepareCalls;
        if (prepareError != ErrorCode::None) {
            return Result<void>::Failure(prepareError);
        }

        return onPrepare ? onPrepare.Execute(asset) : Result<void>::Success();
    }

    Result<void> UseCopy(AssetId asset, StringView path) noexcept override {
        ++useCalls;
        if (useError != ErrorCode::None) {
            return Result<void>::Failure(useError);
        }

        return Keep(asset, {}, path);
    }

    Result<void> UsePreviewCopy(AssetId preview, AssetId original, StringView path,
                                const AssetCopyUse& use) noexcept override {
        ++previewCalls;
        if (preview == refusedPreview) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        return previewError == ErrorCode::None ? Keep(preview, original, path, use)
                                               : Result<void>::Failure(previewError);
    }

    Result<void> UseSaved(AssetId asset) noexcept override {
        if (savedError != ErrorCode::None) {
            return Result<void>::Failure(savedError);
        }

        for (usize at = 0; at < copies.Size(); ++at) {
            if (copies[at].asset == asset) {
                (void)copies.TryRemoveAt(at);
                break;
            }
        }

        return Result<void>::Success();
    }

    bool IsReading(StringView path) const noexcept override {
        bool isReading = holdsFiles;
        for (const Copy& copy : copies) {
            isReading = isReading || copy.path.View() == path;
        }

        return isReading;
    }

    Result<void> Refresh(Span<const AssetId> assets) noexcept override {
        ++refreshCalls;
        refreshed.Clear();
        if (auto kept = refreshed.TryAppend(assets); !kept) {
            return kept;
        }

        return refreshError == ErrorCode::None ? Result<void>::Success()
                                               : Result<void>::Failure(refreshError);
    }

    Result<void> Keep(AssetId asset, AssetId original, StringView path,
                      const AssetCopyUse& use = {}) noexcept {
        (void)UseSaved(asset);
        Copy copy{asset, String(allocator), original, use};
        if (auto kept = copy.path.TryAssign(path); !kept) {
            return kept;
        }

        return copies.TryPushBack(Move(copy));
    }

    // id가 읽는 사본의 경로다(없으면 빈 값 — 저장된 파일).
    StringView PathOf(uint64 id) const noexcept {
        for (const Copy& copy : copies) {
            if (copy.asset == FixedId(id)) {
                return copy.path.View();
            }
        }

        return {};
    }

    // 미리보기 에셋 id를 보이는 에셋이다(사본이 없으면 null).
    AssetId ShownOn(uint64 id) const noexcept {
        return UseOf(id).shownOn;
    }

    // 미리보기 에셋 id를 보이는 방식이다(사본이 없으면 기본값).
    AssetCopyUse UseOf(uint64 id) const noexcept {
        for (const Copy& copy : copies) {
            if (copy.asset == FixedId(id)) {
                return copy.use;
            }
        }

        return {};
    }

    Allocator& allocator;
    Array<Copy> copies;
    Array<AssetId> refreshed;
    // 쓰기 전에 맞추는 일이다(비면 없음).
    Delegate<Result<void>(AssetId)> onPrepare;
    uint32 prepareCalls = 0;
    uint32 useCalls = 0;
    uint32 previewCalls = 0;
    uint32 refreshCalls = 0;
    bool isEditing = false;
    bool isUpdating = false;
    bool hasShownSaved = true;
    bool holdsFiles = false;
    ErrorCode prepareError = ErrorCode::None;
    ErrorCode useError = ErrorCode::None;
    ErrorCode previewError = ErrorCode::None;
    ErrorCode savedError = ErrorCode::None;
    // 이 미리보기 에셋만 거부한다(null이면 없다).
    AssetId refusedPreview{};
    ErrorCode refreshError = ErrorCode::None;
};

// 저장한 에셋 둘이 열린 세션이다.
struct EditsScene {
    EditsScene() noexcept
        : scene(env, "shell-unsaved-edits-project", "shell-unsaved-edits-engine"),
          host(env.allocator) {
    }

    bool Prepare() noexcept {
        return env.Ready() && scene.Prepare(env, nullptr) && scene.Open(env) &&
               scene.CreateSaved(HeroEditPath, HeroEditId) &&
               scene.CreateSaved(OtherEditPath, OtherEditId);
    }

    EditorPackageSet& Packages() noexcept {
        return scene.session.Packages();
    }

    StringView SavedDirectory() noexcept {
        return scene.session.Layout().SavedDirectory();
    }

    bool Edit(uint64 id, int32 level) noexcept {
        auto* asset =
            Pointer<EditableAsset>(Packages().Registry(), RepresentativeOf(Packages(), id));
        if (asset == nullptr) {
            return false;
        }

        asset->level = level;
        return Packages().MarkDirty(FixedId(id)).IsOk();
    }

    bool Save(uint64 id) noexcept {
        auto scope = scene.session.BeginWrite();
        return scope &&
               Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{}).IsOk();
    }

    // 사본 폴더의 파일 수다(폴더가 없으면 0).
    usize CopyCount() noexcept {
        String folder(env.allocator);
        Array<String> paths(env.allocator);
        bool exists = false;
        const bool listed = folder.TryAssign(SavedDirectory()) && folder.TryAppend(EditsFolder) &&
                            ListDirectoryFiles(platform::PhysicalFileSystem(), folder.View(),
                                               EditorPackageExtension, paths, exists);
        CHECK(listed);
        return paths.Size();
    }

    bool FileExists(StringView path) noexcept {
        bool exists = false;
        return platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists) &&
               exists;
    }

    AssetEnv env;
    SessionScene scene;
    FakeEditsHost host;
};

} // namespace rocks::shell_unsaved_edits_test

#endif
