# 14장. 천 칠하기(MX6) 세부

상위: [메시 편집기](README.ko.md). 결정은 [3장](03-Clothing.ko.md) MXC7–MXC11이고 UE 근거는 [1.5절](01-UnrealReference.ko.md)이다. 이 장은 단계를 나누고 식과 함수를 정한다.

## 14.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX6a | 칠하기 순수 함수와 마스크 값 쓰기(14.2–14.4절). 화면이 없다 | MX3 |
| MX6b | 칠하기 상태와 설정, 툴바 토글, Clothing 탭의 칠하기 설정(도구 콤보, 보기·브러시·도구 설정, "Smooth Mesh") | MX6a |
| MX6c | 그리기(14.7절): MX6c1 값 색 메시·브러시 원·정점 점, MX6c2 섹션 숨기기 | MX6b, MXR2(c1), MXR16(c2) |
| MX6d | 칠하기 입력(14.8절): MX6d1 한 획과 Gradient의 핵심, MX6d2 viewport 입력·단축키·H 키, MX6d3 "Cloth Value" 글 | MX6b(d1), MX6c1(d2) |

MX6b는 14.6절, MX6c는 14.7절, MX6d는 14.8절이다.

## 14.2 자리와 규칙

자리는 MeshTools `Clothing/`이다. `ClothPaintTopology.h`는 이웃 정점, `ClothPaintOps.h`는 나머지다.

1. **좌표.** 모든 위치와 반지름은 컴포넌트 공간이다. 정점 위치는 부르는 쪽이 skin한 것이다. 미리보기 컴포넌트는 크기 조절이 없으므로 UE처럼 World 반지름을 그대로 쓴다.
2. **계산.** 거리와 교점은 double, 값과 비율은 float다(UE와 같다).
3. **결과의 순서.** 고른 정점 번호는 오름차순이다. UE는 집합 순서라 정해져 있지 않다. 거리가 같은 가장 가까운 정점은 번호가 작은 것이다.
4. **값.** 자르지 않는다. 범위는 설정 칸이 정한다(0–100000).

## 14.3 함수

1. **교점**(`TraceClothPaint` — UE `FClothMeshPaintAdapter::LineTraceComponent`). 모든 삼각형을 보고 시작점에서 가장 가까운 것을 준다. 앞뒤를 가리지 않는다. Ignore Back-Facing은 정점을 고를 때만 쓴다. 넓이 0 삼각형은 건너뛴다. 법선은 `Cross(b − a, c − a)`를 정규화한 것이다. UE는 변 위의 점을 버리지만(무게중심 좌표 > 0) Rocks는 받는다. 그러지 않으면 두 삼각형이 만나는 변에서 브러시가 끊긴다. 안쪽 판정은 교점이 아니라 ray와 세 변의 방향으로 한다. 그래서 반올림 때문에 두 삼각형을 모두 빗나가는 일이 없다. 시작점 뒤의 면은 맞지 않는다. UE는 선분 비율로 1e-4까지 뒤쪽도 받아 카메라 뒤의 면이 뽑힐 수 있다.
2. **브러시 안 정점**(`CollectClothPaintVertices` — UE `GetInfluencedVertexIndices`). 삼각형이 쓰는 정점 중 교점까지 거리가 반지름 이하인 것이다. 앞면만이면 시점이 앞쪽인 삼각형의 정점만 본다. 판정은 `Dot(시점 − a, 법선) < 0`이다(UE `PointPlaneDist < 0`).
3. **가장 가까운 정점**(`NearestClothPaintVertex`). 2의 정점 중 가장 가까운 것이다. Fill은 반지름 20, Gradient의 점 고르기는 2, 값 글은 50으로 부른다(UE `QueryRadius`·`HoverQueryRadius`).
4. **Brush**(`PaintClothVertices` — UE `ApplyBrushToVertex`). 정점을 브러시 평면(교점과 그 법선)에 내린 거리 d로 세기를 정한다. 깊이 감쇠는 없다.
   - 안쪽 반지름 = Falloff × 반지름이다. 그래서 Falloff가 1이면 가장자리까지 세기가 같다. 이름과 반대로 보이지만 UE와 같다.
   - d² ≤ 1e-4면 d = 0이다. d가 반지름을 넘으면 그대로 둔다.
   - 세기 = Strength × (d > 안쪽이면 1 − (d − 안쪽) / (반지름 − 안쪽), 아니면 1).
   - 새 값 = 옛 값 × (1 − 세기) + Paint Value × 세기. UE Brush는 지우기 동작(Shift)도 같은 칠하기다.
