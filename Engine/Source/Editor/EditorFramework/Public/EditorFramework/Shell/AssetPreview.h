#pragma once

#include <Core/Delegate.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 에셋을 열지 않고 그 자리에서 틀어 보는 방법이다(Docs/Design/AudioSystem 3.60.5절 — UE
// UAssetDefinition::GetThumbnailActionOverlay·ActivateAssets(Previewed)). Asset Browser가 Space
// 키와 타일의 재생 단추에 쓴다. 사운드 말고 다른 미디어 종류도 쓸 수 있다.
//
// - toggle: 그 에셋이 재생 중이면 멈추고 아니면 시작한다(다른 재생은 멈춘다). 실패 알림은 이
//   함수가 한다.
// - isPlaying: 그 에셋이 지금 재생 중인지다. 타일이 그릴 때마다 부르므로 가벼워야 한다.
//
// 둘 다 있어야 미리듣기가 있는 종류다. 소유 스레드에서만 부른다.
struct AssetPreview {
    Delegate<void(AssetId)> toggle{};
    Delegate<bool(AssetId)> isPlaying{};

    bool IsBound() const noexcept {
        return toggle.IsBound() && isPlaying.IsBound();
    }
};

} // namespace rocks::editor
