## 30. 차트·그래프·flame chart(UW4h — 9.1절)

- 상태: 설계 개정 6(2026-12-27 — 개정 6은 제목 바꾸기와 판독 글자: 30.11절. 개정 5는 매끈한 곡선과 고른 시간 눈금: 30.10절. 개정 4는 고정 세로 범위와 작은 차트: 30.9절. 개정 3은 UW4h 구현 리뷰 반영: 30.8절. 개정 1 초안, 개정 2 교차 검증 반영: 선 기록 구조(PaintBox 종류 + 점 풀)·정점 형식·묶음 키, UE 마이터·나눔 세 조건·캡·두께 단위, 축 이동 한도(축 종류별·끌기 중 없음·주입 시계), UE 키보드 사실, 줄이기 세부·상한 4W+2, 영역 삼각형 채움, flame chart 행 높이·자료 배치·이진 탐색, 자료 API 하나(SetPoints + revision), hover 오버레이, 접근성, 시험 보강, 단계 h1a·h1b). 이 장이 UW4h의 기준이다.
- 목표: 에디터 도구(프로파일러·메모리·통계·커브)가 함께 쓰는 차트 부품이다. 선·영역·막대·히스토그램·산점·계단 차트, sparkline, 시간 축 flame chart(UE Trace Insights 타이밍 뷰처럼 트랙·깊이별 구간 막대)를 둔다. 축·눈금·범례·hover 판독, 확대·이동, 많은 표본의 화소 단위 묶음(LOD)을 포함한다. UE는 이것이 Trace Insights 안의 전용 코드라 다른 도구가 재사용할 수 없다 — Rocks는 UiFramework 공용 부품으로 둔다. 갤러리 "Charts" 탭이 견본이다.
- 바탕: 그리기 목록에 선·삼각형이 없다(PaintList는 상자·글리프·그라데이션 — `PaintBox` 하나, `PaintList.h` 175행). UE `FSlateDrawElement::MakeLines`에 해당하는 선과 채움 삼각형을 먼저 더한다(30.2).

### 30.1 UE 대응

| UE | Rocks | 비고 |
|---|---|---|
| `FLineBuilder`(`ElementBatcher.cpp` 2157–2490)·`AddLineElements`(2494–2706)·`LineSegment` 셰이더(`SlateElementPixelShader.usf` 486–528) | `PaintList::TryAddLines`·`LineBuilder`·UiRender 선 픽셀 셰이더 | 30.2 |
| `FAxisViewportDouble`(`AxisViewportDouble.cpp` 60–125) | `ChartAxis`(값 축) | 확대는 커서 고정(`ZoomWithFixedOffset`), 한 칸 25%(`RelativeZoomWithFixedOffset`). 이동 한도(85–98): 자료가 뷰보다 짧으면 [Max − Size, Min], 아니면 [Min − 0.15·Size, Max − 0.85·Size](Size = 뷰 크기 px), 넘으면 0.5 보간으로 당기고 0.5 px 안이면 붙인다 |
| `FTimingTrackViewport`(`TimingTrackViewport.cpp` 164–207, 배율 한도 `TimingTrackViewport.h` 82–83) | `ChartAxis`(시간 축) | 한도: 자료가 뷰 기간보다 짧으면 [Max − D, Min], 아니면 [Min − 0.25·D, Max − 0.75·D](D = 뷰 기간), 붙임 허용치 1/ScaleX. 배율 `MinScaleX` = 100/3600 px/s(큰 눈금 간격 1시간), `MaxScaleX` = 1e10 |
| `FTimeRulerTrack::Draw`(`TimeRulerTrack.cpp` 192–247) | `ChartTicks::TimeTicks` | 작은 눈금 5 px(짝수 번째 높이 5·색 0.3, 홀수 4·0.25), 큰 눈금 100 px(높이 11·색 0.4), 큰 눈금마다 시각 글자(정밀도 = 큰 눈금 기간/10, 최소 1 ns), 유효 범위 밖 글자는 (0.7, 0.5, 0.5) |
| `FGraphTrackBuilder`(`GraphTrackBuilder.cpp` 89–376)·`FGraphTrack::DrawSeries`(`GraphTrack.cpp` 223–552, 376–396) | `ChartReducer` | 30.3 |
| `FTimingEventsTrackDrawStateBuilder::AddEvent`(`TimingViewDrawHelper.cpp` 73–260)·행 높이(`TimingViewLayout.h` 16–23) | `FlameChart` 구간 그리기 | 30.4 |
| `STimingView::OnMouseWheel`(2777–2851)·누름(2225–2330)·`OnKeyDown`(2931–3160)·두 번 누름(2573–2616) | 차트 입력 | 30.4 |

