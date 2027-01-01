#pragma once

#include <Core/Containers/Span.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AssetDocument;

// 에셋 문서 수명 통지를 받는다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.4절 —
// 화면이 문서 창을 닫는다). AssetEditing::AddListener로 건다. 소유 스레드에서 불린다.
//
// 수명: RemoveListener까지 살아야 한다.
//
// 사용 예:
//   class Tabs final : public AssetEditingListener {
//       void OnDocumentClosing(AssetDocument& document) noexcept override { CloseTab(document); }
//   };
class AssetEditingListener {
public:
    // document를 닫기 직전이다(문서 닫기·패키지 닫기·집합의 직접 닫기·AssetEditing 소멸 — 문서는
    // 아직 등록돼 있다). 콜백 안의 AssetEditing 문서·패키지 연산은 Busy이고 구독 더하기·소멸은
    // Fatal이다. 구독을 푸는 것은 된다(닫히는 창이 자기 내용을 놓는다 — 남은 통지도 받지 않는다).
    virtual void OnDocumentClosing(AssetDocument& document) noexcept = 0;

    // ids 패키지가 닫혔다(패키지 닫기·다시 열기·집합의 직접 닫기 — 기록부를 비운 뒤, 문서 창
    // 닫기 통지 뒤). 패키지의 객체는 곧 사라지므로 그 객체를 가리키는 편집 상태(그래프 세션 —
    // Docs/Design/NodeGraph 8.7절)를 여기서 버린다. 문서 창만 닫는 CloseDocument는 부르지 않는다.
    // 콜백 규칙은 OnDocumentClosing과 같다. 기본은 할 일이 없다.
    virtual void OnPackagesClosed(Span<const AssetId> ids) noexcept {
        (void)ids;
    }

protected:
    ~AssetEditingListener() = default;
};

} // namespace rocks::editor
