#pragma once

#include "../GalleryParts.h"

#include <UiRemoteImage/RemoteImageView.h>

namespace rocks::ui {

class Frame;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// 웹 이미지 견본 칸 하나의 진행 상태다(Docs/Design/UiToolkit 16장 Web Images 탭). 칸 아래 글이
// 이 상태를 보인다(Failed는 오류 이름).
enum class WebImageItemState : uint8 {
    Queued,
    Loading,
    Ready,
    Failed
};

// 웹 이미지 견본 칸 하나다. 카드는 처음 보일 때(BindRow) 만들고 행을 돌려 써도 유지한다.
struct WebImageItem {
    // 화면에 보이는 이미지다. 다시 읽는 동안에도 새 요청(request)이 끝날 때까지 이전 이미지를
    // 그대로 보인다.
    SharedPtr<RemoteImageView> image;
    // 진행 중인 요청의 보기다(끝나면 image가 된다).
    SharedPtr<RemoteImageView> request;
    // 이미지가 없을 때 보이는 빈 보기다(테마 자리 brush를 그린다).
    SharedPtr<RemoteImageView> placeholder;
    SharedPtr<Element> card;
    SharedPtr<Frame> pictureFrame;
    SharedPtr<TextLabel> statusLabel;
    WebImageItemState state = WebImageItemState::Queued;
    // Failed일 때의 원인이다.
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks::ui::gallery
