#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::reflection_text {

class AssignmentTarget;
class TextDiagnostics;
struct TextCodecOptions;

} // namespace rocks::reflection_text

namespace rocks {

// 임포트 기록의 옵션(ImportRecord::options)을 옵션 struct 값에 넣는다(Docs/Design/AssetSystem
// 7.1절 18). 재임포트가 앞 설정으로 시작할 때와, 편집기가 앞 설정을 창에 보일 때 쓴다. 기록에 없는
// 필드는 target의 값 그대로다.
//
// target은 AssignmentTarget::Value이고 그 struct가 기록의 struct와 같아야 한다. codec은 참조와
// Name을 푸는 옵션이다(둘 다 없는 struct면 기본값이면 된다).
//
// 사용 예(굽기 설정 창):
//   auto record = ReadImportRecord(allocator, id, info->importRecord.View());
//   PrebakedFontImportOptions options(allocator);
//   const auto target = reflection_text::AssignmentTarget::Value(registry, registry.OwnerAccess(),
//                                                                lease, &options, allocator);
//   reflection_text::TextDiagnostics diagnostics(allocator);
//   auto read = ReadImportRecordOptions(allocator, record.Value().options.View(), target, {},
//                                       diagnostics);
//
// 오류: target이 struct 값이 아님 InvalidArgument, 다른 struct이거나 더 새 버전·형식 위반(Record
// 판정의 오류), 받지 않는 값 InvalidArgument(까닭은 diagnostics), 할당 실패. 실패하면 target은
// 바뀌지 않는다.
ROCKS_ASSETDATABASE_API Result<void>
ReadImportRecordOptions(Allocator& allocator, Span<const uint8> options,
                        const reflection_text::AssignmentTarget& target,
                        const reflection_text::TextCodecOptions& codec,
                        reflection_text::TextDiagnostics& diagnostics) noexcept;

} // namespace rocks
