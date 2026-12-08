#pragma once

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
    // 아직 등록돼 있다). 콜백 안의 AssetEditing 문서·패키지 연산은 Busy이고 구독 바꾸기·소멸은
    // Fatal이다.
    virtual void OnDocumentClosing(AssetDocument& document) noexcept = 0;

protected:
    ~AssetEditingListener() = default;
};

} // namespace rocks::editor
