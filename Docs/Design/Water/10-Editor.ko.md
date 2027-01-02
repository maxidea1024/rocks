# 10. 편집기

[목차](README.ko.md)

화면의 구성과 조작은 UE를 그대로 따른다. 여백과 색은 테마 값을 쓰고, 아이콘은 SVG로 만든다. 화면의 문구는 영어이고 `Loc` 테이블을 거친다.

## 10.1 놓기

Place Actors 패널의 `Water` 묶음에 `Water Body River`, `Water Body Lake`, `Water Body Ocean`, `Water Body Custom`, `Water Body Island`, `Water Zone`, `Water Exclusion Volume`, `Shallow Water River`가 있다(마지막은 `WaterSimulation`).

| 놓은 것 | 처음 모양(cm, 놓은 자리 기준) |
|---|---|
| 강 | (0, 0), (5000, 0), (10000, 5000) |
| 호수 | (0, 0), (7000, −3000), (6500, 6500) |
| 바다 | 한 변 20000의 정사각형 해안선, 구역을 채움 |
| 사용자 메시 | 점 하나 |
| 구역 | 지형의 경계에 맞춤(지형이 없으면 51200×51200), 정보 텍스처 1024², 먼 메시 4,000,000 |

- 첫 물을 놓을 때 구역이 없으면 구역도 함께 만든다. 구역은 겹치는 지형 전체를 담고, 바다는 구역을 채운다. 지형이 있고 `affectsTerrain`이면 물 파기 layer도 만든다. UE와 같다. 모두 하나의 되돌리기 단계다.
- 머티리얼, 파도, 지형을 파는 모양은 편집기 설정의 종류별 기본값을 복사한다. 파도 에셋을 가리키면 그것을 나눠 쓰고, 안에 담긴 파도면 사본을 만든다.

## 10.2 상세 패널

묶음의 차례는 UE와 같다: `Water`, `Wave`, `Rendering`, `Terrain`, `Collision`, `Navigation`, `Underwater`, `HLOD`.

- 강에서만 쓰는 값은 다른 종류에서 보이지 않는다.
- spline의 점을 고르면 `Selected Points`에 깊이, 폭, 유속, 소리 세기가 나온다. 여러 점을 고르면 함께 고친다. 값이 다르면 `Multiple Values`다.
- `affectsTerrain`이 참인데 지형이 없거나 구역이 없으면 그 자리에 이유를 적는다.

## 10.3 spline 편집과 표시(WE7)

지금 편집기에는 지형 spline만의 편집 화면이 있고, 일반 `SplineComponent`를 뷰포트에서 고칠 수 없다. EditorFramework에 컴포넌트 타입마다 표시와 손잡이를 등록하는 자리(UE `FComponentVisualizer`)를 더하고, 일반 spline 편집을 그 위에 만든다. 물은 그것을 상속해 손잡이를 더한다.

**일반 spline**(Strata와 나눔): 점 고르기, 여러 점 고르기, 옮기기와 돌리기, 접선 손잡이, Alt로 끌어 점 늘이기, 선 위에서 점 넣기, 지우기, 점의 종류(Curve, Linear, Constant), 닫기, 바닥에 붙이기, 오른쪽 클릭 메뉴. 지형 spline의 편집과 조작이 같아야 한다.

**물 spline**이 더하는 것:

| 표시 | 토글(spline의 오른쪽 클릭 메뉴 `Water Visualization`) | 손잡이 |
|---|---|---|
| 유속 화살표. 길이 = 유속 × 20, 넓은 강은 양옆에도 | `Visualize Water Velocity` | 화살표 끝을 끌어 유속을 바꿈 |
| 폭. 점마다 좌우로 선 | `Visualize River Width` | 끝을 끌어 폭을 바꿈. 양쪽이 함께 움직임 |
| 깊이. 점마다 아래로 선 | `Visualize Depth` | 끝을 끌어 깊이를 바꿈 |

- 손잡이의 크기는 화면에서 10픽셀이다. 끌기 하나가 되돌리기 하나다.
- 끄는 동안 정보 텍스처와 지형을 다시 만들지 않는다(2.5절). 놓으면 만들고, 지형은 작업 진행 알림을 보인다.

## 10.4 파도 에셋 편집기

`WaterWavesAsset`을 열면 뷰포트와 `Details`가 있는 창이 뜬다.

- 뷰포트는 한 변 200 m의 물과 2 m 막대를 보인다. 크기를 가늠하기 위한 것이다. 머티리얼은 설정으로 바꾼다.
- 도구 막대의 `Pause Time`으로 멈춘다.
- 값을 바꾸면 곧바로 보인다. 파도 목록(파장, 진폭, 방향, 뾰족함)을 접이식 표로 읽기 전용으로 보인다.
- 뾰족함의 합이 1을 크게 넘으면 `Waves may fold over themselves.`를 알린다. UE에는 없는 알림이다.

## 10.5 강 굽기 패널

`Shallow Water River`를 고르면 상세 패널에 `Simulate`, `Pause`, `Bake`, `Clear Bake`와 상태(`Spline`, `Simulating`, `Settled`, `Baked`, `Out of Date`), 경과한 시간, 물의 총량이 나온다. 모의 중에는 뷰포트를 실시간으로 바꾸고, 편집기가 뒤로 가도 멈추지 않게 한다. 편집기의 절전 설정은 끝나면 되돌린다.

## 10.6 편집기 설정

`Editor Preferences`가 아니라 `Project Settings > Water`에 둔다. 팀이 같은 기본값을 써야 하기 때문이다.

- 종류마다의 기본값: 머티리얼, 파도, 지형을 파는 모양, spline 점의 기본값.
- 구역의 기본 크기와 배율, 해상도, 충돌 프로필(`WaterBodyCollision`). 바다가 구역을 채우지 못할 때의 경고를 끄는 값.
- `updateMeshWhileDragging`(기본 거짓), 유속 화살표의 배율(20).

## 10.7 보기 모드와 진단

- 보기 모드 `Water Info`: 정보 텍스처의 유속, 수면, 바닥, 깊이를 뷰포트에 겹친다.
- `Water Tiles`: 타일의 단계와 바디를 색으로 보인다.
- `Buoyancy`: 잠긴 삼각형, 부력의 중심, 힘의 화살표.
- 콘솔: `water.freeze_waves`, `water.override_time_ms`, `water.force_update_info`, `water.draw_tiles`, `buoyancy.debug_draw`, `shallow_water.debug`.
- `stat water`: 바디, 타일, 그리기, 정보 텍스처를 다시 그린 횟수, 구간별 시간.

## 10.8 확인하는 법

편집기의 기능마다 실제 창에서 내가 먼저 확인한다: 놓기, 점 끌기, 점 넣고 지우기, 폭·깊이·유속 손잡이, 되돌리기와 다시 하기, 복사와 붙여넣기, 여러 개 고르기, 저장하고 다시 열기, 물을 지웠을 때 지형이 돌아오는지, 다른 DPI와 테마. 물을 다른 레벨로 옮기거나 복사했을 때 메시와 충돌을 나눠 갖지 않고, 구역과 섬이 다시 이어지는지도 본다.