5. **Smooth**(`SmoothClothVertices` — UE `SmoothVertices`). 고른 정점마다 이웃 값의 평균을 먼저 모두 구한 뒤, 차이 × Strength를 더한다. 이웃이 없으면 그대로다. "Smooth Mesh"는 모든 정점으로 한 번 부른다.
6. **Fill**(`FillClothVertices` — UE `FClothPaintTool_Fill::PaintAction`). 시작 정점의 옛 값 ± Threshold를 범위로 잡는다. 시작 정점을 Fill Value로 바꾸고, 이웃 중 값이 범위 안이고 Fill Value가 아닌 것으로 퍼진다.
7. **Gradient**(`ApplyClothGradient` — UE `ApplyGradient`). 모든 정점에 `LerpStable(시작 값, 끝 값, s / (s + e))`를 쓴다. s·e는 시작·끝 집합까지의 가장 짧은 거리 제곱이다. 두 집합이 같은 자리에 있어 s + e가 0이면 시작 값이다(UE는 NaN이 된다).
8. **이웃**(`ClothPaintTopology` — UE `NeighborMap`). 같은 삼각형의 다른 두 꼭짓점이고 처음 나온 순서다. 겹치지 않는다. 같은 정점을 되풀이하는 삼각형에서도 자기는 넣지 않는다. UE는 자기를 넣어 평균이 달라진다.

## 14.4 마스크 값 쓰기

`SetClothMaskValues`(ClothingEditing)가 한 획의 결과를 마스크에 넣는다. 값 수는 시뮬레이션 정점 수와 같아야 하고(아니면 `ClothEditVertexCount`) 모두 유한해야 한다(아니면 `ClothNonFinite`). 쓴 뒤 시뮬레이션 map과 고정 정점 수를 다시 구한다(3.2절 규칙). 칠하는 동안의 값은 편집기가 따로 들고 있다가 획이 끝날 때 한 번 부른다. 그래서 undo 하나가 한 획이다.

## 14.5 시험

- **MX6a:** 이웃 순서와 겹침 없음, 잘못된 index 거부. 교점은 겹친 면의 가까운 쪽, 뒷면, 변 위, 꺾인 두 면이 함께 쓰는 변, 빗나감, 넓이 0, 유한하지 않은 교점. 정점 고르기는 반지름 경계, 앞면만, 삼각형이 쓰지 않는 정점, 같은 거리의 작은 번호. 도구 넷은 손으로 구한 값과 견준다: Brush의 안쪽·감쇠·바깥·Falloff 1, Smooth의 "먼저 모두 구함", Fill의 문턱·끊긴 조각·이미 채운 값, Gradient의 중간 비율·겹친 집합. `SetClothMaskValues`는 고정 정점 수, 값 수가 다름, 유한하지 않은 값, 번호 밖, 실패 때 그대로.
- **MX6b:** 14.6절 8.

## 14.6 MX6b — 켜기와 설정

약어: T = `ClothPaintingModule.cpp`, S = `SClothPaintTab.cpp`, W = `SClothPaintWidget.cpp`, Z = `ClothPaintSettingsCustomization.cpp`(모두 UE 5.8 `ED/ClothPainter/Private`).

