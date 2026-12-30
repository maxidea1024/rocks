#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::nodegraph {

struct Graph;
struct GraphDocument;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 그래프에서 결과가 달라질 수 있는 노드를 고른다. 자리나 접기처럼 결과와 무관한 편집은 변경이
// 아니다. 규칙은 UE 머티리얼 에디터의 All Node Previews를 껐을 때와 같다: 속성이나 핀 값을 바꾸면
// 그 노드와 뒤로 이어진 노드가, 연결을 바꾸면 그 입력을 가진 노드만 바뀐다.
//
// 사용 예:
//   Array<Guid> stale(allocator);
//   auto changed = changes.Note(material.graph, stale);
//   if (changed && changed.Value()) { ... stale의 노드를 다시 그린다 ... }
class MaterialNodeChanges final {
public:
    explicit MaterialNodeChanges(Allocator& allocator) noexcept : seen_(allocator) {
    }

    // document를 지난번과 견주고 기억한다. 달라졌으면 참이고 바뀐 노드를 stale 끝에 더한다(같은
    // 노드가 두 번 들지 않는다). 지운 노드는 들지 않는다. 처음 부르면 모든 노드다. 오류: 할당
    // 실패(기억한 것을 비운다).
    Result<bool> Note(const nodegraph::GraphDocument& document, Array<Guid>& stale) noexcept;

private:
    struct Mark {
        // 종류, 속성, 핀 값, 켜짐이다.
        ContentHash content{};
        // 들어오는 연결이다(순서와 무관하다).
        uint64 links = 0;
    };
    using Marks = HashMap<Guid, Mark>;

    Result<bool> Compare(const nodegraph::GraphDocument& document, const Marks& next,
                         Array<Guid>& stale) const noexcept;

    Marks seen_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
