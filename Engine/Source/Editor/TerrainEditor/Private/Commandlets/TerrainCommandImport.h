#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainSampleReading.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/World/TerrainWeightImport.h>

namespace rocks {

class TerrainCommandReport;
class TerrainCommandTarget;
class TerrainFileFormatRegistry;
struct TerrainImportOptions;

// terrain-import가 가져올 파일들이다(Docs/Design/Terrain 8.9.8절 명령줄, 8.10.6절 TN8e4). 함수는
// 모두 종료 코드를 돌려주고, 성공이 아니면 까닭을 이미 썼다. 오류는 출력 실패와 할당 실패다.
//
// 사용 예:
//   TerrainCommandImport files;
//   auto done = files.Open(report, options, formats);            // 레벨을 열기 전
//   ... 레벨과 지형을 고른 뒤 ...
//   done = files.ChooseLayers(report, options, target);
//   done = files.Read(report, terrainSize);
//   ApplyTerrainImport(target.Tool(), files.Heights(), files.Weights(), placement);
class TerrainCommandImport final {
public:
    // 높이와 weight 파일을 모두 연다. 하나라도 열지 못하면 실패다.
    Result<int32> Open(const TerrainCommandReport& report, const TerrainImportOptions& options,
                       const TerrainFileFormatRegistry& formats) noexcept;
    // weight 파일마다의 칠 layer를 target에서 찾는다.
    Result<int32> ChooseLayers(const TerrainCommandReport& report,
                               const TerrainImportOptions& options,
                               const TerrainCommandTarget& target) noexcept;
    // 값을 읽는다. 크기는 높이의 것이고, 높이가 없으면 처음 weight의 것이다. 그 파일에 후보가
    // 여럿이면 terrain과 같은 것으로 읽는다. 크기가 다른 파일이 있으면 실패다. 읽으며 남은 주의는
    // 알린다.
    Result<int32> Read(const TerrainCommandReport& report, const TerrainFileSize& terrain) noexcept;

    // Read가 성공한 뒤의 값이다.
    const TerrainFileSize& Size() const noexcept {
        return size_;
    }
    // 높이 파일이 없으면 null이다.
    const TerrainHeightImage* Heights() const noexcept {
        return usesHeights_ ? &heights_.image : nullptr;
    }
    // 준 차례다. 그림은 이 객체의 것이다.
    Span<const TerrainWeightImport> Weights() const noexcept {
        return imports_.View();
    }

private:
    TerrainHeightReading heights_;
    bool usesHeights_ = false;
    Array<TerrainWeightReading> weights_{TerrainAllocator()};
    Array<TerrainWeightImport> imports_{TerrainAllocator()};
    TerrainFileSize size_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
