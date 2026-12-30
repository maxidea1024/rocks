#pragma once

#include <TerrainTools/Files/TerrainSampleFormat.h>

namespace rocks {

// PNG다(Docs/Design/Terrain 7.9.5절, 8.10.6절 — UE FLandscapeHeightmapFileFormat_Png,
// FLandscapeWeightmapFileFormat_Png). 높이는 16 bit 회색, weight는 8 bit 회색이 기준이고 늘 그렇게
// 쓴다. 다른 그림도 Warning과 함께 읽는다: 색이 있으면 빨강 채널을 쓰고, bit 수가 다르면 257을
// 곱하거나 가장 가까운 값으로 나눈다(UE FImageCore::CopyImage). 색 공간은 보지 않는다.
//
// 스레드: TerrainFileFormat과 같다. TSample은 uint16과 uint8이다.
template <class TSample>
class TerrainPngFormat final : public TerrainSampleFormat<TSample> {
public:
    Text Description() const noexcept override;
    Span<const StringView> Extensions() const noexcept override;
    TerrainFileReport ReadSizes(platform::FileSystem& files, StringView path,
                                Array<TerrainFileSize>& sizes) const noexcept override;
    TerrainFileReport Read(platform::FileSystem& files, StringView path,
                           const TerrainFileSize& size,
                           Array<TSample>& values) const noexcept override;
    bool CanWrite() const noexcept override {
        return true;
    }

    TerrainFileReport Encode(StringView path, const TerrainFileSize& size,
                             Span<const TSample> values,
                             Array<TerrainEncodedFile>& encoded) const noexcept override;
};

} // namespace rocks
