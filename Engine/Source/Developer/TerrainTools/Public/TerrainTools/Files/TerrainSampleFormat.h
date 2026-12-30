#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/Files/TerrainEncodedFile.h>
#include <TerrainTools/Files/TerrainFileFormat.h>
#include <TerrainTools/Files/TerrainFileMessages.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 정점마다 TSample 하나를 담는 파일 형식 하나다(Docs/Design/Terrain 7.9.5절, 8.10.6절 — UE
// ILandscapeFileFormat). TerrainFileFormatRegistry에 등록한다. 아래의 두 이름으로 쓴다.
//
// 사용 예:
//   class TiffHeightFormat final : public TerrainHeightFileFormat { ... };
//   registry.AddHeight(Move(tiff), lease);
//
// 스레드: 작업 스레드에서도 부르므로 상태를 갖지 않는다.
template <class TSample>
class TerrainSampleFormat : public TerrainFileFormat {
public:
    // size로 읽은 값을 values에 담는다(파일의 첫 행부터, 행 우선). size는 ReadSizes가 준 것이다.
    // Error면 values는 비어 있다.
    virtual TerrainFileReport Read(platform::FileSystem& files, StringView path,
                                   const TerrainFileSize& size,
                                   Array<TSample>& values) const noexcept = 0;

    // size 크기의 값(행 우선)을 path에 둘 파일의 byte로 만든다. encoded를 먼저 비운다. 파일은
    // 만지지 않는다. 함께 두는 파일(RAW의 .json)이 있으면 path가 앞이다. size와 values의 수는
    // 맞아야 한다(계약). 쓸 수 없는 형식은 Unsupported Error다(기본). Error면 encoded는 비어 있다.
    virtual TerrainFileReport Encode(StringView path, const TerrainFileSize& size,
                                     Span<const TSample> values,
                                     Array<TerrainEncodedFile>& encoded) const noexcept {
        (void)size;
        (void)values;
        encoded.Clear();
        return TerrainFileMessages::NotWritable(path);
    }
};

// 높이다. 32768이 높이 0이다(UE ILandscapeHeightmapFileFormat).
using TerrainHeightFileFormat = TerrainSampleFormat<uint16>;
// 칠 layer 하나의 weight나 구멍이다. 255가 모두 칠한 것이다(UE ILandscapeWeightmapFileFormat).
using TerrainWeightFileFormat = TerrainSampleFormat<uint8>;

} // namespace rocks
