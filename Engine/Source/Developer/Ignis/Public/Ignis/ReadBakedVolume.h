#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Ignis/BakedVolumeParts.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>

namespace rocks {

struct BakeExtractResult;

namespace ignis {

struct BakeResultFile;

} // namespace ignis

// worker가 쓴 볼륨 라이트맵을 읽어 저장할 Level마다 나눈다(Docs/Design/Ignis 14.18.8절).
// BakePublishDesc::volume에 넘긴다. 파일을 읽으므로 게임 스레드에서 부르지 않는다. 볼륨이 없는
// 결과면 out은 빈다.
//
// - outDirectory: RunBakeWorker의 결과 폴더다.
// - diagnostics: 파일이 없거나 결과와 맞지 않으면 IGN018을 더한다.
//
// 예:
//   BakedVolumeParts volume;
//   if (!ReadBakedVolume(extracted, result, outDirectory, volume, diagnostics)) { return; }
//
// 실패: CorruptData(파일이 없거나 결과와 맞지 않음), OutOfMemory. 실패하면 out은 빈다.
ROCKS_IGNIS_API Result<void> ReadBakedVolume(const BakeExtractResult& extracted,
                                             const ignis::BakeResultFile& result,
                                             StringView outDirectory, BakedVolumeParts& out,
                                             Array<ignis::BakeRunDiagnostic>& diagnostics) noexcept;

} // namespace rocks
