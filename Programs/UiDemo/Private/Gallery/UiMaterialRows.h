#pragma once

#include "GalleryGrid.h"
#include "GalleryParts.h"
#include "GameUi/GalleryWidgetHost.h"
#include "MaterialTicker.h"

#include <UiFramework/Controls/Image.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiWidget/Animation/UserWidgetAnimation.h>
#include <UiWidget/Animation/WidgetAnimation.h>

// Effects 탭 UI Material 묶음이다(Docs/Design/UiToolkit 41.15절 b7b1 3항): 시간 그라디언트 Image,
// 머티리얼 파라미터 트랙으로 움직이는 진행 막대 ImageWidget, retainer effect material. 머티리얼은
// 갤러리 콘텐츠 쿠킹에서 읽는다(GalleryMaterials) — 없으면 안내 글자 한 줄이다.
namespace rocks::ui::gallery {

// 진행 막대 트랙 길이(초)와 값이다.
inline constexpr float UiMaterialProgressSeconds = 2.0f;
inline constexpr float UiMaterialFillRedFrom = 0.2f;
inline constexpr float UiMaterialFillRedTo = 0.9f;

// 묶음의 요소와 위젯이다(EffectsPage가 UniquePtr로 소유해 주소가 바뀌지 않는다 — ticker 콜백이
// 가리킨다. 위젯 호스트보다 먼저 소멸한다).
struct UiMaterialSample {
    UiMaterialSample() noexcept = default;
    // 진행 막대 UserWidget의 Element를 명시로 놓는다(OnDestruct 짝 — 창 Application이 먼저 사라져도
    // 통지가 빠지지 않게, UserWidget.cpp DetachDeferred).
    ~UiMaterialSample() noexcept;
    UiMaterialSample(const UiMaterialSample&) = delete;
    UiMaterialSample& operator=(const UiMaterialSample&) = delete;

    // 진행 막대 위젯을 만든 호스트다(소멸 때 ReleaseElements).
    GalleryWidgetHost* host = nullptr;
    SharedPtr<Image> gradient;
    SharedPtr<OffscreenLayer> ripple;
    SharedPtr<MaterialTicker> ticker;
    // 진행 막대 UserWidget(호스트가 붙잡는다)·그 안 ImageWidget·트랙과 재생 핸들이다. 재생은
    // ticker가 보이는 경로에 붙을 때마다 처음부터 시작하고, 숨으면 멈춘다(재생 핸들 null).
    ObjectHandle progressOwner{};
    ObjectHandle progressImage{};
    // 진행 막대 MaterialBrush다(self-test가 트랙이 넣은 Progress 값을 읽는다).
    SharedPtr<MaterialBrush> progressBrush;
    RootRef<WidgetAnimation> progressAnimation;
    SharedPtr<UserWidgetAnimation> progressPlayer;
    // 안내 글자를 보였다(머티리얼 없음).
    bool notice = false;
};

void AddUiMaterialRows(GalleryContext& context, GalleryWidgetHost& host, GalleryGrid& rows,
                       BuildStatus& status, UiMaterialSample& sample) noexcept;

} // namespace rocks::ui::gallery
