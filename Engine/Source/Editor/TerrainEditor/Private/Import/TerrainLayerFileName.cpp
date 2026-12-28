// 칠 layer의 이름으로 만드는 파일 이름(Docs/Design/Terrain 8.10.6절 TN8e4).
#include "TerrainLayerFileName.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

constexpr StringView LayerFileNameForbidden("<>:\"/\\|?*");
constexpr char LayerFileNameReplacement = '_';
// 이보다 작은 글자는 제어 문자다.
constexpr char LayerFileNameFirstPrintable = ' ';

bool LayerFileNameAllows(char character) noexcept {
    // 0x80부터의 byte는 UTF-8 글자의 조각이고, char가 부호 있으면 음수다.
    if (character >= 0 && character < LayerFileNameFirstPrintable) {
        return false;
    }

    for (usize index = 0; index < LayerFileNameForbidden.ByteCount(); ++index) {
        if (LayerFileNameForbidden.Data()[index] == character) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> AppendTerrainLayerFileName(StringView layer, StringBuilderBase& out) noexcept {
    // 바꿀 글자는 모두 ASCII라, 그 사이를 통째로 붙이면 UTF-8 글자를 가르지 않는다.
    usize begin = 0;
    for (usize index = 0; index < layer.ByteCount(); ++index) {
        if (LayerFileNameAllows(layer.Data()[index])) {
            continue;
        }

        if (auto kept = out.TryAppend(layer.SliceBytes(begin, index - begin)); !kept) {
            return kept;
        }

        if (auto replaced = out.TryAppendRepeated(LayerFileNameReplacement, 1); !replaced) {
            return replaced;
        }

        begin = index + 1;
    }

    return out.TryAppend(layer.SliceBytes(begin, layer.ByteCount() - begin));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
