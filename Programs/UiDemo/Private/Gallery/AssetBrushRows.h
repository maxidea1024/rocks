#pragma once

#include "GalleryGrid.h"
#include "GalleryParts.h"
#include "GameUi/GalleryWidgetHost.h"

// Effects 탭 Asset Brush 묶음이다(Docs/Design/UiToolkit 41.16절 10항): 텍스처 에셋 ImageWidget
// (T_UiSample), 머티리얼 에셋 ImageWidget(M_UiProgress — 기본 Progress 0.5), GetDynamicMaterial로
// Progress를 0.25로 내린 ImageWidget이다. 셋 다 ImageWidget::SetResource(UE Brush.ResourceObject)로
// 그린다. 에셋은 갤러리 콘텐츠 쿠킹에서 읽는다(GalleryMaterials) — 없으면 안내 글자 한 줄이다.
namespace rocks::ui::gallery {

// 동적 줄의 Progress 값이다(정적 줄 기본 0.5와 달라 두 줄 차이가 동적 인스턴스를 보인다).
inline constexpr float AssetBrushDynamicProgress = 0.25f;

// 묶음의 위젯이다(EffectsPage가 UniquePtr로 소유해 주소가 바뀌지 않는다 — 준비 callback이
// 가리킨다. 위젯 호스트·GalleryMaterials보다 먼저 소멸한다).
struct AssetBrushSample {
    // 줄 순서다.
    enum Row : usize {
        Texture,
        Material,
        Dynamic,
        RowCount
    };

    AssetBrushSample() noexcept = default;
    // 준비 callback을 지우고 UserWidget들의 Element를 명시로 놓는다(UiMaterialSample과 같다).
    ~AssetBrushSample() noexcept;
    AssetBrushSample(const AssetBrushSample&) = delete;
    AssetBrushSample& operator=(const AssetBrushSample&) = delete;

    // 위젯을 만든 호스트와 준비 callback을 건 GalleryMaterials다.
    GalleryWidgetHost* host = nullptr;
    GalleryMaterials* materials = nullptr;
    // 줄마다 UserWidget(호스트가 붙잡는다)과 그 안 ImageWidget이다.
    ObjectHandle owners[RowCount]{};
    ObjectHandle images[RowCount]{};
    // 동적 줄 준비 callback 표지다(0이면 없음).
    uint64 settledToken = 0;
    // 동적 줄에 Progress를 넣었다(self-test·진단).
    bool dynamicApplied = false;
    // 안내 글자를 보였다(쿠킹 없음).
    bool notice = false;
};

void AddAssetBrushRows(GalleryContext& context, GalleryWidgetHost& host, GalleryGrid& rows,
                       BuildStatus& status, AssetBrushSample& sample) noexcept;

} // namespace rocks::ui::gallery