UE와 다르게 정한 것:
- 값 축 눈금은 1·2·5 × 10ⁿ의 "좋은 수"(최소 간격 40 px)다. UE 그래프 트랙에는 일반 값 축이 없다. 시간 축은 UE 눈금자 그대로다. 차트가 `roundTimeTicks`를 켜면 시간 축도 좋은 수다(30.10절).
- 점선은 CPU에서 대시마다 나눠 캡을 붙인다(UE는 셰이더가 UV1(거리, 대시 길이)로 자른다 — Rocks 정점 형식은 uv 하나다).
- 영역 차트는 줄인 꺾은선 아래를 기준선까지 사다리꼴 삼각형으로 채운다(UE 그래프에는 영역 채움이 없다).
- 범례 항목은 초점을 받고 Space·Enter·누름으로 그 시리즈를 숨기고 보인다(UE는 컨텍스트 메뉴 체크).
- XYChart는 ←·→로 판독 커서를 이웃 표본 x로 옮긴다(접근성 — UE 그래프는 마우스 판독뿐). Home은 전체 맞춤이다(UE에 없음).
- FlameChart 두 번 누름은 그 구간에 맞춰 확대한다(UE 두 번 누름은 이벤트 종류 필터 — Rocks 차트는 필터를 두지 않는다). Ctrl+두 번 누름은 UE와 같이 그 구간의 시간 범위를 고른다.

### 30.2 선·삼각형 primitive(UiCore·UiRender)

기록:
- `PaintBox`에 종류(`PaintBoxKind::Box`·`Lines`·`Mesh`)를 더한다. 선·삼각형 기록은 PaintList가 소유한 풀(`linePoints_` — 점·점별 색)의 (offset, count)를 가진다. CacheRoot 조립·`TryAppendRecorded`는 풀 조각도 옮기고 offset을 다시 맞춘다. 같은 layer 안에서는 상자·선·삼각형이 기록 순서대로 그려진다(묶음 순서 규칙은 상자와 같다).
- 불투명도·비활성 알파는 기록 tint에만 곱한다. 점 색 × tint는 DrawBatch가 정점을 만들 때 계산한다.
- `PaintList::TryAddLines(const Geometry&, Span<const Vec2> points, const LineStyle&, int32 layer)`: `LineStyle{color, Span<const LinearColor> pointColors(비우면 color), thickness, antialias, dashLength, dashOffset}`. 점·두께가 유한하지 않거나 두께가 음수면 InvalidArgument, 점이 둘보다 적으면 기록하지 않는다(Success). 한 기록의 점 수 상한 `MaxPaintLinePoints = 65536`(넘으면 InvalidArgument — 차트는 마지막 점을 겹쳐 나눠 기록한다).
- `PaintList::TryAddTriangles(const Geometry&, Span<const Vec2> vertices, LinearColor color, int32 layer)`: 삼각형 목록(3의 배수 — 아니면 InvalidArgument), 안티에일리어싱 없음(영역 채움).

삼각형 만들기(`LineBuilder` — Private, UE `FLineBuilder`와 같은 규칙):
- 점은 UE `FLineBuilder`처럼 로컬 좌표에서 만들고 정점마다 geometry 변환을 곱한다(개정 3 — 개정 2의 "창 공간에서 만든다"는 문구가 구현·UE와 달랐다; 필터 반경·캡은 로컬로 1/배율). 두께는 로컬 단위이고 창 px 두께 = 두께 × 변환의 균등 배율(√|det|)이다. 필터 반경은 창 1 px이다. 선은 화소에 붙이지 않는다(UE AA 선 NoPixelSnapping).
- 마디 나눔 세 조건: 꺾임의 반각 코사인이 `AngleCosineLimit = cos((180 − 89.99)/2 °) ≈ 0.785`보다 작음(약 76.5° 넘게 꺾임), 같은 점 되풀이, 짧은 선분(`MinSegmentLength × 0.5 × DirDot ≥ |마이터 선까지 거리|`). 나머지는 마이터 접합이다.
- 시작·끝 캡 길이는 필터 반경 × 2다. 안티에일리어싱이면 양쪽으로 필터 반경만큼 넓히고 정점 uv에 (u — 가로 −1..1, v — 캡 방향 −1..1)을 싣는다. 픽셀 셰이더는 `coverage = (1 − smoothstep(InsideFilterU, 1, |u|)) × (1 − smoothstep(InsideFilterV, 1, |v|))`이고 `InsideFilterU = (반두께 − 필터) / (반두께 + 필터)`다.
- 안티에일리어싱이 없으면 선분마다 사각형(두께 1이어도)으로 만든다(Rocks에는 line 토폴로지가 없다 — UE 비AA 두께 1의 LineList 대응).

