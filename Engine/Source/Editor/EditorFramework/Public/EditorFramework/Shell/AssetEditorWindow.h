#pragma once

#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋 편집기 창 하나의 서비스다(Docs/Design/MaterialEditor 5.7절 `AssetEditorArgs::window` — UE
// FAssetEditorToolkit의 창 쪽 동작). host가 창마다 하나 두고 공장 인자로 넘긴다. 창 내용의
// release까지 산다. UI 스레드 전용이다.
//
// 사용 예(편집기 내용의 닫기 단추):
//   window->RequestClose();   // 다음 Step에 창이 닫힌다(문서는 닫히고 패키지는 남는다)
class AssetEditorWindow {
public:
    // 이 창이 편집하는 에셋이다.
    virtual AssetId Asset() const noexcept = 0;
    // 다음 Step에 이 창을 닫는다(이미 닫히는 중이면 아무것도 하지 않는다).
    virtual void RequestClose() noexcept = 0;

protected:
    ~AssetEditorWindow() = default;
};

} // namespace rocks::editor
