#include "AssetBrowserDragStart.h"

#include "../AssetBrowserLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace asset_browser_drag_start {

constexpr TextLiteral ItemsText =
    Loc("AssetBrowser.Drag.Items", "{Count, plural, one {# item} other {# items}}");

} // namespace asset_browser_drag_start

ui::PointerReply StartAssetDrag(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                Span<const AssetDragItem> items, StringView name) noexcept {
    if (items.IsEmpty()) {
        return {};
    }

    Text label = items.Size() == 1 ? Text::FromValue(name)
                                   : Text::Format(asset_browser_drag_start::ItemsText,
                                                  {{"Count", static_cast<int64>(items.Size())}});
    auto operation = SharedPtr<AssetDragOperation>::TryMake(allocator, allocator, shaper);
    auto ready = operation ? operation.Value()->Initialize(items, Move(label))
                           : Result<void>::Failure(operation.Error());
    if (!ready) {
        Log::Warning(LogAssetBrowser, "A drag of assets could not start ({Error})",
                     ErrorCodeName(ready.Error()));
        return {};
    }

    return ui::PointerReply{.handled = true, .beginDrag = operation.Value()};
}

} // namespace rocks::editor