그리기(UiRender):
- `DrawVertex`(pos·uv·color) 그대로다. `DrawCommand`에 `line`(선 셰이더)과 `insideFilterU`·`insideFilterV`(상수 — RoundedBox처럼 상수 구조체)를 묶음 키로 더한다. 선·삼각형 기록이 바뀌면 정점만 고치지 않고 topology를 다시 만든다.
- 셰이더는 `/Engine/Private/Ui/UiLines.rsf`(`UiLineVertex`·`UiLinePixel`, 상수 화면·params 32 byte)다 — 개정 3: 그리기 상수 모양이 `UiElements.rsf`(화면만)와 달라 둥근 상자처럼 따로 둔다. 삼각형 채움은 기존 단색 파이프라인이다. clip·layer·불투명도 규칙은 상자와 같다.
- 실패: 기록 할당 실패는 OutOfMemory를 돌려주고, 차트는 경고 로그를 남긴다(그 프레임에 그 시리즈를 그리지 않음 — `(void)` 무시 금지).

### 30.3 축·눈금·줄이기·자료(UiFramework `Charts/`, 데이터만)

- `ChartAxis`: 종류(Value·Time), 보이는 시작 값·배율(px/값)·크기(px)·자료 범위. `ToPixel(double) → double`·`FromPixel(double)`(시간 축은 큰 값이라 double), `ZoomAt(float steps, float pixel)`(25%/칸, 커서 고정), `ZoomBy(double factor)`(가운데 고정 — 키보드 ×1.25), `Pan(double pixels)`, `Fit()`, 배율 한도(시간 축은 30.1 UE 값, 값 축은 1e-12..1e12), 이동 한도(30.1 — 축 종류별). 한도 당김은 끌기 중이 아닐 때만, 프레임마다 한 번(Application 프레임 시각 — 주입 시계로 시험이 결정적으로 진행한다) 0.5 보간이다.
- `ChartTicks`: `TimeTicks`(30.1 UE 눈금자), `NiceTicks(axis, minSpacingPx = 40)`(1·2·5 × 10ⁿ). 글자: 시간은 UE `FormatTime`처럼 단위(s·ms·µs·ns)와 정밀도, 값은 유효 숫자 3자리(SI 접두어 k·M·G는 시리즈 선택).
- `ChartSeries`(자료 하나): 이름, 색, 종류(Line·Area·Bars·Points·Steps), 두께, 선 모양(실선·점선 — 색만으로 구분하지 않게), `SetPoints(Span<const ChartPoint> points, uint64 revision) → Result<void>`. `ChartPoint{double x, double y}`이고 y가 NaN이면 끊김(그 앞뒤 선을 잇지 않는다)이다. 검사는 SetPoints에서 한 번(x 유한·오름차순(같은 x 허용), 아니면 InvalidArgument와 원인 경고 로그 — 앞 자료를 둔다). 점은 빌린다 — 소유자는 revision을 바꿔 다시 SetPoints하기 전까지 그 메모리를 유지한다(Array가 자라면 다시 SetPoints).
- `ChartReducer`(UE `FGraphTrackBuilder`): x는 보이는 범위를 이진 탐색해 그 구간만 본다. 화소 x는 정수로, y는 반올림한다.
  - 선: 화소 열마다 처음 → 최대 → 최소 → 마지막 순서로 내보내고, 연속한 같은 점은 버린다. 왼쪽 밖은 마지막 값만 기억해 첫 선분을 잇고, 오른쪽 밖은 첫 점 하나를 더한 뒤 멈춘다. 출력 점 수 상한은 4W + 2(W = 폭 px)다. 화면 밖 끝점은 뷰 ±`ChartOffscreenMargin`(16 px)의 경계와 교차한 점으로 바꾼다(float 폭주 방지, 기울기 유지).
  - 점: 전역 격자 `ChartPointGrid = 3 px`(x·y)마다 하나, 표시 크기 5.5 px(UE `GraphTrack.h` 63–67).
  - 막대: 화소 열마다 하나(그 열의 최대 — 음수면 최소).
  - 계단: 열마다 처음·최대·최소·마지막(가로 → 세로 꺾음).
  - 기본 선 모양: UE 그래프처럼 비AA 두께 1, +0.5 px 중심, 스냅 없음(`GraphTrack.cpp` 376–396). AA는 시리즈 선택이다.
  - 영역: 줄인 꺾은선(열마다 처음·최대·최소·마지막을 잇는 선) 아래를 기준선까지 사다리꼴 삼각형으로 채운다. 표본이 없는 열은 앞뒤 점을 잇는 선 그대로다(보간 없음 — 선이 이미 이어 준다).
