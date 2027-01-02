#pragma once

#include <Core/Containers/Span.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Object/EditObjects.h>

namespace rocks {

class PrefabWorld;

} // namespace rocks

namespace rocks::editor::detail {

// 레벨이 저장하지 못하는 놓은 prefab 인스턴스의 값 편집을 가린다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "막기(E8)"). 아무것도 바꾸지 않는다. 대상은 놓은 인스턴스의
// 객체여야 한다.
//
// 소유 스레드 전용이다.
class PlacedPrefabRules {
public:
    explicit PlacedPrefabRules(PrefabWorld& prefabs) noexcept : prefabs_(prefabs) {
    }

    // object에서 query 자리를 고치지 못하는 까닭이다. None이면 고쳐도 된다.
    CommandIssue FieldIssue(ObjectHandle object, const EditQuery& query) const noexcept;

    // target을 object에 담으면 저장하지 못하는지다(object의 인스턴스 밖의 객체). null은 거짓이다.
    bool IsOutside(ObjectHandle object, ObjectHandle target) const noexcept;

    // items가 쓰는 필드가 객체 참조를 담을 수 있는지다.
    bool MayHoldReference(ObjectHandle object, Span<const EditItem> items) const noexcept;

    // items가 쓴 필드가 지금 인스턴스 밖의 객체를 가리키는지다.
    bool HoldsOutsideReference(ObjectHandle object, Span<const EditItem> items) const noexcept;

    // object의 저장하는 필드 가운데 하나라도 인스턴스 밖의 객체를 가리키는지다.
    bool HoldsOutsideReference(ObjectHandle object) const noexcept;

private:
    // skipped(필드 id)를 뺀 저장하는 필드에서 밖의 참조를 찾는다. 오류: 읽기와 할당의 오류.
    Result<bool> FindOutside(ObjectHandle object, Span<const Guid> skipped) const noexcept;

    // object가 부착 부모 없는 루트 컴포넌트인지다. 그 자리는 배치의 Transform이 정한다.
    bool IsTopRoot(ObjectHandle object) const noexcept;

    PrefabWorld& prefabs_;
};

} // namespace rocks::editor::detail
