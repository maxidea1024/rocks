#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 패널 내용이 든 자리다(Docs/Design/RocksStrata 20.10절 STD162): 독 탭이면 패널 등록부, 상태 표시줄
// 서랍이면 셸 서랍이다. 내용이 자기를 보이게 할 때 부른다(UE SyncBrowserToAssets가 브라우저 탭을
// 앞으로 내거나 Content Drawer를 여는 것). PanelContext::host로 받고, 셸 수명 동안 산다. UI 스레드
// 전용이다.
//
// 사용 예(Asset Browser 보기 — 셸 에셋 브라우저 연결에 건다):
//   (void)browsing.AddProvider(*view, context.host, context.panel);
//   ... 나중에: (void)host->Reveal(panel);
class PanelHost {
public:
    // panel 내용을 보이게 한다(탭이면 열고 앞으로, 서랍이면 연다). 오류: 모르는 panel NotFound,
    // 그 밖은 여는 쪽의 오류.
    virtual Result<void> Reveal(StringView panel) noexcept = 0;

protected:
    ~PanelHost() = default;
};

} // namespace rocks::editor