- 히스토그램: `BuildHistogram(Span<const double> values, HistogramBins bins, Array<ChartPoint>& out)` — 칸 수 또는 칸 폭, 범위 밖·비유한 값은 세지 않고 그 수를 돌려준다.

### 30.4 차트 요소

공통:
- 그리기 전에만 줄인다(배치·축·revision이 바뀌었을 때). 줄인 결과를 캐시해 hover만 바뀐 프레임에는 다시 기록하지 않는다 — hover 커서 선·판독 판·고른 구간 외곽선은 별도 오버레이 자식(같은 영역, 위 layer)이 그린다.
- 프레임 예산(갤러리 기준, 1920 px 폭): 10만 점 시리즈 줄이기 ≤ 2 ms, 5만 구간 flame chart ≤ 2 ms(self-test가 측정해 로그로 남긴다 — 실패 판정은 하지 않는다).
- 그리기 실패(할당)는 revision마다 한 번 경고 로그를 남기고 그 시리즈를 그 프레임에 그리지 않는다.
- 색: 시리즈 기본 색은 테마 Accent 순서(Blue·Green·Orange·Purple·Pink·Yellow·Red·Brown). 축 선·눈금·격자선은 `White25`, 눈금 글자·범례 글자는 `Foreground`, 바탕은 `Recessed`, 커서 선·고름 외곽선은 `Primary`다.
- 접근성: 역할 Group, 이름(차트 제목), 요약("시리즈 A, B; x 0–10 s; 판독 t = 3.2 s, A = 0.81")을 판독 커서가 옮길 때 갱신한다. 범례 항목은 초점을 받는 자식이다.

`XYChart`:
- 시리즈 여럿, 아래 x 축(Time 또는 Value)·왼쪽 y 축(좋은 수 눈금·격자선), 범례(위 오른쪽), hover 판독(세로 커서 선 + 가장 가까운 x의 시리즈별 값 — 툴팁 모양 판), 고정 y 범위 또는 자동(보이는 범위의 최소·최대 + 여백 5%). 고정 범위는 `SetYRange`로 바꾼다. 빈 자료는 "No Data" 글자이고 `SetNoDataText`로 바꾼다. `Args::showLegend`를 끄면 범례가 없다(시리즈가 하나인 작은 차트).
- 입력(UE 타이밍 뷰 대응): 휠 = 커서 기준 가로 확대, Ctrl+휠 = 가로 이동(48 px 몫), Shift+휠 = 세로 확대, 왼쪽·오른쪽 끌기 = 이동(Ctrl은 가로만, Shift는 세로만), +·− = 가운데 기준 ×1.25, Ctrl+←·→ = 보이는 기간의 5% 이동, ←·→ = 판독 커서 이동(Rocks), Home = 전체 맞춤(Rocks).

`Sparkline`: 축·범례 없는 작은 선(기본 80×20), 마지막 값 점(선택), 최소·최대 띠(선택). 입력은 받지 않는다. 접근성 요약은 마지막 값·최소·최대다.

