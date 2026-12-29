#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class AssetThumbnailService;
class PanelRegistry;
class ShellLevels;
class ShellSceneRendering;

// 셸 장면 렌더 self-test다(Docs/Design/RocksStrata 37.5절·37.10절 5 — ST9b1). Thread lane에서 장면
// 렌더러가 열린 셸이 시험 입구로 기하 없는 안개 장면을 64×64 렌더 타깃에 그린다. 프레임마다 안개
// 색(빨강·초록·파랑 우세)을 바꾸고, Step 한 번(그리기 앞 갱신이 장면 프레임을 보낸다) 뒤 타깃
// 캡처의 가운데 픽셀이 이번 색 채널 우세인지 본다(지연 0 — 명시 gate는 캡처의 lane 마커). 96×48로
// 리사이즈한 프레임의 캡처는 새 크기·이번 색이다. 시험 장면을 빼고 타깃을 놓으면 남은 타깃이 처음
// 수로 돌아오고 보낸 장면 프레임은 다섯이다. 실패한 검사마다 Error 로그를 남기고 거짓이다.
// allocator는 캡처 버퍼를 잡는다.
bool RunSceneRenderingSelfTest(Allocator& allocator, ui::UiWindowSet& windows,
                               ShellSceneRendering& scenes) noexcept;

// 연결이 준비된 편집 레벨에서 레벨 viewport 패널 검사를 부르는 함수다(42.9절 6 — 통과면 참).
using ViewportPanelCheck = Delegate<bool()>;

// 레벨 viewport 장면 self-test다(Docs/Design/RocksStrata 37.13절 8 — ST9b4, self-test 프로젝트의
// 열린 New Level에서). 렌더 장면 연결에 편집 World 하나가 붙고, 편집 World의 컴포넌트 loader가
// viewport AssetManager(바깥 계약 키)에 묶이고, 레벨 viewport가 view 하나를 건다. 연결이 준비되면
// (기본 머티리얼·셰이더 묶음 — 명시 gate, 상한 시간은 실패 판정만) panelCheck를 부른 뒤 진한 안개
// 색의 HeightFog를 놓고 Step 한 번 뒤 viewport 타깃 가운데가 그 색 우세이고, 안개 색을 바꾸면 다음
// Step의 캡처가 새 색이다(Realtime viewport). 레벨을 저장하면 그 모습이 레벨 썸네일이 된다(52.4절
// 16 — thumbnails). viewport 패널을 닫고 다시 열면 렌더 타깃 수·view 수와
// 독 배치가 그대로다(UiToolkit 33.19절 1). 끝에 레벨을 닫고(버림) 연결 World 0·view 0과, 창 캡처에
// 닫은 레벨의 그림이 남지 않았음을 본다(STD299). 실패한 검사마다 Error 로그를 남기고 거짓이다.
bool RunViewportSceneSelfTest(Allocator& allocator, ui::UiWindowSet& windows, PanelRegistry& panels,
                              ShellLevels& shellLevels, ShellSceneRendering& scenes,
                              AssetThumbnailService* thumbnails,
                              const ViewportPanelCheck& panelCheck) noexcept;

} // namespace rocks::editor