1. **켜고 끄기**(T 126–215행). 명령은 "Enable Cloth Paint"이고 도움말은 "Toggles between selection and clothing paint modes.", 단축키는 없다. 스킨 메시 툴바의 재임포트 단추 뒤에 토글로 둔다. 툴바 글과 도움말은 상태로 바뀐다.
   - 꺼짐: "Activate Cloth Paint", "Activate the cloth paint tool, and open the Clothing window to allow selection of the clothing assets and of their paint targets."
   - 켜짐: "Deactivate Cloth Paint", "Deactivate the cloth paint tool, and go back to the current selection mode."
   - 켜면 Clothing 탭을 열고 앞으로 가져온 뒤 칠하기를 켠다. 탭을 열지 못하면 켜지지 않는다.
   - 탭을 닫으면 칠하기도 끝난다(UE `~SClothPaintTab`). 다시 연 탭은 꺼진 상태로 시작한다. 켜져 있는지는 창의 `IsClothPaintActive`로 묻는다. `ClothPaintMode`만 보면 탭이 닫힌 것을 모른다.
2. **상태에 따라 바뀌는 단추 글.** 지금 툴바 글은 지을 때 정해진다. 명령 동작에 `CommandAction::label`(지금 글, 비면 명령 이름)을 더하고 툴바 단추·넘침 메뉴·메뉴 항목이 따라간다. 도움말은 이미 있는 `describe`를 쓴다. UE의 `TAttribute<FText>` 단추 글 자리다.
3. **설정**(`ClothPaintSettings` — Editor branch, 절 `ClothPaint`, 사용자 층). 이름·범위·기본값은 UE와 같다.

   | 범주 | 칸(기본값) |
   |---|---|
   | View | View Min 0, View Max 100(둘 다 0–100000, Auto View Range면 꺼짐), Auto View Range 거짓, 고급: Flip Normal 거짓, Cull Backface 거짓, Opacity 1(0–1) |
   | Visualization | Vertex Preview Size 3(0 이상, 끌기 0–10 — UE `BaseEditorPerProjectUserSettings.ini`의 천 칠하기 값) |
   | Brush | Radius 128(0.01–250000, 끌기 2048까지), Strength 0.5, Falloff 0.5, Enable Brush Flow 참, Ignore Back-Facing 거짓 |
   | Tool Settings | Brush: Paint Value 100. Gradient: Gradient Start Value 0, Gradient End Value 100, Use Regular Brush 거짓. Smooth: Strength 0.2(0–1). Fill: Threshold 0, Fill Value 100. 값 칸은 0–100000, 끌기 100까지 |

4. **화면**(W, Z). Clothing 탭 맨 아래 칸이다. 칠하기가 켜진 동안만 보이고 처음 켤 때 만든다. 범주 순서는 Cloth Painting, View, Visualization, Tool Settings, Brush다(UE가 도구를 바꾼 뒤의 순서). Cloth Painting에는 "Tool" 콤보 한 행만 있다. 고르면 Tool Settings가 그 도구의 칸으로 바뀐다. Smooth에는 "Smooth Mesh" 단추 행이 이어진다.
5. **고치는 길.** 설정 화면과 같은 세션(`SettingsEditorModuleApi::EditSection`)으로 고친다. 실행 취소 키는 이 칸 안에서 설정 기록으로 간다. Preview Scene Settings 탭(13.7절)과 같은 방식이다. "Smooth Mesh"를 누른 바로 뒤는 예외다: 설정을 다시 고치기 전까지 키는 창의 메시 기록으로 간다. 마지막 일을 되돌리는 키이기 때문이다. 값이 그대로여서 기록하지 않았으면 예외가 아니다. 설정 화면 모듈이나 설정이 없으면 안내 글만 보인다. 두 화면이 함께 쓰는 "struct의 필드마다 경로 행을 더하기"는 Inspector 공용 함수 `AddStructFieldRows`로 옮긴다.
6. **"Smooth Mesh".** 고른 마스크의 모든 정점에 `SmoothClothVertices`를 한 번 부르고 `SetClothMaskValues`로 넣는다. `ClothEditing::SmoothMask`가 `EditFields` 한 번으로 한다. 제목은 칠하기와 같은 "Painting Cloth Property Values"다. 고른 마스크가 없거나 고칠 수 없으면 단추가 꺼진다. 값이 그대로면 기록하지 않는다.
7. **보는 범위**(`ClothPaintViewRange` — UE `GetViewMin`·`GetViewMax`·`FClothPainter::Tick`). 순수 함수이고 MX6c가 부른다. 직접 정한 범위면 View Min·View Max다. Auto View Range면 마스크 값의 최소·최대를 고른 도구가 쓰는 값까지 넓힌 것이다(Brush는 Paint Value, Gradient는 시작·끝, Fill은 Fill Value, Smooth는 없음). 최소는 1e-8 이상으로 올린다. 마스크가 비면 도구 값만 쓴다.
8. **시험.** 기본값과 범위, 범주·행 순서와 도구별 칸, 도구를 바꾸면 다시 지음, 켜기·끄기와 탭 닫기, 다시 연 탭은 꺼짐, 단추 글, 설정이 저장되고 다른 창에도 보임, 실행 취소, 설정 없음의 안내 글, Smooth Mesh의 값과 undo 하나·꺼짐 조건, 보는 범위의 갈래마다. self-test는 천을 고른 상태로 켜서 `SkeletalMeshClothPaint.ppm`을 캡처한다.

