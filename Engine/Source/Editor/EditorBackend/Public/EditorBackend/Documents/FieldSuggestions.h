#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 글 필드에 제안할 값의 목록이다. 필드의 후보 함수(EditorMetadata Options)와 달리 적는 값을
// 제한하지 않는다. 칸은 글 칸 그대로이고 옆에 목록을 여는 단추가 붙는다(UE 머티리얼 파라미터의
// Group 칸). 문서가 준다(EditDocument::Suggestions).
//
// 사용 예(문서에 이미 있는 묶음 이름):
//   class GroupNames final : public FieldSuggestions {
//       bool Offers(const Guid& field) const noexcept override { return field == groupField_; }
//       Result<void> List(const Guid& field, Array<String>& out) const noexcept override { ... }
//   };
class FieldSuggestions {
public:
    // field(필드의 안정 ID — FieldSchema::id)에 제안할 값이 있을 수 있는지다. 칸을 지을 때마다
    // 부른다.
    virtual bool Offers(const Guid& field) const noexcept = 0;

    // field에 제안할 값을 보일 순서로 out에 담는다(out은 비어 있다). 목록을 열 때마다 부른다. 오류:
    // 할당·문서 읽기 실패.
    virtual Result<void> List(const Guid& field, Array<String>& out) const noexcept = 0;

protected:
    ~FieldSuggestions() = default;
};

} // namespace rocks::editor
