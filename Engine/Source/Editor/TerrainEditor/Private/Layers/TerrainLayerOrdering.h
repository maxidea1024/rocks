#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/World/TerrainTargetLayerOrdering.h>

namespace rocks {

struct TerrainLayerEntry;

// Target Layers 목록의 차례와 거르기의 규칙이다(Docs/Design/Terrain 8.10.5절 — UE
// ULandscapeEditorObject::UpdateTargetLayerDisplayOrder와 ShouldShowLayer). World도 에셋도 모른다.
//
// 사용 예:
//   Array<usize> order(allocator);
//   if (TerrainLayerOrdering::Sort(entries, ordering, order)) {
//       entries[order[0]]; // 맨 위에 보일 layer
//   }
class TerrainLayerOrdering final {
public:
    // entries(목록에 더한 차례)를 보일 차례의 index를 out에 담는다(앞 내용은 지운다). 걸러진
    // 것도 든다. 오류: 할당 실패.
    static Result<void> Sort(Span<const TerrainLayerEntry> entries,
                             const TerrainTargetLayerOrdering& ordering,
                             Array<usize>& out) noexcept;

    // text를 빈칸으로 나눈 낱말이 모두 name에 들어 있는지다. ASCII 대소문자는 가리지 않는다. 빈
    // text는 모두 맞는다.
    static bool Matches(StringView name, StringView text) noexcept;

    // shown에서 layer를 target의 자리로 옮긴 차례를 out에 담는다(앞 내용은 지운다). 아래로 옮기면
    // target의 뒤, 위로 옮기면 target의 앞이다(UE). 오류: 둘 가운데 하나가 shown에 없으면
    // NotFound, 할당 실패.
    static Result<void> Move(Span<const Name> shown, Name layer, Name target,
                             Array<Name>& out) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
