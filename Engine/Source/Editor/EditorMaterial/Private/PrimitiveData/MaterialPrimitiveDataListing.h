#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialCalledFunctions.h"
#include "MaterialPrimitiveDataSlot.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 머티리얼과 머티리얼이 부르는 함수에서 custom primitive data를 읽는 파라미터의 칸을 모은다
// (Docs/Design/MaterialEditor 13.6절 MED83·MED84 — UE SMaterialCustomPrimitiveDataPanel::Refresh).
//
// 수명: 재료는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   Array<MaterialPrimitiveDataSlot> slots(allocator);
//   if (auto listed = listing.Collect(read.Value().View(), slots); !listed) { return listed; }
//   ... 프레임마다 if (listing.HasChanges()) { 다시 모은다 }
class MaterialPrimitiveDataListing final {
public:
    MaterialPrimitiveDataListing(Allocator& allocator, const MaterialGraphSources& sources) noexcept
        : allocator_(allocator), sources_(sources), called_(allocator, sources) {
    }

    MaterialPrimitiveDataListing(const MaterialPrimitiveDataListing&) = delete;
    MaterialPrimitiveDataListing& operator=(const MaterialPrimitiveDataListing&) = delete;

    // view의 머티리얼에서 모아 out에 담는다(먼저 비운다). 번호, 이름 순이다. 번호와 이름이 모두
    // 같은 칸은 한 줄이다. 읽지 못하는 노드와 함수는 건너뛴다(함수는 Warning 한 번). 오류: 할당
    // 실패.
    Result<void> Collect(const nodegraph::GraphReadView& view,
                         Array<MaterialPrimitiveDataSlot>& out) noexcept;

    // 마지막 Collect 뒤에 읽은 함수나 에셋 색인이 바뀌었는지다.
    bool HasChanges() const noexcept {
        return called_.HasChanges();
    }

    // 모으지 못했을 때 지금의 에셋 색인까지 본 것으로 한다. 그 뒤에 바뀐 것만 HasChanges가 알린다.
    void NoteFailed() noexcept {
        called_.NoteFailed();
    }

private:
    Allocator& allocator_;
    MaterialGraphSources sources_;
    MaterialCalledFunctions called_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
