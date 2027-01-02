#pragma once

#include <Core/Result.h>

// 읽은 override에서 명시 override 표지를 되살린다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절
// "명시 표지(E9)").
namespace rocks {

class PrefabExplicitOverrides;
struct PrefabInstanceRecord;
class PrefabWorld;

// 추적 인스턴스 record에 저장돼 있던 값과 key override를 marks에 더한다. 수집은 원형과 다른 값만
// 적으므로, 이것 없이 저장하면 원형과 같은 값으로 고정해 둔 override가 사라진다. 이미 있는 표지는
// 그대로 둔다.
//
// 더하지 않는 것:
//   - spawn이 적용하지 못한 항목(record.unapplied). 수집이 옛 주소 그대로 옮긴다
//   - 인스턴스에 더한 노드의 값. 수집이 그 노드를 통째로 적는다
//   - 지금 없는 노드와, 지금 클래스에 없는 필드
//   - key 단위 필드를 통째로 바꾼 값. 표지는 key마다 둔다
//
// 주소는 지금 원형의 정규 주소로 적는다(옛 주소의 별칭을 따른다). record의 override는 편집해도
// 저장해도 바뀌지 않으므로 늦게 불러도 결과가 같다.
//
// 사용 예:
//   PrefabExplicitOverrides marks(allocator);
//   if (auto seeded = SeedPrefabExplicitOverrides(prefabs, *record, marks); !seeded) { ... }
//   input.explicitOverrides = &marks;
//
// World 소유 스레드에서 부른다. World는 바꾸지 않는다.
//
// 오류: 타입 lease를 얻는 오류(Busy 등), 손상된 key InvalidArgument, 할당 실패. 그때까지 더한
// 표지는 남는다.
ROCKS_PREFABEDITOR_API Result<void>
SeedPrefabExplicitOverrides(PrefabWorld& prefabs, const PrefabInstanceRecord& record,
                            PrefabExplicitOverrides& marks) noexcept;

} // namespace rocks
