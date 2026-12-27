#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorSliderRange.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

struct MaterialInstanceRow;

inline constexpr usize MaterialInstanceChannelCount = 4;

// 파라미터 줄을 보이는 데 쓰는 글과 범위다(Docs/Design/MaterialEditor 15.5절). 파라미터 노드가
// 정한다. 노드에 없는 것은 비어 있다.
struct MaterialInstanceRowLabel {
    explicit MaterialInstanceRowLabel(Allocator& allocator) noexcept
        : name(allocator), description(allocator), calls(allocator),
          channels{String(allocator), String(allocator), String(allocator), String(allocator)} {
    }

    // 파라미터의 이름이다. 한 묶음에 같은 이름이 또 있으면 뒤에 부른 함수나 번호가 붙는다(MED104).
    String name;
    // 노드의 설명이다(말풍선에 쓴 글).
    String description;
    // 파라미터가 든 함수까지의 호출이다("Weather > Wetness").
    String calls;
    // R, G, B, A의 이름이다.
    String channels[MaterialInstanceChannelCount];
    Optional<InspectorSliderRange> slider;
};

// rows의 줄마다 이름표를 out에 만든다(먼저 비운다). 파라미터가 아닌 줄의 이름표는 비어 있다. 닫힌
// 함수 에셋은 연다. 노드를 읽지 못하면 그 줄의 글만 빠진다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MaterialInstanceRowLabel> labels(allocator);
//   if (auto made = DescribeMaterialInstanceRows(packages, catalog, editing.Rows(), labels);
//       !made) { return made; }
//
// 스레드: 에셋 Registry의 소유 스레드 전용이다.
Result<void> DescribeMaterialInstanceRows(EditorPackageSet& packages,
                                          const material::MaterialNodeCatalog& catalog,
                                          Span<const MaterialInstanceRow> rows,
                                          Array<MaterialInstanceRowLabel>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
