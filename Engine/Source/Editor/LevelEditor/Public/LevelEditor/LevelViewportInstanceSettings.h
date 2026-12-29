#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// 레벨 viewport 하나의 저장 값이다(Docs/Design/RocksStrata 37.12절 7 — UE
// FLevelEditorViewportInstanceSettings의 bIsRealtime·ExposureSettings).
// LevelViewportUserSettings의 viewports 맵 값이다.
ROCKS_STRUCT()
struct LevelViewportInstanceSettings {
    ROCKS_GENERATED_BODY()

    // 매 프레임 다시 그리는가다(STD203 — 저장값이 없을 때의 초깃값은 패널이 정한다).
    ROCKS_PROPERTY() bool realtime = true;
    // 노출을 fixedEv100에 고정하는가다(렌더러 51.4.6절 PP1f5 — UE FExposureSettings::bFixed).
    ROCKS_PROPERTY() bool fixedExposure = false;
    // 고정 노출 값이다(EV100, [−10, 20] — 범위 밖 저장값은 패널이 Warning을 남기고 기본값을 쓴다).
    ROCKS_PROPERTY() float fixedEv100 = 1.0f;
    // 볼륨 라이트맵의 표본을 보이는가다(Docs/Design/Ignis 14.19.7절 — UE도 표시 설정을 viewport마다
    // 저장한다).
    ROCKS_PROPERTY() bool volumeLightmapSamples = false;
    // 가상 텍스처에만 그리는 물체도 보이는가다(Docs/Design/VirtualTexture 9.1.5절).
    ROCKS_PROPERTY() bool virtualTexturePrimitives = false;
};

} // namespace rocks::editor
