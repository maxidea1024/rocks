#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorFramework/MessageLog/MessageLogListSource.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>

#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

class GraphCanvas;
class MaterialCodeTab;
class MaterialDiagnosis;
class MaterialNodeOpener;

// Stats 탭의 목록이다(Docs/Design/MaterialEditor 11장 MES4·MES5·MES7). 진단을 메시지 줄로 바꾸고,
// 줄을 열면 캔버스에서 그 노드로 가거나, 노드가 없는 셰이더 오류면 HLSL Code 탭의 그 줄로
// 간다(14.4절 MED94). 부른 함수 안의 오류는 위치 글을 누르면 부른 노드로, 두 번 누르거나 메뉴로는
// 그 함수의 창으로 간다(15.9절). 상태 글은 자원 수나 오류 수다.
//
// 사용 예:
//   MaterialStatsListing listing(canvas);
//   view->SetSource(&listing);
//   ...
//   if (changed) { listing.Show(diagnosis); view->Refresh(); }
//   ...
//   view->SetSource(nullptr);   // view가 더 오래 살 수 있다
//
// 수명: 보이는 진단은 이 객체보다 오래 살거나 Clear로 뗀다. 글은 진단의 것을 빌린다. UI 스레드
// 전용이다.
class MaterialStatsListing final : public MessageLogListing, public MessageLogListSource {
public:
    explicit MaterialStatsListing(const SharedPtr<GraphCanvas>& canvas) noexcept;

    MaterialStatsListing(const MaterialStatsListing&) = delete;
    MaterialStatsListing& operator=(const MaterialStatsListing&) = delete;

    // 셰이더 오류의 줄을 보일 탭이다(없으면 노드로만 간다).
    void SetCodeTab(const SharedPtr<MaterialCodeTab>& code) noexcept;

    // 함수 안의 자리를 여는 것이다(없으면 부른 노드로만 간다). 실패는 opener가 알린다.
    void SetOpener(const SharedPtr<MaterialNodeOpener>& opener) noexcept;

    // diagnosis의 지금 결과를 보인다. 결과가 바뀔 때마다 부른다.
    void Show(const MaterialDiagnosis& diagnosis) noexcept;
    // 줄 없이 status만 보인다(진단하지 못함).
    void ShowProblem(Text&& status) noexcept;

    // 진단을 보이는 중인지다(거짓이면 아직 없거나 ShowProblem이다).
    bool IsShowing() const noexcept {
        return diagnosis_ != nullptr;
    }

    // MessageLogListing과 MessageLogListSource의 Version을 함께 구현한다. 보일 listing은 늘
    // 자신이라 값 하나로 충분하다.
    uint64 Version() const noexcept override {
        return version_;
    }

    MessageLogListing* Listing() const noexcept override {
        return self_;
    }

    usize Count() const noexcept override;
    MessageLogMessageView At(usize index) const noexcept override;
    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override;
    Text StatusText() const noexcept override;
    Text StatusToolTip() const noexcept override;
    bool ShowsEmptyText() const noexcept override {
        return IsShowing();
    }

    bool CanOpen(usize index) const noexcept override;
    void Open(usize index) noexcept override;
    void OpenDoubleClicked(usize index) noexcept override;
    Text OpenLabel(usize index) const noexcept override;
    void AddRowMenuEntries(ui::MenuBuilder& menu, Span<const usize> selected) noexcept override;

private:
    bool HasNode(usize index) const noexcept;
    // 그 진단이 난 함수를 열 수 있는지다.
    bool CanOpenInner(usize index) const noexcept;

    MessageLogListing* self_ = this;
    WeakPtr<GraphCanvas> canvas_;
    WeakPtr<MaterialCodeTab> code_;
    WeakPtr<MaterialNodeOpener> opener_;
    const MaterialDiagnosis* diagnosis_ = nullptr;
    Text problem_{};
    uint64 version_ = 1;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
