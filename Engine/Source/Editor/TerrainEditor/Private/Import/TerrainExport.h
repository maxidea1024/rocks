#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Result.h>

namespace rocks {

class TerrainFileWriter;
class TerrainToolTarget;
struct TerrainExportRequest;

// target 지형의 높이와 weight를 request의 파일들로 쓰기 시작한다(Docs/Design/Terrain 8.9.8절,
// 9.8.6절). Import/Export 도구와 terrain-export 명령이 함께 쓴다. 결과는 지형 전체의 정점 수다.
//
// 값은 부르는 동안 모두 읽는다. 돌아온 뒤에 지형을 고쳐도 파일들은 지금의 값이다. 그림은 한 장씩
// 만들어 writer에 넘기고, 많이 쌓이면 여기서 기다린다. 병합한 값은 남은 병합을 끝내고 읽는다.
//
// 사용 예:
//   auto started = StartTerrainExport(target, request, writer);
//   if (started) { ... writer.Update()가 참일 때까지 프레임을 돌린다 ... }
//
// 오류(쓰는 것도 결과도 없다):
// - 쓰는 중이면 Busy, 끝내지 못한 병합이 있으면 NotReady
// - 파일이 없거나 layers의 수가 다르면 InvalidArgument
// - 파일 하나의 한 변이 TerrainFileSize의 상한보다 길면 CapacityExceeded(Error 로그)
// - TerrainImageReader::Open의 오류, 할당 실패 OutOfMemory. 쓰기 시작한 뒤에 할당하지 못하면 앞의
//   파일은 이미 썼을 수 있다.
//
// 나눠 쓰는 폴더에 앞서 더 크게 나눈 타일이 남아 있으면 writer의 결과가 Warning이다. 지우지는
// 않는다.
Result<IntVec2> StartTerrainExport(TerrainToolTarget& target, const TerrainExportRequest& request,
                                   TerrainFileWriter& writer) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
