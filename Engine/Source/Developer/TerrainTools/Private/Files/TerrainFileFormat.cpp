// 지형 파일 형식의 기본 동작(Docs/Design/Terrain 7.9.5절).
#include <TerrainTools/Files/TerrainFileFormat.h>

namespace rocks {

TerrainFileFormat::~TerrainFileFormat() = default;

Result<void> TerrainFileFormat::Companions(StringView path,
                                           Array<String>& companions) const noexcept {
    (void)path;
    companions.Clear();
    return Result<void>::Success();
}

} // namespace rocks
