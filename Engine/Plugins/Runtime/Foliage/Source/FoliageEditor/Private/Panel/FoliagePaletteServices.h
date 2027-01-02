#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Panels/PanelContext.h>

namespace rocks {

// 팔레트가 쓰는 셸의 것이다. shaper 말고는 없을 수 있고(셸 밖 시험), 그러면 그 일은 하지 못한다.
// 모두 패널보다 오래 산다.
struct FoliagePaletteServices {
    SharedPtr<ui::TextShaper> shaper;
    editor::EditorAssetSession* assets = nullptr;
    editor::ShellAssetEvents* assetEvents = nullptr;
    editor::AssetKindRegistry* kinds = nullptr;
    editor::ShellAssetBrowsing* browsing = nullptr;
    editor::ShellContentSaving* saving = nullptr;
    editor::AssetThumbnailService* thumbnails = nullptr;
    const editor::EditorCommands* commands = nullptr;

    static FoliagePaletteServices Of(const editor::PanelContext& context) noexcept {
        return {.shaper = context.shaper,
                .assets = context.assets,
                .assetEvents = context.assetEvents,
                .kinds = context.kinds,
                .browsing = context.assetBrowsing,
                .saving = context.saving,
                .thumbnails = context.thumbnails,
                .commands = context.commands};
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