`FlameChart`:
- 자료: 트랙(이름, 깊이별 구간 배열 — 깊이마다 시작 오름차순, 그리고 "앞쪽 최대 끝 시각" 배열을 SetTrack 때 만든다). `FlameEvent{double start, double end, uint32 color(ARGB — UE와 같다), uint32 nameIndex}`, 이름은 FlameChart가 받은 문자열 표(인덱스)다. `SetTrack(index, Span<const Span<const FlameEvent>> depths, uint64 revision)` — 검사·실패 로그는 SeriesPoints와 같다.
- 보이는 구간 찾기: 깊이마다 이진 탐색(시작 ≤ 뷰 끝, 앞쪽 최대 끝 ≥ 뷰 시작)으로 그 구간만 본다(전수 순회 금지).
- 그리기(UE `AddEvent`): x는 정수 반올림, 최소 폭 1 px, 화면 밖은 −2·W + 2로 자름, 같은 화소에서 끝난 직후의 1 px 구간은 건너뜀, 폭 > 2 px는 채움 + 테두리(채움 × 1.25), 폭 ≤ 2 px는 같은 깊이·같은 색끼리 이어 붙인 병합 상자(색 = 채움 × 1.25), 폭 > 8 px면 이름(들어가는 글자까지), 폭 > 글자 수 × 4 + 32면 길이 덧붙임, 채움 밝기 < 0.4면 흰 글자.
- 행 높이: Normal 14 + 간격 2, Compact 4 + 1(UE `TimingViewLayout.h`), 위 시간 눈금자, 트랙 머리(이름), 세로 스크롤.
- hover: 커서 화소의 시간 구간 [t0, t1)과 겹치는 그 깊이의 첫 구간(병합 상자 위도 같다 — UE GetEvent와 같다)의 툴팁(이름·길이·시작).
- 입력: XYChart 공통 + 누르면 고름(외곽선 + 콜백), 두 번 누름 = 그 구간 맞춤(Rocks), Ctrl+두 번 누름·눈금자 위 끌기·Ctrl+Shift 끌기 = 시간 범위 고르기(겹친 띠 표시 + `onRangeSelected(start, end)` 콜백), ←·→·↑·↓ = 이웃 구간 고르기(같은 깊이 앞뒤·위아래 깊이 — UE), Enter = 고른 구간의 시간 범위 고르기, F = 고름에 맞춤, Ctrl+C = 고른 구간 이름·길이를 클립보드로(UE).

### 30.5 갤러리·self-test

- "Charts" 탭(16.2절): 선·영역(사인 + 잡음 10만 점), 막대·히스토그램(정규 분포 1만 표본 → 40칸), 산점(2천 점), 계단, sparkline 줄(행마다 셋), flame chart(가짜 프레임 트랙 2개 — 깊이 8, 구간 5만 개). 상태 글자가 hover·고름·범위 결과를 보인다. Effects 탭에 선 견본 한 줄(두께 1·3·8, AA 끔·켬, 점선, 날카로운 꺾임 나눔)을 더한다(UW4h1b).
- self-test 242–247: 242 ChartLineFailed(선 기록·줄인 선 점 수 ≤ 4W + 2), 243 ChartZoomFailed(휠 확대가 커서 고정 — 커서 아래 값이 같음), 244 ChartPanFailed(끌기 이동·놓은 뒤 주입 시계 프레임으로 한도 당김), 245 ChartLegendFailed(범례 누름·Space 숨김), 246 FlameHoverFailed(툴팁·고름 콜백·←→ 이웃 고름), 247 FlameMergeFailed(작은 구간 병합 — 그린 상자 수 < 구간 수).

### 30.6 시험

