#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialCook/MaterialParameterDefaultGroup.h>

namespace rocks::editor {

struct MaterialInstanceRow;

// 파라미터 묶음 하나다(Docs/Design/MaterialEditor 15.5절). 묶음 이름의 '|'가 묶음 안 묶음을 가른다.
struct MaterialInstanceGroup {
    explicit MaterialInstanceGroup(Allocator& allocator) noexcept
        : tag(allocator), name(allocator), rows(allocator) {
    }

    // 레이어 자리 하나의 바깥 묶음이면 그 자리의 종류다. 이름은 비었다.
    Optional<material::ParameterScopeKind> slot;

    // 바깥부터의 이름을 이은 것이다. 접힘을 기억하는 이름이라 화면에 보이지 않는다.
    String tag;
    // 보일 이름이다. 이름 없는 묶음이면 비어 있고 defaultGroup이 묶음을 정한다.
    String name;
    MaterialParameterDefaultGroup defaultGroup = MaterialParameterDefaultGroup::Scalar;
    // 바깥 묶음의 번호다. 맨 위면 IndexNone이다.
    usize parent = IndexNone;
    // 이 묶음에 바로 든 줄의 번호다(MaterialInstanceEditing::Rows).
    Array<usize> rows;
};

// 값 칸이 있는 파라미터 줄을 묶음으로 나눈다(out을 먼저 비운다). 레이어의 파라미터는 뺀다(UE처럼
// 레이어 탭에만 나온다). 바깥 묶음이 안쪽보다 앞이고, 그 밖에는 처음 나온 순서다. 대소문자만 다른
// 이름은 한 묶음이다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MaterialInstanceGroup> groups(allocator);
//   if (auto built = BuildMaterialInstanceGroups(editing.Rows(), groups); !built) { return built; }
Result<void> BuildMaterialInstanceGroups(Span<const MaterialInstanceRow> rows,
                                         Array<MaterialInstanceGroup>& out) noexcept;

// 레이어 자리 하나(scope)의 줄을 묶음 하나와 그 안의 묶음들로 나눠 out 뒤에 붙이고 바깥 묶음의
// 번호를 준다. 줄이 없으면 IndexNone이고 out은 그대로다. 오류: 할당 실패.
Result<usize> AddMaterialLayerGroups(Span<const MaterialInstanceRow> rows,
                                     const MaterialLayerScope& scope,
                                     Array<MaterialInstanceGroup>& out) noexcept;

// group과 그 안의 묶음에 든 줄을 out 뒤에 붙인다. 오류: 할당 실패.
Result<void> CollectMaterialInstanceGroupRows(Span<const MaterialInstanceGroup> groups, usize group,
                                              Array<usize>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
