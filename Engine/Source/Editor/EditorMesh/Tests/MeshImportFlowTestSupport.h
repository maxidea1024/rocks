#pragma once

#include "../../EditorFramework/Tests/ImportDialogTestSupport.h"
#include "MeshDetailsTestSupport.h"

#include <EditorFramework/Shell/AssetEditorWindow.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Platform/File.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 메시 창 임포트 흐름(LOD·형상·스킨 가중치)의 시험이 함께 쓰는 창과 파일
// 도우미다(MeshLodImportFlowTests.cpp·SkeletalContentImportFlowTests.cpp).
namespace mesh_import_flow_test {

using namespace mesh_details_test;
using namespace rocks::import_dialog_test;

// 알림과 오류 창을 적어 두는 창이다. 오류 창의 제목은 늘 title이어야 한다.
class RecordingWindow final : public editor::AssetEditorWindow {
public:
    RecordingWindow(Allocator& allocator, StringView title) noexcept
        : message(allocator), notice(allocator), detail(allocator), title_(title) {
    }

    AssetId Asset() const noexcept override {
        return {};
    }

    void RequestClose() noexcept override {
    }

    void RequestToolBarRebuild() noexcept override {
    }

    void ShowError(const Text& title, const Text& text) noexcept override {
        ++errors;
        CHECK(ShowsAs(title, title_));
        Keep(text, message);
    }

    void Notify(ui::NotificationInfo&& info, bool showLog) noexcept override {
        ++notices;
        logLink = showLog;
        Keep(info.text, notice);
        Keep(info.subText, detail);
    }

    static void Keep(const Text& text, String& out) noexcept {
        SourceTextContextProvider source;
        out.Clear();
        if (text.IsEmpty()) {
            return;
        }

        auto shown = ResolveText(text, source.Acquire());
        CHECK(shown && out.TryAssign(shown.Value().value.View()).IsOk());
    }

    uint32 errors = 0;
    uint32 notices = 0;
    bool logLink = false;
    String message;
    String notice;
    String detail;

private:
    StringView title_;
};

// 장면의 SourceArt 폴더에 두는 시험 파일이다.
class SourceArt {
public:
    explicit SourceArt(Scene& scene) noexcept : scene_(scene) {
    }

    // name의 절대 경로다.
    String PathOf(StringView name) noexcept {
        String path(scene_.allocator);
        CHECK(path.TryAssign(scene_.assets.session.Layout().Root()) &&
              path.TryAppend("/SourceArt/") && path.TryAppend(name));
        return path;
    }

    bool Put(StringView name, StringView text) noexcept {
        const String path = PathOf(name);
        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const bool written = static_cast<bool>(
            file.WriteAll(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()).status);
        return static_cast<bool>(file.Close()) && written;
    }

    bool Remove(StringView name) noexcept {
        const String path = PathOf(name);
        return static_cast<bool>(
            platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()));
    }

    // dialog가 name을 고르게 한다(빈 이름은 취소).
    bool Pick(ScriptedFileDialog& dialog, StringView name) noexcept {
        dialog.pick.Clear();
        return name.IsEmpty() || dialog.pick.TryAssign(PathOf(name).View()).IsOk();
    }

private:
    Scene& scene_;
};

// id 메시의 패키지가 쥔 bulk 수다.
inline usize BulkCountOf(Scene& scene, uint64 id) noexcept {
    const auto* info = scene.assets.session.Packages().Find(FixedId(id));
    return info != nullptr && info->store != nullptr ? info->store->Count() : 0;
}

} // namespace mesh_import_flow_test
