#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct FieldSchema;
struct FieldValue;
struct TypeSchema;

} // namespace rocks

namespace rocks::editor {

class SettingsSectionEditing;

// schema에서 도구 이름이 name인 필드다(없으면 null).
const FieldSchema* FindToolField(const TypeSchema& schema, StringView name) noexcept;

// 설정 struct의 필드 하나를 설정 화면과 같은 길로 쓴다. schema는 editing이 연 struct의 것이고,
// title은 실행 취소 기록의 이름이다. 값의 범위는 부르는 쪽이 맞춘다.
//
// 오류: 층에 쓸 수 없음 PermissionDenied, 그런 필드가 없음 NotFound, 편집 명령의 오류.
//
// 사용 예:
//   FieldValue value(allocator);
//   value.kind = ValueKind::Bool;
//   value.boolean = true;
//   auto written = WriteSettingField(*editing, GeneratedType<SkeletonViewSettings>::Schema(),
//                                    "showBoneIndex", value, "Show Bone Index");
Result<void> WriteSettingField(SettingsSectionEditing& editing, const TypeSchema& schema,
                               StringView name, const FieldValue& value, StringView title) noexcept;

} // namespace rocks::editor
