#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// 열린 패키지를 닫기 전에 묻고 닫은 뒤 알리는 통로다(Docs/Design/AssetSystem/07-AssetIndex.ko.md
// 7.1절 23 요청 4, Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.5절). 에디터 편집 기반
// (AssetEditing)이 걸어 서비스·명령이 집합을 직접 닫아도 편집 기록부와 문서가 정리되게 한다. 공개
// Close·CloseOpened만 묻는다 — 한 호출 안에서 연 패키지를 그 호출이 되돌려 닫는 경로(열기 실패,
// FixDuplicateId, CloseTemporary, DiscardOpened)는 묻지 않는다(호출 전에 없던 패키지다). 소유
// 스레드에서 불린다.
//
// 수명: EditorPackageSet::SetCloseGuard로 건 동안 살아야 한다. 떼는 쪽이 SetCloseGuard(nullptr)를
// 부른다.
//
// 사용 예:
//   class Editing final : public EditorPackageCloseGuard { ... };
//   set.SetCloseGuard(&editing);
class EditorPackageCloseGuard {
public:
    // ids(id 순)를 닫아도 되는지다. 실패하면 집합이 아무것도 닫지 않고 그 오류를 돌려준다(예: 편집
    // 중 Busy). 콜백 안에서 집합을 바꾸면 안 된다.
    virtual Result<void> CheckClose(Span<const AssetId> ids) noexcept = 0;
    // ids를 닫았다(Discard 뒤 — 그 패키지 객체 handle은 더 쓰지 않는다). 실패하지 않는다. 닫기가
    // 중간에 실패했으면 실제로 닫은 것만 준다.
    virtual void OnClosed(Span<const AssetId> ids) noexcept = 0;
    // 전부터 열려 있던 id 패키지의 값을 임포트가 편집 기록 없이
    // 바꿨다(AssetImportContext::EditAsset과 전파 — 실패해 저장하지 않은 것도 부른다). 패키지는
    // 열린 채다. 앞선 기록을 되돌리면 새 값을 옛 값으로 덮으므로, 편집 기반은 그 기록을 버리고
    // 내용이 바뀌었다고 창과 레벨에 알린다.
    // 콜백 안에서 집합을 바꾸면 안 된다. 실패하지 않는다. 기본은 아무것도 하지 않는다.
    virtual void OnContentReplaced(AssetId id) noexcept {
        (void)id;
    }

protected:
    ~EditorPackageCloseGuard() = default;
};

} // namespace rocks
