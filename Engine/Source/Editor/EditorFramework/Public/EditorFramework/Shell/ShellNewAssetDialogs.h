#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Shell/NewAssetDialogs.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetBrowsing;

// 셸의 경로 대화상자와 메시지 창을 쓰는 구현이다. browsing은 셸이 패널보다 오래 쥔다. allocator는
// 열린 대화상자보다 오래 산다(보기를 닫아도 대화상자는 남을 수 있어서 에셋 세션의 것을 준다).
//
// 사용 예:
//   Allocator& allocator = ui.assets.assets->Packages().Registry().ObjectAllocator();
//   auto dialogs = SharedPtr<ShellNewAssetDialogs>::TryMake(allocator, allocator,
//                                                           *ui.assets.browsing, ui.shaper,
//                                                           ui.platform);
class ROCKS_EDITORFRAMEWORK_API ShellNewAssetDialogs final : public NewAssetDialogs {
public:
    ShellNewAssetDialogs(Allocator& allocator, ShellAssetBrowsing& browsing,
                         SharedPtr<ui::TextShaper> shaper, const ui::Platform& platform) noexcept;

    Result<void> AskPath(const ui::Element& from, const ShellPathDialogArgs& args,
                         PathDialogCallback&& done) noexcept override;
    Result<void> ShowError(const ui::Element& from, Text&& message) noexcept override;

private:
    Allocator& allocator_;
    ShellAssetBrowsing& browsing_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
};

} // namespace rocks::editor
