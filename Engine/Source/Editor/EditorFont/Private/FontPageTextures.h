#pragma once

#include "FontPages.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

// 페이지를 어떻게 그리는지다.
enum class FontPageTextureUse : uint8 {
    // 화소의 색과 알파를 그대로 그린다(Texture Pages, 마스크와 색 페이지의 글자).
    Picture,
    // 알파를 거리장으로 읽는 글자다. 알파만 한 채널로 올린다.
    DistanceField,
};

// 미리 구운 글꼴의 페이지를 창 하나가 그리려고 올린 텍스처들이다(Docs/Design/Font 17.7절). 원본
// 화소를 올리므로 저장하지 않은 편집과 막 구운 페이지가 바로 보인다. 화소가 그대로면 앞에 올린 것을
// 다시 준다. Texture Pages 탭과 미리보기가 함께 쓴다.
//
// 사용 예:
//   auto texture = textures->Load(page, FontPageTextureUse::Picture);
//   if (texture) { brush.resource = texture.Value(); }
//   ...
//   textures->Keep(pages.View());            // 글꼴에서 빠진 페이지를 놓는다
//   textures->Release();                     // 창 내용의 release에서
//
// UI 스레드 전용이다.
class FontPageTextures final {
public:
    // packages와 renderer는 Release까지 산다.
    FontPageTextures(Allocator& allocator, const EditorPackageSet& packages,
                     ui::UiRenderer& renderer) noexcept;
    ~FontPageTextures() noexcept;

    FontPageTextures(const FontPageTextures&) = delete;
    FontPageTextures& operator=(const FontPageTextures&) = delete;

    // page를 그릴 텍스처다. 처음이거나 화소가 바뀌었으면 올린다. 이 객체가 놓을 때까지 산다. 올리지
    // 못한 페이지는 화소가 바뀔 때까지 다시 해 보지 않고 같은 오류를 준다. 오류: 끊긴 페이지
    // NotFound, 실수 형식 Unsupported, 화소의 읽기 오류, 렌더러와 할당의 오류, Release 뒤 NotReady.
    Result<ui::UiTextureId> Load(const FontPageView& page, FontPageTextureUse use) noexcept;
    // pages에 없는 에셋의 텍스처를 놓는다.
    void Keep(Span<const FontPageView> pages) noexcept;
    void Release() noexcept;

    // 올려 둔 텍스처의 수다(시험).
    usize Count() const noexcept;

private:
    struct Entry {
        AssetId asset{};
        FontPageTextureUse use = FontPageTextureUse::Picture;
        FontPageShape shape{};
        BulkDataRef pixels{};
        ui::UiTextureId texture = ui::NoUiTexture;
        // 올리지 못한 까닭이다. None이면 texture가 있다.
        ErrorCode error = ErrorCode::None;
    };

    Result<ui::UiTextureId> Upload(const FontPageView& page, FontPageTextureUse use) noexcept;
    void ReleaseTexture(Entry& entry) noexcept;

    Allocator& allocator_;
    const EditorPackageSet& packages_;
    ui::UiRenderer* renderer_ = nullptr;
    Array<Entry> entries_;
};

} // namespace rocks::editor