UE와 다른 점:

1. 도구 값과 Auto View Range도 사용자 설정에 저장한다. UE는 창을 닫으면 처음 값으로 돌아간다. 고른 도구는 저장하지 않고 창마다 Brush로 시작한다(UE와 같다).
2. 설정을 고친 것도 실행 취소가 된다. "Smooth Mesh"도 실행 취소가 된다. UE는 둘 다 안 된다.
3. 자동 범위는 물을 때마다 지금 마스크로 구한다. UE는 체크를 바꿀 때와 칠한 뒤에만 다시 구해 마스크를 바꾸면 옛 범위가 남는다.
4. 설정은 Editor Preferences에도 "Cloth Paint" 절로 보인다.

## 14.7 MX6c — 그리기

약어: P = `ClothPainter.cpp`, T = `ClothPaintTools.cpp`(둘 다 `ED/ClothPainter/Private`), I = `ED/MeshPaint/Private/IMeshPainter.cpp`, D = `ED/UnrealEd/Private/Animation/DebugSkelMeshComponent.cpp`(모두 UE 5.8).

| 단계 | 내용 | 선행 |
|---|---|---|
| MX6c1 | 값 색 메시, 브러시 원, 정점 점, viewport 도구 연결점 | 렌더러 39.5f절 |
| MX6c2 | 칠하는 동안 묶인 섹션 숨기기 | MXR16 |