- 선(CPU): 마이터·나눔 세 조건(0.785 경계 양쪽)·캡 길이, AA uv(u·v)·InsideFilterU, 비AA 사각형, 점선 나눔, 정점 수 기준값(UE 알고리즘으로 손 계산한 값 — 근거 행을 기준값에 적는다), 점 둘 미만·비유한·한도, 회전·배율 변환에서 창 px 두께, 같은 layer 상자·선 순서, CacheRoot 부분 갱신(선 기록 바뀜 → topology 다시), 불투명도·비활성 알파, clip, 화면 밖 끝점 자르기, 나눠 기록.
- 선(GPU, UV6): AA 선(가운데 덮임·가장자리 부분·바깥 빔)·점선 틈·삼각형 채움 오프스크린 픽셀 비교 — UiDemo `--self-test` `VerifyLinePixels`(실패 코드 248 LinePixelsFailed, WARP).
- 축: 좌표 왕복(double), 커서 고정 확대, 배율 한도, 축 종류별 이동 한도·붙임 허용치·끌기 중 당기지 않음, Fit.
- 눈금: 시간 눈금 간격·높이·글자 정밀도(UE 값), 좋은 수(1·2·5)·최소 간격.
- 줄이기: 열 출력 순서(처음·최대·최소·마지막)·같은 점 버림·왼쪽 밖 기억·오른쪽 밖 한 점·상한 4W + 2, 끊김(NaN), 점 격자, 막대, 계단, 영역 삼각형, 정렬 안 됨·비유한 거부(로그), 이진 탐색 구간.
- 차트: 자동 y 범위, 범례(누름·Space), hover 판독 값·오버레이만 다시 기록, 휠·끌기·키보드, 빈 자료, 접근성 요약.
- flame chart: UE 규칙 전부(30.4), 이진 탐색이 보이는 구간만 봄, hover(병합 상자 위 포함)·고름·두 번 누름·범위 고르기·이웃 고름·F·Enter·Ctrl+C, 행 높이 두 모드, 세로 스크롤.

### 30.7 파일

- UiCore: `PaintBoxKind.h`, `LineStyle.h`, `PaintList` `TryAddLines`·`TryAddTriangles`·점 풀, `Private/LineBuilder.cpp`, `DrawBatch` 선·삼각형 정점, `DrawCommand` 선 키.
- UiRender: `UiLines.rsf`, 셰이더 형식 `UiLineVertex`·`UiLinePixel`, 상수(화면·InsideFilterU), `DrawBatchRenderer::CreateLinePipeline`, `UiLaneRenderer` 선 파이프라인 선택.
- UiFramework `Charts/`: `ChartAxis`, `ChartAxisKind`, `ChartTicks`, `ChartReducer`, `ChartSeries`, `ChartPoint`, `ChartSeriesKind`, `Histogram`, `XYChart`, `Sparkline`, `FlameChart`, `FlameEvent`, `ChartOverlay`(Private).
- UiDemo: `Gallery/Charts/` 탭.

### 30.8 단계

- **UW4h1a 선 기록(CPU)**: PaintBox 종류·점 풀·`TryAddLines`·`TryAddTriangles`, `LineBuilder`, CacheRoot·`TryAppendRecorded`, DrawBatch 정점, 시험.
- **UW4h1b 선 그리기(GPU)**: `UiLinePixel`·상수·파이프라인, UV6 픽셀 비교, Effects 탭 선 견본.
- **UW4h2 축·눈금·줄이기·자료**: 데이터 부품과 시험.
- **UW4h3 XYChart·Sparkline**: 요소, 오버레이, 입력, 접근성, 시험.
- **UW4h4 FlameChart**: 요소, 시험.
- **UW4h5 갤러리 Charts 탭**: 견본, self-test 242–247.
- 진행(2026-12-02): UW4h1a(이 커밋 — `PaintBoxKind`·`PaintPoint`·`LineStyle`, PaintList 점 풀·`TryAddLines`·`TryAddTriangles`·점 옮기기(`TryAppendRecorded`·CacheRoot 조립, 선 기록이 있으면 다시 조립), `LineBuilder`(UE FLineBuilder 이식 — 마이터·나눔 세 조건·캡·uv, 비AA 사각형, 점선 CPU 나눔), DrawBatch 선·삼각형 정점과 `DrawCommand::line`·`insideFilterU`, 시험 `PaintLineTests.cpp` 7개 — UE 정점 수 기준값). UW4h1b(이 커밋 — `UiLines.rsf`, 선 파이프라인·상수, UiDemo `VerifyLinePixels`(248), Effects 탭 Lines 견본). UW4h2(이 커밋 — `ChartAxis`·`ChartAxisKind`, `ChartTicks`(시간 눈금자·좋은 수·글자 형식 — 시간 단위는 값 크기로, 자리는 정밀도로), `ChartReducer`(꺾은선·계단·점·막대·영역 삼각형), `ChartSeries`·`ChartPoint`·`ChartSeriesKind`, `Histogram`, 시험 `ChartDataTests.cpp` 9개). UW4h3(이 커밋 — `XYChart`(그림 영역·축 글자·범례·판독 오버레이·휠·끌기·키보드·자동 y·한도 당김 프레임 타이머·접근성 요약), `Sparkline`, Private `ChartOverlay`·`ChartLegendItem`, 시험 `XYChartTests.cpp` 8개). UW4h4(이 커밋 — `FlameChart`(UE AddEvent 규칙·깊이별 앞쪽 최대 끝 이진 탐색·트리 밖 글자 레이블 풀과 온전한 글자 자르기·hover 툴팁·고름·두 번 누름 맞춤·범위 고르기·이웃 고름·F·Enter·Ctrl+C·세로 스크롤·한도 당김), `FlameEvent`·`FlameLayout`·`FlameSelection`·`FlameDrawBox`, 시험 `FlameChartTests.cpp` 6개). UW4h5(이 커밋 — UiDemo `Gallery/Charts/`의 `ChartsPage`(결정적 LCG 견본 — flame 구간은 아래 깊이가 위 구간을 둘로 나눠 부모 안에 든다, 트랙마다 프레임 98개 × 255 = 24,990)·`ChartsStatus`, 갤러리 "Charts" 탭, self-test `VerifyCharts` 242–247 — 줄이기 시간과 flame 상자 수는 진단 로그). UW4h 끝.
- 리뷰어 한 명이 UW4h 끝에 교차 검증한다(설계는 개정 2로 반영 끝, 구현 리뷰는 개정 3 — 30.8절). 사람 확인(선 품질·차트 모양·확대 느낌)은 끝에 모아서 묻는다.

