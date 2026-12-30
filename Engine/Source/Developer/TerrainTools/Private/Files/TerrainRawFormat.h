#pragma once

#include <TerrainTools/Files/TerrainSampleFormat.h>

namespace rocks {

// 헤더 없는 값이다(Docs/Design/Terrain 7.9.5절, 8.10.6절 — UE FLandscapeHeightmapFileFormat_Raw,
// FLandscapeWeightmapFileFormat_Raw). 높이는 little-endian 16 bit이고 확장자는 .r16과 .raw,
// weight는 8 bit이고 .r8과 .raw다. 같은 이름의 .json에 width, height, bpp가 있으면 그 크기다.
// 없으면 .r16과 .r8은 정사각형일 때만 읽고 .raw는 읽지 못한다. 쓸 때는 .json을 함께 쓴다. 정사각형
// .r16과 .r8이면 옛 .json이 남아 있을 때만 고친다.
//
// 스레드: TerrainFileFormat과 같다. TSample은 uint16과 uint8이다.
template <class TSample>
class TerrainRawFormat final : public TerrainSampleFormat<TSample> {
public:
    Text Description() const noexcept override;
    Span<const StringView> Extensions() const noexcept override;
    Result<void> Companions(StringView path, Array<String>& companions) const noexcept override;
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