1. **viewport 도구 연결점.** `EditorPreviewViewport::SetTool(EditorPreviewViewportTool*)`이다(UE `FEdMode` 자리). `EditorPreviewViewportTool`은 `EditorViewportInteraction`에 `DrawElements(view, out)`(그리기)와 `OnKeyEvent(key)`(카메라 조작이 쓰지 않은 키 — 처리했으면 참)를 더한 것이다. 카메라보다 먼저 받을 키는 물려받은 `OnKey`로 받는다(Rocks Strata 51.5절). 누름은 K·L 조명 끌기, 도구, 카메라 순서로 받는다. 빌린 포인터이고 도구가 부서지기 전에 null로 푼다. 도구가 누름을 받은 채 풀리면 그 누름을 잃었다고 알린다. 도구가 없으면 지금과 같다. MX5b의 섹션 클릭도 같은 자리를 쓴다.
2. **그릴 자료**(`ClothPaintMesh`). 고른 천 LOD의 시뮬레이션 메시 위치·index·이웃과 고른 마스크 값의 사본이다. 문서 revision이나 고른 천·LOD·마스크가 바뀌면 다시 읽는다. 위치는 시뮬레이션 메시 값 그대로다. 미리보기가 기준 자세라 skin한 값과 같기 때문이다(13.2절). 미리보기가 다른 자세를 보이게 되면 그때 skin한다. 읽지 못하면 그리지 않고 Warning 한 번이다.
3. **언제 그리나.** 칠하기가 켜져 있고(`IsClothPaintActive`) 고른 마스크가 있을 때다. UE는 고른 천만 있으면 마스크가 없어도 화면을 바꾸지만 값이 없어 아무것도 그리지 않는다(D 1377행).
4. **값 색 메시**(D 1396–1443행).
   - 색: 값이 0이면 magenta(255, 0, 255), 아니면 흰색 × (자른 값 − 최소) / (최대 − 최소)를 sRGB 8비트로 바꾼 것이다. 범위는 14.6절 7이다. 최대가 최소 이하면 비율은 0이다(UE는 0으로 나눈다).
   - 면과 와이어프레임을 함께 그린다. 와이어프레임은 두께 1픽셀 선이고 변은 한 번씩만 그린다. 색은 선형 값으로 0.28 − 0.2 × 면 색이다(UE 엔진 머티리얼 `ClothOpaqueMaterial_WF`·`ClothMaterial_WF`: (1 − 정점 색 + 0.4) × 0.2). 그래서 밝은 면 위에서는 어둡고 어두운 면 위에서는 밝다. 단순 요소의 선은 한 색이라, 두 끝의 색이 다른 변은 가운데에서 나눈다. 선은 면과 같은 깊이라 시점 쪽으로 조금 당긴다(거리의 1/2000, 직교는 보이는 폭의 1/2000).
   - Flip Normal은 앞뒤를 바꾼다. Cull Backface는 시점을 등진 면을 뺀다. 와이어프레임은 늘 등진 면의 변을 뺀다. UE도 Cull Backface나 반투명이면 그렇다(D 1569행). 기본값(양면·불투명)에서는 빼지 않지만, 뒤에서 보면 선이 면 뒤에 있어 보이지 않는다. 두 면이 쓰는 변은 하나라도 앞면이면 그린다.
   - Opacity는 면과 선의 알파다. 반투명이어도 천의 맨 앞 면만 장면과 섞인다. 0이면 그리지 않는다.
   - 앞 깊이 그룹이고 자기끼리 가린다(렌더러 39.5f절). 장면에 가려진 부분은 편집 합성의 dither로 어둡게 보인다.
5. **브러시 표시**(I `RenderInteractorWidget`). Brush와 Smooth, 그리고 Use Regular Brush를 켠 Gradient다. 포인터 아래에 시뮬레이션 메시가 있을 때만 그린다. 모두 앞 깊이 그룹이고 천에 가려지지 않는다: 화면 자리를 그대로 두고 가까운 평면 바로 뒤로 당긴다(`ClothPaintEye::InFront`). 접힌 천 뒤에 있어도 보인다(UE와 다른 점 4).
   - 중심은 교점 + 법선 × 0.15 cm다. 축은 `math::FindBestAxisVectors(법선)`이다.
   - 바깥 원: 반지름 Radius, 선 128개, 색 (0.3, 1, 0.3), 칠하는 중 (1, 1, 0.3). 안쪽 원: 반지름 Radius × Falloff, 색 (0.1, 0.5, 0.1), 칠하는 중 (0.5, 0.5, 0.1). 법선 선: 길이 Radius × 0.35, 색 (0.3, 1, 0.3). 색은 선형이고 sRGB로 바꿔 넣는다.
   - 칠하기를 시작하고 0.2초 동안 작은 원을 더 그린다. a = 지난 시간 / 0.2(Ctrl이면 1 − a — I 42행, 칠하기의 지우기 키 Shift와 다르다), 반지름 = Radius × a², 색은 회색 0.1 + 0.4a다.
   - 반지름 안의 정점마다 점을 찍는다. 크기는 Vertex Preview Size, 색은 흰색이다(P 61행).