### 30.8 개정 3 — UW4h 구현 리뷰 반영(2026-12-02)

- 점선 걷기: float 위치에 작은 step을 더하던 방식은 대시 경계 바로 아래에서 반올림으로 멈춰 점을 끝없이 쌓았다(대시 3.3·2.2·1.7). double 누적 거리와 정수 대시 번호로 걷고, 경계에 닿으면 경계 값을 그대로 대입한다(짝수 번호가 켜짐). 시험: 비2진 대시 길이.
- 점 풀을 잃던 기록 복사 둘: 도킹 탭 떠 있는 미리보기(`DockDragPreview`)와 `OffscreenLayer` 기록이 선·삼각형 상자를 점 없이 옮겼다 — 둘 다 `TryAppendRecorded(boxes, points)`로 원본 점 풀과 함께 옮긴다.
- 값 글자: 고정 소수가 uint64를 넘으면(|값|×10^자리 > 9e18) 지수 표기("1.23e+19")로 쓴다. `FormatChartValue`는 |값| ≥ 1e15이거나 0이 아니면서 < 1e-6이어도 지수 표기다. 눈금 글자가 실패해도 줄이기는 새 축으로 한다(첫 실패를 돌려주고 Arrange가 로그).
- 위젯 밖 그리기: XYChart·FlameChart는 자기 영역으로 자른다(UE ClipToBounds). 축 글자는 그림 영역 [0, W] 안의 큰 눈금만, flame 눈금자는 UE처럼 X < 폭인 눈금만 그린다. 판독 커서가 그림 영역 밖이면(끌기·Ctrl+휠 뒤) 값은 두고 그리지 않는다.
- flame ↑·↓: UE `SelectUp·DownTimingEvent` 그대로 — ↑는 위 깊이에서 [start, end]와 겹치는 첫 구간, ↓는 겹치는 자식 중 가장 긴 구간(길이 > 0, 같으면 앞), 겹치는 구간이 없으면 그대로다. 고름이 없을 때 화살표는 처리하지 않아 초점 이동에 넘긴다(UE는 늘 소비 — 개선).
- XYChart →: x > 판독 값인 첫 표본(같은 x 표본이 여럿이어도 넘어간다), ←는 x < 판독 값인 마지막 표본이다.
- 범례 견본은 Refresh 때 시리즈 색·점선(`dashLength ≥ LineMinDashLength` — 공개 상수, UiCore `LineStyle.h`)을 다시 읽는다(색만으로 구분하지 않게).
- flame 고름 외곽선·범위 띠는 오버레이 자식 `FlameHighlight`(Private)가 그린다 — 고름·범위 끌기 Move마다 구간 상자·글자를 다시 기록하지 않는다(30.4 공통 규칙).
- SI 접두어: `ChartSeries::siPrefix` — 판독 값은 시리즈마다, y 축 글자는 보이는 시리즈가 모두 켰을 때다.
- 접근성 요약에 보이는 x 범위("; x 0 s – 10 s")를 더한다.
- 히스토그램 범위: `HistogramBins::min·max`(둘 다 정하거나 둘 다 비움 — 반쪽·비유한·min ≥ max는 InvalidArgument), 범위 밖·비유한 값은 `skipped`로 센다. `HistogramBins`·`HistogramResult`·`FlameBoxKind`는 형식마다 파일이다.
- flame 길이 덧붙임 문턱은 UE `Len`처럼 글자 수(code point)로 잰다(byte 수가 아니다).
- 작은 것: Initialize 전 `XYChart::SetReadoutX`는 값만 둔다(오버레이 없음), `FlameChart::SetTrack`은 그 트랙의 hover도 지운다(옛 번호 툴팁), 범례 불투명도 실패는 경고 로그, 당김 단계 상한 `ChartImmediatePullSteps`(64)·y 눈금 간격 배율 `XYChartYTickSpacingScale`(0.75) 이름 있는 상수.
- self-test 247은 Merged 상자 수를 직접 단언하고, flame 맞춤·그리기 시간을 줄이기 시간과 함께 로그로 남긴다(30.4 프레임 예산 — 단언하지 않는다).
- 시험 보강: 비2진 대시, 회전·비균등 변환 두께(끝 캡 바깥 점은 UE `MakeEndCap`처럼 끝 + (안쪽 − 캡) — UE와 같게 둔다), 불투명도·비활성 알파, 넓은 차트 선 기록 나눔(> 65536), XYChart 끌기 중 당기지 않음·같은 x →·영역 밖 판독·범례 모양·큰 값 줄이기·SI, 지수 표기, 히스토그램 범위, flame ↑·↓ UE 규칙·고름 오버레이(다시 기록 ≤ 2)·SetTrack hover 지움·Merged 상자.

