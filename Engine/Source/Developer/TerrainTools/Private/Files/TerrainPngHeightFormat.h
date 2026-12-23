#pragma once

#include <TerrainTools/Files/TerrainHeightFileFormat.h>

namespace rocks {

// PNG 높이다(Docs/Design/Terrain 7.9.5절 — UE FLandscapeHeightmapFileFormat_Png). 16 bit 회색이
// 기준이다. 8 bit와 색이 있는 그림도 Warning과 함께 읽는다: 8 bit는 257을 곱하고, 색은 빨강 채널을
// 쓴다(UE FImageCore::CopyImage). 색 공간은 보지 않는다. 쓸 때는 늘 16 bit 회색이다.
class TerrainPngHeightFormat final : public TerrainHeightFileFormat {
public:
    Text Description() const noexcept override;
    Span<const StringView> Extensions() const noexcept override;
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
