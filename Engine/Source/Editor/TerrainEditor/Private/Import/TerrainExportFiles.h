#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleFormatRef.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

class TerrainFileFormatRegistry;

// 쓸 파일 하나다. 쓰기 시작할 때 format은 쓸 수 있는 것이어야 한다(CheckTerrainExport).
template <class TSample>
struct TerrainSampleExport {
    String path{TerrainAllocator()};
    TerrainSampleFormatRef<TSample> format;
    TerrainSampleImage<TSample> image;
};

// 한 번에 내보내는 파일들이다(Docs/Design/Terrain 8.10.6절 TN8e2). 높이, weight의 차례로 쓴다.
// 지형 전체는 StartTerrainExport가 image를 한 장씩 채워 쓰므로 여기서는 비워 둔다.
//
// 사용 예:
//   TerrainExportFiles files;
//   auto added = files.AddHeights("D:/Maps/Alps", formats);          // Alps.png
//   const auto problem = CheckTerrainExport(files);
//   if (added && problem && problem.Value() == TerrainExportProblem::None) {
//       ... files.heights[0].image를 채우고 TerrainFileWriter::Start로 쓴다 ...
//   }
struct TerrainExportFiles {
    // 높이나 weight 파일 하나를 더한다. image는 비어 있다. 확장자가 없으면 png를 붙인다. 모르는
    // 확장자면 format이 비어 있다. path는 이 객체의 것이 아니어야 한다. 오류: 할당 실패
    // OutOfMemory.
    Result<void> AddHeights(StringView path, const TerrainFileFormatRegistry& formats) noexcept;
    Result<void> AddWeights(StringView path, const TerrainFileFormatRegistry& formats) noexcept;

    usize Count() const noexcept {
        return heights.Size() + weights.Size();
    }

    Array<TerrainSampleExport<uint16>> heights{TerrainAllocator()};
    Array<TerrainSampleExport<uint8>> weights{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
