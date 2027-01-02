#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 컴포넌트를 복제할 수 없는 까닭이다.
enum class ComponentDuplicateRefusal : uint8 {
    None,
    // 더하기 목록에 나오지 않는 타입이다(IsAddableComponentType).
    TypeRefuses,
    // 한 Actor에 같은 타입 둘을 둘 수 없다(ComponentTypeRules::unique, 자기를 막는 excluded).
    OnlyOne,
    // 저장하지 않는 컴포넌트다(저장하지 않는 클래스, 게임이 만든 것, 저장하지 않는 Actor의 것).
    Transient,
    // 레벨에 놓은 prefab 인스턴스의 것인데 이벤트 바인딩이 있거나 저장할 수 없는 인스턴스다.
    PrefabInstance
};

// component를 복제할 수 있는지다. DuplicateComponentsRecorded는 하나라도 None이 아니면 아무것도
// 만들지 않으므로, 메뉴를 켜고 끌 때 먼저 부른다. 오류: 이 World의 컴포넌트가 아니면
// World::GetComponentState의 오류, 파괴 대기(주인 Actor 포함)이거나 World Settings의 것이면
// InvalidArgument.
//
// 사용 예:
//   auto refusal = CheckComponentDuplicate(world, component);
//   const bool enabled = refusal && refusal.Value() == ComponentDuplicateRefusal::None;
ROCKS_EDITORBACKEND_API Result<ComponentDuplicateRefusal>
CheckComponentDuplicate(World& world, ObjectHandle component) noexcept;

// 편집 World의 한 Actor에 든 컴포넌트들을 같은 Actor 안에 복제하고 생성 기록 하나로 남긴다
// (Docs/Design/RocksStrata/62-ComponentDuplicate.ko.md — UE DuplicateSubobjects).
//
// 사본은 더한 컴포넌트다. 값, 하위 객체, 이벤트 연결이 같고, 사본끼리의 참조는 사본을 가리키며 밖을
// 가리키는 참조는 그대로다. 보이는 이름은 끝의 숫자를 하나 올린 것이다. 원래 것과 같은 부모에 같은
// socket과 상대 변환으로 붙는다. 부모도 함께 복제했으면 부모의 사본에 붙고, 루트의 사본은 루트에
// 붙는다. 자식은 저절로 복제하지 않는다. 등록하기 전에 사본마다 Component::OnDuplicated를 부른다.
//
// 인자:
// - sources: 한 Actor의 서로 다른 컴포넌트다. 부모와 자식의 차례는 상관없다.
// - copies: sources와 크기가 같다. 같은 자리에 사본의 handle을 받는다. 실패하면 모두 null이다.
//
// 선택은 바꾸지 않는다. Transaction은 부르는 쪽이 연다. 열린 Transaction이 없으면 기록 없이 만들고
// Warning을 남긴다.
//
// 사용 예:
//   TransactionScope scope(history, "Duplicate Component");
//   ObjectHandle copy[1];
//   const ObjectHandle picked[] = {lamp};
//   auto made = DuplicateComponentsRecorded(history, world, picked, copy);
//
// 오류(어느 것이든 만든 것을 남기지 않는다):
// - InvalidArgument: 빈 sources, 크기가 다른 copies, 같은 컴포넌트 둘, 여러 Actor의 것,
//   CheckComponentDuplicate의 InvalidArgument.
// - Unsupported: CheckComponentDuplicate가 None이 아님, 편집 World가 아님, 사본끼리의 Required
//   참조라 undo가 끊을 수 없음(기록할 때만).
// - 그 밖: Tick·hook 안 Busy, 타입 규칙, OnDuplicated와 등록의 오류, 할당 실패.
ROCKS_EDITORBACKEND_API Result<void>
DuplicateComponentsRecorded(TransactionHistory& history, World& world,
                            Span<const ObjectHandle> sources, Span<ObjectHandle> copies) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
