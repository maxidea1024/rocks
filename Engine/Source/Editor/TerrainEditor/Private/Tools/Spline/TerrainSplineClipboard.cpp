// 복사한 spline의 클립보드(Docs/Design/Terrain 8.12.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "TerrainSplineClipboard.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineText.h>
#include <World/World.h>

namespace rocks {

namespace {

// 클립보드의 글자다. 글자가 없거나 읽지 못하면 비어 있다.
String SplineClipboardText(const ui::Platform& platform) noexcept {
    String text(TerrainAllocator());
    if (platform.readClipboardText == nullptr) {
        return text;
    }

    // 글자가 아닌 것이 들어 있거나 다른 앱이 잡고 있는 것은 흔한 일이라 알리지 않는다.
    if (auto read = platform.readClipboardText(text); !read) {
        text.Clear();
        if (read.Error() == ErrorCode::OutOfMemory) {
            Log::Warning(LogTerrainEditor, "The clipboard is too large to look for copied terrain "
                                           "splines");
        }
    }

    return text;
}

} // namespace

bool TerrainSplineClipboard::HasSplines() const noexcept {
    return TerrainSplineText::IsSplineText(SplineClipboardText(platform_).View());
}

bool TerrainSplineClipboard::Write(const TerrainSplineNetwork& network,
                                   World& world) const noexcept {
    const auto text = TerrainSplineText::Write(network, world.Objects(), world.Access());
    Result<void> written = Result<void>::Failure(ErrorCode::Unsupported);
    if (!text) {
        written = Result<void>::Failure(text.Error());
    } else if (platform_.writeClipboardText != nullptr) {
        written = platform_.writeClipboardText(text.Value().View());
    }

    if (!written) {
        Log::Error(LogTerrainEditor,
                   "The terrain splines could not be put on the clipboard: {Error}",
                   ErrorCodeName(written.Error()));
    }

    return written.IsOk();
}

Optional<TerrainSplineNetwork> TerrainSplineClipboard::Read(World& world) const noexcept {
    const String text = SplineClipboardText(platform_);
    if (!TerrainSplineText::IsSplineText(text.View())) {
        return {};
    }

    usize dropped = 0;
    auto read = TerrainSplineText::Read(text.View(), world.Objects(), world.Access(), dropped);
    if (!read) {
        Log::Error(LogTerrainEditor,
                   "The terrain splines on the clipboard could not be read: {Error}",
                   ErrorCodeName(read.Error()));
        return {};
    }

    if (dropped > 0) {
        Log::Warning(LogTerrainEditor,
                     "{Count} pasted terrain spline segments do not join two different points and "
                     "were left out",
                     dropped);
    }

    return Optional<TerrainSplineNetwork>(Move(read.Value()));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
