// 높이 파일 형식의 기본 동작(Docs/Design/Terrain 7.9.5절, 8.9.8절).
#include "TerrainFileMessages.h"

#include <TerrainTools/Files/TerrainHeightFileFormat.h>

namespace rocks {

TerrainFileReport
TerrainHeightFileFormat::EncodeHeights(StringView path, const TerrainFileSize& size,
                                       Span<const uint16> heights,
                                       Array<TerrainEncodedFile>& encoded) const noexcept {
    (void)size;
    (void)heights;
    encoded.Clear();
    return TerrainFileMessages::NotWritable(path);
}

} // namespace rocks
