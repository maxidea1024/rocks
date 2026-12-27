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
    for (usize index = 0; index < layer.ByteCount(); ++index) {
        const char character = layer.Data()[index];
        const char kept = LayerFileNameAllows(character) ? character : LayerFileNameReplacement;
        if (auto appended = out.TryAppendRepeated(kept, 1); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
