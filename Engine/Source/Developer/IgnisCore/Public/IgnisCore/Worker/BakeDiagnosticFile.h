#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Worker/BakeRunDiagnostic.h>

// worker의 진단 파일(diagnostics.json)이다(Docs/Design/Ignis 14.10.12절). worker가 성공이든
// 실패든 끝날 때 쓰고, 부모가 읽어 추출 진단과 합친다.
//
//   {"format":1,"diagnostics":[{"code":20,"severity":0,"allocation":3,"detail":5,"values":[4096,0]}]}
//
// allocation은 할당을 가리키는 진단에만 있다.
namespace rocks::ignis {

inline constexpr uint64 BakeDiagnosticFileFormat = 1;

// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<String>
WriteBakeDiagnosticFile(Span<const BakeRunDiagnostic> diagnostics, Allocator& allocator) noexcept;

// 실패: Unsupported(형식 판이 다름), CorruptData(JSON 문법, 빠진 항목, 모르는 코드·심각도),
// OutOfMemory.
ROCKS_IGNISCORE_API Result<Array<BakeRunDiagnostic>>
ReadBakeDiagnosticFile(StringView text, Allocator& allocator) noexcept;

} // namespace rocks::ignis
