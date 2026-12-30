#pragma once

#include <AssetRuntime/BulkRetention.h>
#include <Object/AssetId.h>

namespace rocks {

// 저장이 새 파일에 넣지 않을 bulk를 실행 취소가 되찾을 수 있는지 묻는 통로다(Docs/Design/
// AssetSystem 23.4절). 기록부를 쥔 편집 기반(AssetEditing)이 건다. 집합의 저장이 직접 물으므로
// 편집 기반을 거치지 않는 저장도 같은 규칙을 따른다. 걸지 않으면(도구·커맨드릿) 남기지 않는다.
// 소유 스레드에서 불린다.
//
// 수명: EditorPackageSet::SetUndoRetention으로 건 동안 살아야 한다. 떼는 쪽이 null을 건다.
//
// 사용 예:
//   class Editing final : public EditorPackageUndoRetention { ... };
//   set.SetUndoRetention(&editing);
class EditorPackageUndoRetention {
public:
    // package를 건드린 실행 취소 기록(되돌린 것 포함)의 id 범위다. 없으면 빈 값이다. 콜백 안에서
    // 집합과 기록부를 바꾸면 안 된다.
    virtual BulkRetention RetentionOf(AssetId package) const noexcept = 0;

protected:
    ~EditorPackageUndoRetention() = default;
};

} // namespace rocks
