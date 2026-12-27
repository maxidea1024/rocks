#pragma once

#include "StaticMeshConversionDialogs.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetBrowsing;

// 셸의 경로 대화 상자와 메시지 창을 쓰는 구현이다. browsing은 셸이 패널보다 오래 쥔다.
class ShellStaticMeshDialogs final : public StaticMeshConversionDialogs {
public:
    ShellStaticMeshDialogs(Allocator& allocator, ShellAssetBrowsing& browsing,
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
