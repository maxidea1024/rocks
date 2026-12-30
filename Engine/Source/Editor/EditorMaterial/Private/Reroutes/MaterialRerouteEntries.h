#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialReroute.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 이름 있는 재경유의 사용 노드를 만드는 항목들이다(Docs/Design/MaterialEditor 13.6절 MED81 — UE
// UMaterialGraphSchema::GetNamedRerouteActionsForGraph). Named Reroutes 탭과 노드 메뉴가 함께 쓴다.
// 항목의 hostItem은 선언 노드의 id이고, 새 노드에는 FillNewRerouteUsage가 넣는다.
//
// 사용 예:
//   MaterialRerouteEntries reroutes(allocator);
//   if (auto read = reroutes.Collect(view); !read) { return read; }
//   if (auto added = reroutes.AppendTo("Named Reroutes", entries); !added) { return added; }
//
// 수명: 항목의 글은 이 객체의 것이다. 다음 Collect까지 산다(옮겨도 그대로다). 소유 스레드 전용이다.
class MaterialRerouteEntries final {
public:
    explicit MaterialRerouteEntries(Allocator& allocator) noexcept;

    MaterialRerouteEntries(MaterialRerouteEntries&&) noexcept = default;
    MaterialRerouteEntries& operator=(MaterialRerouteEntries&&) noexcept = default;

    // 문서의 선언을 모은다. 오류: 할당 실패(목록이 빈다).
    Result<void> Collect(const nodegraph::GraphReadView& view) noexcept;

    // 선언마다 항목 하나를 entries 끝에 더한다. category는 entries보다 오래 산다. 오류: 할당 실패.
    Result<void> AppendTo(StringView category,
                          Array<nodegraph::GraphActionEntry>& entries) const noexcept;

    Span<const material::MaterialRerouteDeclaration> Declarations() const noexcept {
        return declarations_.View();
    }

    // node의 선언이다(없으면 null).
    const material::MaterialRerouteDeclaration* Find(Guid node) const noexcept;

    // 보이는 것(순서, 자리, 이름, 색)이 같은지다.
    bool IsSame(const MaterialRerouteEntries& other) const noexcept;

private:
    Allocator* allocator_;
    Array<material::MaterialRerouteDeclaration> declarations_;
    // 선언마다의 툴팁이다(같은 순서).
    Array<String> toolTips_;
    Name usageType_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