6. **도구의 점**(T `Render`).
   - 모두 브러시처럼 앞 깊이 그룹이고 천에 가려지지 않는다. UE는 고른 정점을 장면 깊이 그룹에 넣는다(다른 점 4).
   - Gradient: 고른 시작 정점은 초록, 끝 정점은 빨강이다. 포인터 아래에서 고를 정점은 지금 고르는 쪽의 색이다. Use Regular Brush면 반지름 안 전부, 아니면 반지름 2 안의 가장 가까운 하나다.
   - Fill: 반지름 20 안의 가장 가까운 정점 하나를 초록으로 찍는다.
7. **섹션 숨기기**(MX6c2, P 71·300·357행). 칠하는 동안 고른 천이 묶인 섹션을 어느 LOD에서도 그리지 않는다. 칠하기를 끄거나, 천을 바꾸거나, H를 누르는 동안은 다시 보인다. 값 색 메시를 그리는 동안만이다: 고른 마스크가 없으면 원래 모습이 보인다(UE는 천만 고르면 섹션을 숨겨 그 자리가 빈다).
   - 묶임은 문서의 `sourceLods[LOD].clothBindings`에서 읽는다. 저장 전에 바꾼 묶임도 바로 따라온다. 섹션 번호는 천을 고쳐도 바뀌지 않으므로 미리보기가 아직 앞 판을 그려도 맞는다.
   - `MeshPreview`가 프레임마다 지금 그리는 LOD로 묻고(`SetHiddenSections`), 바뀌었으면 섹션 상태(MXD34 — `SetEditorSections`)로 주고 다시 그리기를 요청한다.
8. **다시 그리기.** 칠하기가 켜진 동안 그릴 때마다 다음 그리기를 요청한다(UE `SetRealtimeViewport(true)`). 포인터·값·설정·선택이 언제 바뀌어도 따라간다. 끌 때 한 번 더 그려 천을 지운다.
9. **자리.** `Clothing/Paint/`다. `ClothPaintDraw`(순수 함수: 자료·보기 설정·view → 단순 요소), `ClothPaintEye`(당긴 자리), `ClothPaintScene`(도구와 포인터에 따라 무엇을 그릴지), `ClothPaintMesh`(14.8절과 함께 쓴다), `ClothPaintViewportTool`(도구 연결점 구현 — 창이 하나 갖는다).
10. **시험.** 색(0, 최소 아래, 최대 위, 가운데, 범위 0), Flip Normal·Cull Backface의 면 수, 와이어프레임 변 수와 등진 변 빼기, Opacity의 알파와 0, 브러시 원 셋의 자리·색·칠하는 중 색, 처음 0.2초 원, 도구별 점, 포인터가 빗나가면 메시만, 마스크가 없으면 없음, 문서 바뀜 뒤 다시 읽기. 변은 가운데에서 나뉨과 함께 쓰는 변, 당긴 점의 화면 자리(원근·직교), 할당 실패. 숨긴 섹션은 고른 천·LOD·켜짐을 따라간다. 도구 연결점은 K·L이 먼저, 누름 잃음, 키 차례, 풀린 뒤 조용함을 본다. self-test는 미리보기에 보이는 기둥에 치마 천을 더하고, 칠하기를 켠 창에서 포인터를 천 위에 둔 채 `SkeletalMeshClothPaintMesh.ppm`을 캡처한 뒤 되돌린다.

UE와 다른 점:

1. 값 색은 tone map을 거치지 않는다. UE는 장면 안 머티리얼이라 노출에 따라 밝기가 달라진다. Rocks는 View Max가 늘 흰색이다.
2. J 키(숨은 정점 보기)는 넣지 않는다. UE는 상태만 바꾸고 그 값을 그리기에 쓰지 않는다(P 494행 — 지역 변수에만 넣는다).
3. Opacity가 1보다 작아도 천의 뒤 면은 비치지 않는다. UE는 정렬하지 않은 반투명 면을 모두 섞어 순서에 따라 색이 달라진다.
4. 브러시와 정점 점은 천의 어느 면에도 가려지지 않는다. UE는 깊이 그룹만 정하므로 불투명 천에서는 접힌 자리의 점이 가려질 수 있다. 칠할 정점을 모두 보이게 한 것이다.
5. 직교 view를 끌어 옮기는 동안 브러시는 누른 자리에 머문다(viewport가 끄는 동안 hover를 보내지 않는다). 떼고 움직이면 따라온다. 직교 view에서는 칠하지 않는다.

