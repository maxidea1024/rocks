#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Ignis/BakeExtractResult.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>

namespace rocks {

// worker의 진단을 추출 결과의 진단에 합친다(Docs/Design/Ignis 14.10.12절). 할당 번호를 그 할당을
// 만든 객체로 바꾸고, 전체를 (code, objectKey, detail) 순으로 다시 놓는다.
//
// 실패: InvalidArgument(할당 번호가 장면 밖), OutOfMemory. 실패하면 result.diagnostics의 앞부분은
// 그대로다.
ROCKS_IGNIS_API Result<void>
MergeBakeRunDiagnostics(Span<const ignis::BakeRunDiagnostic> diagnostics,
                        BakeExtractResult& result) noexcept;

} // namespace rocks
