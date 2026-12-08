#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 자동 저장 주기 기본값이다(초 — UE AutoSaveTimeMinutes 10분).
inline constexpr uint32 AutosaveDefaultIntervalSeconds = 600;
// 마지막 조작 뒤 자동 저장을 미루는 기본 시간이다(초 — UE AutoSaveInteractionDelayInSeconds).
inline constexpr uint32 AutosaveDefaultInteractionDelaySeconds = 15;
// 자동 저장 전 화면 알림을 띄우는 기본 시간이다(초 — UE AutoSaveWarningInSeconds).
inline constexpr uint32 AutosaveDefaultWarningSeconds = 10;

// 자동 저장 설정이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.7절 — 에디터 설정 층(13장)이
// 채운다). AutosaveService::SetSettings로 바꾸면 주기는 다음 마감부터 쓴다.
//
// 사용 예:
//   AutosaveSettings settings;
//   settings.intervalSeconds = 300;   // 5분
//   service.SetSettings(settings);
struct AutosaveSettings {
    // 자동 저장을 한다.
    bool enabled = true;
    // 에셋 패키지를 자동 저장한다(UE bAutoSaveContent).
    bool assets = true;
    // 레벨 패키지를 자동 저장한다(UE bAutoSaveMaps — 레벨을 쓰는 참여자가 있을 때).
    bool levels = true;
    uint32 intervalSeconds = AutosaveDefaultIntervalSeconds;
    uint32 interactionDelaySeconds = AutosaveDefaultInteractionDelaySeconds;
    uint32 warningSeconds = AutosaveDefaultWarningSeconds;
};

} // namespace rocks::editor
