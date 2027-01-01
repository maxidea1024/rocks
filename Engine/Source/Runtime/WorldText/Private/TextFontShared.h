#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Font/PrebakedFontMetrics.h>
#include <Object/AssetId.h>
#include <WorldText/TextRenderFontState.h>

namespace rocks::detail {

// 글꼴 에셋의 한 판에서 글을 놓는 데 쓸 값이다(Docs/Design/Font 18.6절). 같은 글꼴을 쓰는 글자들이
// 하나를 나눠 읽는다. 그릴 수 없는 글꼴이면 metrics가 비어 있다(Height 0).
struct TextFontShared final : ComponentAssetShared {
    explicit TextFontShared(Allocator& allocator) noexcept : metrics(allocator), pages(allocator) {
    }

    PrebakedFontMetrics metrics;
    // 페이지 번호마다 텍스처 에셋이다. 그릴 수 없는 글꼴이면 비어 있다.
    Array<AssetId> pages;
    TextRenderFontState state = TextRenderFontState::Drawable;
};

// 준비 통지의 글꼴을 읽는다. 이미 읽은 판이면 그 값을 준다. 필요할 때 그리는(OnDemand) 글꼴이나
// ValidateFont가 거부하는 글꼴은 Warning을 한 번 남기고 빈 값이다. 오류: ready의 오류, 에셋 읽기
// 오류, 할당 실패.
Result<SharedPtr<const TextFontShared>> ReadTextFont(const ComponentAssetReady& ready) noexcept;

} // namespace rocks::detail
