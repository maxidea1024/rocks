#pragma once

#include <TerrainTools/Files/TerrainHeightFileFormat.h>

namespace rocks {

// 헤더 없는 16 bit 높이다(Docs/Design/Terrain 7.9.5절 — UE FLandscapeHeightmapFileFormat_Raw,
// little-endian). 같은 이름의 .json에 width, height, bpp가 있으면 그 크기다. 없으면 .r16은
// 정사각형일 때만 읽고 .raw는 읽지 못한다. 쓸 때는 .json을 함께 쓴다. 정사각형 .r16이면 옛
// .json이 남아 있을 때만 고친다.
class TerrainRawHeightFormat final : public TerrainHeightFileFormat {
public:
    Text Description() const noexcept override;
    Span<const StringView> Extensions() const noexcept override;
    Result<void> Companions(StringView path, Array<String>& companions) const noexcept override;
    TerrainFileReport ReadSizes(platform::FileSystem& files, StringView path,
                                Array<TerrainFileSize>& sizes) const noexcept override;
    TerrainFileReport ReadHeights(platform::FileSystem& files, StringView path,
                                  const TerrainFileSize& size,
                                  Array<uint16>& heights) const noexcept override;
    bool CanWrite() const noexcept override {
        return true;
    }

    TerrainFileReport EncodeHeights(StringView path, const TerrainFileSize& size,
                                    Span<const uint16> heights,
                                    Array<TerrainEncodedFile>& encoded) const noexcept override;
};

} // namespace rocks
