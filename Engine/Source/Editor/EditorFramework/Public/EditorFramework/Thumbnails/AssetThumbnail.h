#pragma once

#include <EditorFramework/Thumbnails/AssetThumbnailToken.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui {

class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AssetThumbnailService;

// 썸네일 하나가 보일 값이다.
struct AssetThumbnailContent {
    // 비면 종류 그림만 보인다(폴더 카드).
    AssetId asset{};
    // 종류 그림이다. 크기는 그림의 크기이고, 요소가 그보다 작으면 줄인다.
    ui::StyleBrush icon{};
    // 아래 띠의 종류 색이다. hasStrip이 거짓이면 띠가 없다.
    ui::ThemeSlot tint = ui::ThemeSlot::Foreground;
    bool hasStrip = false;
};

// 에셋 썸네일 요소다(Docs/Design/RocksStrata 52.4절 6 — UE SAssetThumbnail): 종류 그림을 가운데에
// 두고, 썸네일이 준비되면 0.25초에 걸쳐 그 위에 나타난다. 이미 있던 그림은 바로 보인다. 비율이
// 다른 그림은 가운데에 맞추고 남는 자리는 비운다. 아래에 종류 색 띠가 있다. 입력은 받지 않는다.
//
// 사용 예(타일):
//   auto thumbnail = SharedPtr<AssetThumbnail>::TryMake(allocator, allocator, service);
//   (void)TryAddChild(thumbnail.Value());
//   thumbnail.Value()->Show({.asset = id, .icon = ui::StyleBrush::Svg(...), .tint = tint,
//                            .hasStrip = true});
//
// 수명: service(null이면 종류 그림만)는 이 요소에 Show를 부르는 동안 살아 있어야 한다. 셸에서는
// 패널보다 오래 산다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API AssetThumbnail final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetThumbnail, ui::Element)

public:
    AssetThumbnail(Allocator& allocator, AssetThumbnailService* service) noexcept;
    ~AssetThumbnail() noexcept override;

    // 보일 것을 바꾼다(재사용하는 타일). 같은 에셋이면 요청을 이어 간다. 오류: 요청 실패(종류
    // 그림만 보인다).
    Result<void> Show(const AssetThumbnailContent& content) noexcept;

    // 요청을 놓고 그림을 내린다(목록이 행을 반납할 때). 다음 Show가 다시 요청한다.
    void Clear() noexcept;

    // 썸네일이 그려지고 있는가다(나타나는 중도 든다 — 시험·self-test).
    bool HasImage() const noexcept {
        return image_ != ui::NoUiTexture;
    }

    // 나타난 정도다(0–1, QuadOut을 거친 값 — 시험).
    float ImageOpacity() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    // 서비스의 지금 그림을 받는다. fades면 처음 온 그림을 서서히 보인다.
    void TakeImage(bool fades) noexcept;
    void StartFade() noexcept;
    void StepFade(double delta) noexcept;

    AssetThumbnailService* service_;
    AssetThumbnailContent content_{};
    AssetThumbnailToken token_;
    ui::UiTextureId image_ = ui::NoUiTexture;
    Vec2 imageSize_{};
    float fade_ = 1.0f;
    SharedPtr<ui::UiTimer> timer_;
};

} // namespace rocks::editor
