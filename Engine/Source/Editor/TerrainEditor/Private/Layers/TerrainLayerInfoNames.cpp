// 새 layer info 에셋의 폴더와 이름(Docs/Design/Terrain 8.10.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainLayerInfoFolder.h"
#include "TerrainLayerInfoNames.h"

#include <Core/Error.h>
#include <Core/Text/NameComponent.h>

namespace rocks {

namespace {

constexpr StringView LayerInfoFolderSuffix("_sharedassets");
constexpr StringView LayerInfoNameSuffix("_LayerInfo");
// 이름이 글자로 시작하지 않으면 앞에 붙인다.
constexpr StringView LayerInfoNamePrefix("Layer");
// 번호 하나("_4294967295")가 들어가는 길이다.
constexpr usize LayerInfoNumberBytes = 16;

// text의 앞에서 많아야 maxBytes byte다. 글자의 가운데를 자르지 않는다.
StringView LayerInfoCut(StringView text, usize maxBytes) noexcept {
    if (text.ByteCount() <= maxBytes) {
        return text;
    }

    // UTF-8의 이어지는 byte(10xxxxxx)에서 끊으면 앞 글자로 물러난다.
    usize count = maxBytes;
    while (count > 0 && (static_cast<uint8>(text.Data()[count]) & 0xC0u) == 0x80u) {
        --count;
    }

    return text.SliceBytes(0, count);
}

} // namespace

Result<void> TerrainLayerInfoNames::AppendFolder(const TerrainLayerInfoFolder& folder,
                                                 StringView levelPath,
                                                 StringBuilderBase& out) noexcept {
    StringView path = folder.isUsed ? folder.path.View() : StringView();
    while (path.EndsWith("/", StringComparison::CaseSensitive)) {
        path = path.SliceBytes(0, path.ByteCount() - 1);
    }

    if (!path.IsEmpty()) {
        return out.TryAppend(path);
    }

    if (levelPath.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    usize nameStart = levelPath.ByteCount();
    while (nameStart > 0 && levelPath.Data()[nameStart - 1] != '/') {
        --nameStart;
    }

    const StringView name =
        LayerInfoCut(levelPath.SliceBytes(nameStart, levelPath.ByteCount() - nameStart),
                     MaxNameComponentBytes - LayerInfoFolderSuffix.ByteCount());
    const StringView parts[] = {levelPath.SliceBytes(0, nameStart), name, LayerInfoFolderSuffix};
    return out.TryAppendJoin(parts, StringView());
}

Result<void> TerrainLayerInfoNames::AppendName(StringView layerName, uint32 number,
                                               StringBuilderBase& out) noexcept {
    StringBuilder<MaxNameComponentBytes> clean(out.GetAllocator());
    if (auto cleaned = AppendCleanNameComponent(layerName, LayerInfoNamePrefix, clean); !cleaned) {
        return Result<void>::Failure(cleaned.Error());
    }

    char digits[LayerInfoNumberBytes];
    FixedStringBuilder suffix{Span<char>(digits)};
    if (number > 0) {
        if (auto formatted = suffix.TryAppendFormat("_{}", number); !formatted) {
            return formatted;
        }
    }

    const usize room =
        MaxNameComponentBytes - LayerInfoNameSuffix.ByteCount() - suffix.View().ByteCount();
    const StringView parts[] = {LayerInfoCut(clean.View(), room), LayerInfoNameSuffix,
                                suffix.View()};
    return out.TryAppendJoin(parts, StringView());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
