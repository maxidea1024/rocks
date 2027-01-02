#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Object/EditObjects.h>

namespace rocks::editor::detail {

// 편집 World 문서가 놓은 prefab 인스턴스의 값 편집을 물어보는 곳이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "기본값으로 되돌리기"와 "막기(E8)"). PrefabEditService가 구현한다.
// 문서에 이것이 없으면 놓은 인스턴스의 값은 모두 고칠 수 없다.
//
// 소유 스레드 전용이다.
class PlacedPrefabValues {
public:
    // object의 인스턴스를 고쳐 저장할 수 있는지다. 레벨이 기록으로 추적하지 않는 인스턴스면
    // 거짓이다.
    virtual bool CanEdit(ObjectHandle object) const noexcept = 0;

    // 놓은 인스턴스의 객체 object에서 query 자리를 고치지 못하는 까닭이다. None이면 고쳐도 된다.
    virtual CommandIssue FieldIssue(ObjectHandle object, const EditQuery& query) const noexcept = 0;

    // object가 value를 담지 못하는 까닭이다(인스턴스 밖을 가리키는 참조). 쓰기 전에 묻는다.
    virtual CommandIssue ValueIssue(ObjectHandle object,
                                    const FieldValue& value) const noexcept = 0;

    // items가 인스턴스 밖의 참조를 담을 수 있는 필드를 쓰는지다.
    virtual bool ChecksResult(ObjectHandle object, Span<const EditItem> items) const noexcept = 0;

    // items를 쓴 뒤의 object가 인스턴스 밖을 가리키지 않는지다.
    virtual bool AcceptsResult(ObjectHandle object, Span<const EditItem> items) const noexcept = 0;

    // object가 인스턴스의 원형 노드면 paths마다 원형과 다른지를 differs에 쓰고 참이다. 아니면
    // 거짓이고 differs는 그대로다. 오류: 원형이나 값을 읽는 오류, 할당 실패.
    virtual Result<bool> FindDifferences(ObjectHandle object, Span<const PropertyPath> paths,
                                         Span<bool> differs) noexcept = 0;

    // object가 인스턴스의 원형 노드인지다. 기본값이 원형의 값이라는 뜻이다.
    virtual bool HasPrefabDefaults(ObjectHandle object) const noexcept = 0;

    // objects(모두 원형 노드)의 path를 원형 값으로 되돌리고 명시 표지를 뺀다. 값이 같아 쓰지
    // 않아도 표지는 뺀다. 열린 Transaction에 함께 기록한다. 오류: 되돌릴 수 없는 자리나 값을 읽는
    // 오류(아무것도 쓰지 않는다), EditObjects의 오류.
    virtual Result<EditOutcome> Revert(Span<const ObjectHandle> objects, PropertyPath path,
                                       EditOrigin origin) noexcept = 0;

protected:
    ~PlacedPrefabValues() = default;
};

} // namespace rocks::editor::detail
