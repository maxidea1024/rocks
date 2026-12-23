#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Backend/BakeDepthMapUnitData.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>

namespace rocks {

struct BakeExtractResult;

namespace ignis {

struct BakeResultFile;

} // namespace ignis

// worker가 쓴 정적 그림자 깊이 맵을 모두 읽어 out에 광원 번호 순서로 담는다(Docs/Design/Ignis
// 14.16.1절). BakePublishDesc::depthMaps에 넘긴다. 파일을 읽으므로 게임 스레드에서 부르지 않는다.
//
// - outDirectory: RunBakeWorker의 결과 폴더다.
// - diagnostics: 읽지 못한 파일이 있으면 IGN018을 더한다.
//
// 예:
//   Array<ignis::BakeDepthMapUnitData> depthMaps(allocator);
//   if (!ReadBakedDepthMaps(extracted, outDirectory, depthMaps, diagnostics)) { return; }
//
// 실패: CorruptData(파일이 없거나 장면과 맞지 않음), OutOfMemory. 실패하면 out은 빈다.
ROCKS_IGNIS_API Result<void>
ReadBakedDepthMaps(const BakeExtractResult& extracted, const ignis::BakeResultFile& result,
                   StringView outDirectory, Array<ignis::BakeDepthMapUnitData>& out,
                   Array<ignis::BakeRunDiagnostic>& diagnostics) noexcept;

} // namespace rocks