## 14.8 MX6d — viewport 입력

M = `ED/MeshPaint/Private/IMeshPaintMode.cpp`다.

| 단계 | 내용 | 선행 |
|---|---|---|
| MX6d1 | 획과 Gradient의 핵심 `ClothPainter`(화면도 입력도 모른다), 마스크 값 쓰기 `SetMaskValues` | MX6b |
| MX6d2 | viewport 누름·흐름·단축키·H 키·Gradient 적용을 `ClothPaintViewportTool`이 `ClothPainter`로 잇기 | MX6c1, MX6d1 |
| MX6d3 | "Cloth Value" 글(아래 8) | MX6d2 |

1. **칠하기 누름**(M 199–320행). 원근 view에서 Alt 없이 왼쪽만 누르고 교점이 있으면 도구가 받는다. 교점이 없으면 카메라가 받는다. 직교 view에서는 칠하지 않는다. 획 중에 오른쪽 단추나 Alt를 누르거나, capture를 잃거나, 칠하기를 끄면 거기까지 칠한 것을 쓰고 획이 끝난다. 가운데 단추는 삼키기만 한다. 다른 단추의 누름은 viewport 입력 hook의 `OnOtherButtonDown`으로 안다. 창이 닫히는 중이면 획을 쓰지 않고 버린다.
2. **한 획.** 누를 때 마스크 값을 옮겨 두고(`ClothPainter`) 누를 때부터 뗄 때까지 그 사본을 고친다. 화면은 사본을 보인다. 뗄 때 `EditFields` 한 번(`ClothEditing::SetMaskValues` — 제목 "Painting Cloth Property Values")으로 쓴다. 값이 그대로면 기록하지 않는다. 쓰지 못하거나 할당에 실패하면 화면이 문서 값으로 돌아가고 실패를 알린다. 획 중에 문서가 바뀌거나(다른 창의 실행 취소 등) 마스크 선택이 바뀌면 그 획을 버린다. 뗄 때도 쓰기 전에 다시 맞춰 보므로 그 사이의 변경을 옛 값으로 덮지 않는다.
3. **흐름**(M 352–376행). Enable Brush Flow면 획 중에 장면을 그릴 때마다 지금 포인터 자리에서 한 번 칠한다. 멈춰 있어도 쌓인다. 포인터가 viewport 밖이면 칠하지 않는다. 끄면 누를 때 한 번만 칠한다(UE와 같다 — 끌어도 이어지지 않는다).
4. **도구.**
   - Brush: 반지름 안 정점에 `PaintClothVertices`. Shift도 같은 칠하기다(14.3절 4).
   - Smooth: 반지름 안 정점에 `SmoothClothVertices`(Smooth의 Strength).
   - Fill: 반지름 20 안의 가장 가까운 정점에서 `FillClothVertices`. 획 중에는 누를 때 한 번만 채운다. UE는 흐름이 켜져 있으면 그릴 때마다 다시 채우고, 끌면 지나는 곳을 모두 채운다. 스펙 3장 MXC9대로 클릭 한 번이 획 하나다.
   - Gradient: 정점을 고를 뿐 값을 쓰지 않는다. 반지름 안 정점(Use Regular Brush) 또는 반지름 2 안의 하나를 지금 쪽 목록에 넣고 다른 쪽에서 뺀다. Shift면 지금 쪽에서 뺀다. Ctrl을 누르는 동안은 끝 정점, 아니면 시작 정점이다. 기록하지 않는다.
