#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// NameTextTable에 든 글의 번호다. 같은 글은 같은 번호다.
using NameTextId = uint32;

// 찾는 이름의 글을 한 번씩만 갖는 테이블이다(Docs/Design/MeshEditor 17.12절 MX9h2 4). 에셋 색인의
// 태그는 프로젝트의 모든 이름이라, 지울 수 없는 세션의 NamePool에 넣지 않고 여기에 둔다. 테이블은
// 늘기만 하므로 번호는 테이블이 사는 동안 유효하다. 스레드 하나가 쓴다.
//
// 사용 예:
//   NameTextTable texts(allocator);
//   auto smile = texts.Add("Smile");
//   StringView text = texts.At(smile.Value());
class NameTextTable final {
public:
    explicit NameTextTable(Allocator& allocator) noexcept
        : allocator_(allocator), texts_(allocator), ids_(allocator) {
    }

    NameTextTable(const NameTextTable&) = delete;
    NameTextTable& operator=(const NameTextTable&) = delete;

    // text의 번호다. 없으면 더한다. 대소문자가 다르면 다른 글이다. 오류: 할당 실패.
    Result<NameTextId> Add(StringView text) noexcept;

    // id의 글이다. 다음 Add까지 빌린다.
    StringView At(NameTextId id) const noexcept {
        return texts_[id].View();
    }

    usize Count() const noexcept {
        return texts_.Size();
    }

private:
    Allocator& allocator_;
    Array<String> texts_;
    HashMap<String, NameTextId> ids_;
};

} // namespace rocks::editor
