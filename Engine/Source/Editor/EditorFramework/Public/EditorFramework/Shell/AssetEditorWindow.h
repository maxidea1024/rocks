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
    // 다음 프레임에 이 창의 내용을 다시 만든다(Docs/Design/Font 17.4절). 문서의 내용에 따라 탭과
    // 배치 묶음(AssetEditorContent::layoutVariant)이 달라지는 편집기가 쓴다. 문서와 실행 취소
    // 기록, 창의 자리와 크기는 그대로이고, 지금 배치를 저장한 뒤 내용의 release를 부르고 공장을
    // 다시 부른다. 열린 그래프 편집과 값 끌기는 취소된다.
    //
    // - 버릴 내용의 처리기 안에서 불러도 된다. 여러 번 불러도 한 번만 다시 만든다.
    // - 닫기나 저장을 묻는 중이면 답이 온 뒤에 한다. 적용하지 않은 값(hasUnapplied)은 묻지 않고
    //   내용과 함께 버려지므로 청하기 전에 정리한다.
    // - 창이 닫히는 중이거나 공장 안에서 부르면 아무 일도 없다. 다시 만들 수 없는 host도 같다.
    // - 공장이 실패하면 오류 창을 보이고 창을 닫는다. 저장하지 않은 편집은 패키지에 남는다.
    //
    // 사용 예(문서가 바뀐 것을 보고):
    //   if (kind != shownKind_) { window_->RequestContentRebuild(); }
    virtual void RequestContentRebuild() noexcept {
    }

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

    // 열린 에셋 하나를 저장한다. 이 창이 편집하는 에셋이 아니어도 된다. 창이 고치는 다른 에셋(예:
    // 애니메이션 창의 스켈레톤)을 그 창에서 저장할 때 쓴다. 그 에셋의 창이 따로 열려 있어도 그
    // 창의 저장 물음(AssetEditorContent::confirmSave)은 부르지 않는다. 저장하지 못하면 이 창 위에
    // 까닭을 보이고 거짓이다. 끊긴 참조 때문이면 이 창 위에서 묻고 거짓이며, 답이 오면 저장한다.
    // 저장할 수 없는 host면 늘 거짓이다.
    //
    // 사용 예:
    //   if (window->CanSaveAsset(skeleton) && !window->SaveAsset(skeleton)) { return; }
    virtual bool SaveAsset(AssetId asset) noexcept {
        (void)asset;
        return false;
    }

    // SaveAsset을 부를 수 있는지다. 열려 있지 않거나 쓸 수 없는 에셋이면 거짓이다. 저장할 것이
    // 있는지는 보지 않는다.
    virtual bool CanSaveAsset(AssetId asset) const noexcept {
        (void)asset;
        return false;
    }

protected:
    ~AssetEditorWindow() = default;
};

} // namespace rocks::editor