5. **Gradient 적용.** Enter(명령 "Apply gradient" — "Apply the gradient when the clothing paint gradient tool is active.")다. Gradient 도구이고 두 목록이 비지 않았을 때 켜진다. `ApplyClothGradient`를 `EditFields` 한 번으로 쓴다(제목 "Apply gradient"). 쓴 뒤에는 두 목록을 비우고(UE `ClothPaintTools.cpp` 436–437행), 쓰지 못하면 남긴다. 도구·천·LOD·마스크를 바꾸거나 정점 수가 달라져도 비운다. 획을 버려도 그 획에서 고른 정점은 남는다(고르는 즉시 목록에 든다).
6. **브러시 단축키**(`MeshPainterCommands`). `[`·`]` 반지름 × (1 ∓ 0.05), Ctrl+`[`·`]` 세기 ∓ 0.02, Ctrl+Shift+`[`·`]` 감쇠 ∓ 0.02다. 누르고 있으면 되풀이한다. 설정 칸의 범위로 자르고 14.6절 5의 세션으로 고친다(`StepClothBrush` — 걸음 하나가 설정 기록의 실행 취소 하나, 끝 값에서는 기록 없음). 획 중에도 된다. 명령은 스킨 메시 편집기 명령 셋에 있어 사용자가 키를 바꿀 수 있다. 분류는 "Mesh Painter"이고 "Apply gradient"는 "Cloth Painter"다. 동작은 viewport가 초점을 가졌을 때만 이어진다. 설정을 고칠 수 없으면 키를 받지 않는다. 명령 이름은 UE와 같다("Increase Brush Radius", "Decrease Brush Size" 등).
7. **키.** H를 누르는 동안은 값 메시와 브러시를 감추고 섹션을 보인다. 그동안 천은 시뮬레이션한다(15.5절 3). viewport가 초점을 잃으면 놓은 것으로 본다. 획 중의 Ctrl·Shift·다른 단추는 카메라로 가지 않는다. 획 중에 Ctrl과 함께 누른 키는 위 단축키가 아니면 모두 먹고 아무 일도 하지 않는다(UE와 같다 — 실행 취소, 저장 등). H를 누르는 동안의 왼쪽 누름은 카메라가 받고, 이미 시작한 획은 이어지되 칠하지 않는다. 처음 0.2초 원의 시간은 UI 프레임 시각으로 잰다.
8. **"Cloth Value" 글**(P 420–491행). viewport 왼쪽 위 글로 보인다. 포인터 아래 반지름 50 안의 가장 가까운 정점 값을 소수 셋째 자리까지 "Cloth Value: {0}"으로, 없으면 "Cloth Value: N/A"로 쓴다. 칠하기가 켜진 동안만 있다. 값은 그릴 때마다 읽으므로 획 중에는 방금 칠한 값이고, H를 누르는 동안에도 보인다(UE). 글은 스킨 메시 viewport의 글 층(`SkeletalMeshOverlay` — 17.5절 11)의 첫 줄이다. 칠하기 도구는 값만 알리고(`ClothValueTool::HoverValue`), 그 도구를 품은 `SkeletalMeshViewTool`이 글을 켜고 끈다.
9. **시험.** 도구마다 획의 값과 undo 하나, 값이 그대로인 획은 기록 없음, 흐름 켬(그릴 때마다)·끔(한 번), 멈춘 채 쌓임, viewport 밖, Shift, Gradient 고르기·Ctrl·Enter·켜짐 조건·목록 비우기, 획 중 capture 잃음·문서 바뀜·선택 바뀜, 직교 view와 Alt는 카메라, 교점 없는 누름은 카메라, 단축키 여섯과 범위, H, 글(값·N/A·소수 자리). self-test는 한 획을 칠하고 되돌린다.

UE와 다른 점:

1. 획 중에 오른쪽 단추를 눌러 획이 끝나면, 왼쪽을 뗐다가 다시 눌러야 이어 칠한다. UE는 오른쪽을 떼는 순간 새 획을 시작한다.
2. "Apply gradient"의 분류 이름은 "Cloth Painter"다. UE 이름 "Cloth Painter - Fill Tool"은 다른 도구의 이름을 잘못 쓴 것이다.