### 30.9 개정 4 — 고정 세로 범위와 작은 차트(2026-12-23)

- 고정 y 범위가 그림 영역 크기를 따르지 않던 것을 고쳤다. 첫 배치와 크기 변경 때 다시 맞춘다. 사용자가 세로로 옮기거나 확대하면 그 보기를 두고, Home이나 `SetYRange`가 되돌린다.
- `SetYRange`, `SetNoDataText`, `Args::showLegend`를 더했다. 오디오 생성기 곡선(Docs/Design/AudioSystem 3.60c.5절)이 쓴다.

### 30.10 개정 5 — 매끈한 곡선과 고른 시간 눈금(2026-12-24)

- 안티에일리어싱한 Line 시리즈는 점을 화소로 반올림하지 않고 줄이지도 않는다(`PlaceLine`). 정수 화소로 옮긴 점을 이으면 계산한 매끈한 곡선에 잔꺾임과 농도 얼룩이 생긴다. 표본이 화소 수보다 훨씬 많은 측정 자료는 안티에일리어싱 없이 그려 `ReduceLine`으로 줄인다.
- `XYChart::Args::roundTimeTicks`를 켜면 시간 축의 큰 눈금이 좋은 수(1·2·5 × 10ⁿ초, 최소 간격 60 px)에 놓인다. 끄면 UE 눈금자처럼 100 px마다다.
- 끝 눈금의 글자는 차트 오른쪽 밖으로 나가지 않는다.
- 오디오 생성기 곡선(Docs/Design/AudioSystem 3.60c.5절)이 둘 다 쓴다.

### 30.11 개정 6 — 제목 바꾸기와 판독 글자(2026-12-27)

- `XYChart::SetTitle`로 만든 뒤에도 제목을 바꾼다. 접근성 요약도 함께 바뀐다.
- 판독 값의 글자를 정하는 함수 `ChartValueFormat`을 더했다. x는 `SetXReadoutFormat`, 시리즈 값은 `ChartSeries::readoutFormat`이다. 단위 값과 원래 값을 함께 보일 때 쓴다. 정하지 않으면 전과 같다. 축 눈금 글자는 바뀌지 않는다.
- 오디오 Patch 창(Docs/Design/AudioSystem 3.65.4절)이 쓴다.
