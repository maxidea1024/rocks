// 지형 복사본의 클립보드(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainRegionClipboard.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionText.h>

namespace rocks {

namespace {

// 클립보드의 글자다. 글자가 없거나 읽지 못하면 비어 있다.
String RegionClipboardText(const ui::Platform& platform) noexcept {
    String text(TerrainAllocator());
    if (platform.readClipboardText == nullptr) {
        return text;
    }

    // 글자가 아닌 것이 들어 있으면 NotFound다. 다른 앱이 잡고 있는 것도 흔한 일이라 알리지 않는다.
    if (auto read = platform.readClipboardText(text); !read) {
        text.Clear();
        if (read.Error() == ErrorCode::OutOfMemory) {
            Log::Warning(LogTerrainEditor, "The clipboard is too large to look for a copied "
                                           "terrain region");
        }
    }

    return text;
}

} // namespace

SharedPtr<const TerrainRegionClip>
TerrainRegionClipboard::TakeNew(const TerrainRegionClip* held) noexcept {
    const String text = RegionClipboardText(platform_);
    const Optional<Guid> id = TerrainRegionText::FindId(text.View());
    if (!id || *id == failed_ || (held != nullptr && *id == held->id)) {
        return {};
    }

    auto read = TerrainRegionText::Read(text.View());
    if (!read) {
        failed_ = *id;
        Log::Warning(LogTerrainEditor,
                     "The terrain region on the clipboard could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        return {};
    }

    return Move(read.Value());
}

void TerrainRegionClipboard::Write(const TerrainRegionClip& clip) const noexcept {
    if (platform_.writeClipboardText == nullptr) {
        return;
    }

    const auto text = TerrainRegionText::Write(clip);
    const Result<void> written = text ? platform_.writeClipboardText(text.Value().View())
                                      : Result<void>::Failure(text.Error());
    if (!written) {
        Log::Warning(LogTerrainEditor,
                     "The copied terrain region could not be put on the clipboard, so other "
                     "editors cannot paste it: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

void TerrainRegionClipboard::Clear() const noexcept {
    if (platform_.writeClipboardText == nullptr ||
        !TerrainRegionText::FindId(RegionClipboardText(platform_).View())) {
        return;
    }

    if (auto written = platform_.writeClipboardText(StringView()); !written) {
        Log::Warning(LogTerrainEditor,
                     "The terrain region could not be removed from the clipboard: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
