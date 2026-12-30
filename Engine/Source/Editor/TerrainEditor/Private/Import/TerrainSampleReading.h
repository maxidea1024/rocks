#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainSampleFile.h>
#include <TerrainTools/Files/TerrainSampleFormatRef.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 높이나 weight 파일 하나를 읽은 결과다. 오류면 image의 값이 비어 있고 report에 까닭이 있다. 편집
// 모드는 TerrainHeightReader와 TerrainWeightReader로 작업 스레드에서 읽고, 명령은 바로 읽는다.
//
// 사용 예:
//   TerrainHeightReading reading;                       // path와 flipY를 채운다
//   reading.Open(files, formats.FindHeight(path));
//   if (!reading.report.IsError()) { reading.Read(files, terrainSize); }
template <class TSample>
struct TerrainSampleReading {
    // path를 열어 크기 후보를 알아낸다. 결과는 report에 있다.
    void Open(platform::FileSystem& files, TerrainSampleFormatRef<TSample> format) noexcept;
    // wanted 크기로 읽고, 그런 후보가 없으면 첫 후보로 읽는다. 연 결과가 Error면 부르지 않는다.
    void Read(platform::FileSystem& files, const TerrainFileSize& wanted) noexcept;

    String path{TerrainAllocator()};
    bool flipY = false;
    TerrainFileReport report;
    // 파일의 크기 후보와 바뀌었는지를 답한다.
    TerrainSampleFile<TSample> file;
    // 고른 크기로 읽은 값이다.
    TerrainSampleImage<TSample> image;
};

using TerrainHeightReading = TerrainSampleReading<uint16>;
using TerrainWeightReading = TerrainSampleReading<uint8>;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
