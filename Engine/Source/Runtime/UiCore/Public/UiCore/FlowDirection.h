#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 배치의 가로 흐름 방향이다(UE EFlowDirection). RightToLeft면 흐름 방향을 따르는 패널이 자식
// 순서·좌우 여백·가로 정렬을 뒤집는다(Docs/Design/UiToolkit 47.3.2절).
enum class FlowDirection : uint8 {
    LeftToRight,
    RightToLeft
};

// Element가 자기 흐름 방향을 정하는 방법이다(UE EFlowDirectionPreference).
//   - Inherit: 부모의 계산값을 따른다(기본 — UE SWidget.cpp 244행). 부모가 없으면
//     GetFlowDirectionFollowsCultureByDefault()가 참일 때 Culture, 아니면 LeftToRight다(UE
//     SlateInvalidationRoot.cpp 385–389행 — 창 루트가 Inherit면 GSlateFlowDirection 기본 LTR).
//   - Culture: GetLocalizedLayoutDirection()이다.
//   - LeftToRight·RightToLeft: 그 방향으로 고정한다. 자손은 Inherit면 이 값을 물려받는다.
enum class FlowDirectionPreference : uint8 {
    Inherit,
    Culture,
    LeftToRight,
    RightToLeft
};

// 현재 culture의 배치 방향이다(UE FLayoutLocalization::GetLocalizedLayoutDirection). 프로세스에
// 하나이고 기본은 LeftToRight다. ui::Application이 배치 전마다 자기 문구 문맥의 화면 언어로
// 알린다(SyncTextContext — 문맥 공급자가 없으면 건드리지 않는다). 다른 곳에서 부르면 다음 배치 때
// 덮인다. 바꿔도 이미 배치한 Element를 다시 배치하지는 않는다 — 바꾼 쪽이 창 배치를 무효화한다. UI
// 스레드에서만 부른다.
ROCKS_UICORE_API FlowDirection GetLocalizedLayoutDirection() noexcept;
ROCKS_UICORE_API void SetLocalizedLayoutDirection(FlowDirection direction) noexcept;

// 부모 없는 Inherit Element가 culture 방향을 따르는가다(UE CVar
// Slate.ShouldFollowCultureByDefault, 기본 거짓). 거짓이면 RTL culture여도 Culture를 명시한
// Element 아래만 뒤집힌다. 바꿔도 이미 배치한 Element를 다시 배치하지는 않는다 — 바꾼 쪽이 창
// 배치를 무효화한다. UI 스레드에서만 부른다.
ROCKS_UICORE_API bool GetFlowDirectionFollowsCultureByDefault() noexcept;
ROCKS_UICORE_API void SetFlowDirectionFollowsCultureByDefault(bool follows) noexcept;

// 부모 없는 Inherit Element의 흐름 방향이다(위 설정과 culture 방향으로 정한다).
ROCKS_UICORE_API FlowDirection RootFlowDirection() noexcept;

} // namespace rocks::ui
