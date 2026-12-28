#pragma once

#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {
struct NotificationInfo;
} // namespace rocks::ui

namespace rocks::editor {

// 에셋 편집기 창 하나의 서비스다(Docs/Design/MaterialEditor 5.7절 `AssetEditorArgs::window` — UE
// FAssetEditorToolkit의 창 쪽 동작). host가 창마다 하나 두고 공장 인자로 넘긴다. 창 내용의
// release까지 산다. UI 스레드 전용이다.
//
// 사용 예(편집기 내용의 닫기 단추):
//   window->RequestClose();   // 다음 Step에 창이 닫힌다(문서는 닫히고 패키지는 남는다)
// 사용 예(편집기 동작의 결과):
//   window->ShowError(Text(TitleText), reason);
//   window->Notify(Move(notice), warnings != 0);
class AssetEditorWindow {
public:
    // 이 창이 편집하는 에셋이다.
    virtual AssetId Asset() const noexcept = 0;
    // 다음 Step에 이 창을 닫는다(이미 닫히는 중이면 아무것도 하지 않는다).
    virtual void RequestClose() noexcept = 0;
    // 다음 프레임에 이 창의 툴바를 다시 짓는다(동적 묶음의 칸이나 글이 바뀐 뒤 — 텍스처 편집기의
    // mip· 층 칸, Docs/Design/TextureEditor.ko.md 3장 2). 툴바가 아직 없거나 창이 닫히는 중이면
    // 아무 일도 없다(지을 때 지금 값으로 채운다).
    virtual void RequestToolBarRebuild() noexcept = 0;
    // 이 창 위에 오류 창(글과 OK)을 띄운다. 앞 오류 창은 닫는다. 창 내용이 아직 붙지 않았거나 이미
    // 놓았으면 Warning 로그만 남는다.
    virtual void ShowError(const Text& title, const Text& message) noexcept = 0;
    // 에디터 알림 하나를 띄운다(셸 주 창의 알림 목록). showLog면 Output Log를 여는 링크를 단다(열
    // 수 있는 셸에서만). 알림 목록이 없는 host는 아무것도 하지 않고, 더하지 못한 까닭은 로그에
    // 남는다.
    virtual void Notify(ui::NotificationInfo&& notice, bool showLog) noexcept = 0;

    // 이 창의 상태 표시줄에 보일 글을 바꾼다. 끄는 동안 쓸 수 있는 키처럼 잠깐 보일 글이다. 빈
    // 글이면 "Ready"로 돌아간다. 마지막 글만 남으므로 일이 끝나면 빈 글을 준다. 상태 표시줄이 없는
    // host면 아무 일도 없다.
    virtual void SetStatusMessage(const Text& message) noexcept {
        (void)message;
    }

protected:
    ~AssetEditorWindow() = default;
};

} // namespace rocks::editor
