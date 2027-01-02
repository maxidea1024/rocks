# 7. Edit Skin Weights: 고른 정점의 가중치 (MM5c)

정점, 모서리, 면을 골라 그 정점들의 가중치를 한 번에 고친다. 예: 손목 고리를 Shift+두 번 누르기로 모두 고르고 Average를 눌러 고리 전체가 똑같이 돌게 한다. 왼팔을 고친 뒤 정점을 모두 고르고 Mirror로 오른팔에 옮긴다. UE `USkinWeightsPaintTool`, `SkinWeightDetailCustomization.cpp`, `UPolygonSelectionMechanic`, `FGroupTopologySelector`에서 확인한 것이다.

[6장](06-EditSkinWeights.ko.md)의 도구에 더한다. 본 잠그기, Isolate Selected, 프로필, 다른 메시에서 옮기기는 MM5d다.

## 7.1 화면

패널 맨 위에 "Weight Editing Mode" 묶음이 생긴다. 막대는 Brush, Mesh, Bones이고 기본은 Brush다.

| 방식 | 패널 | viewport의 왼쪽 단추 |
|---|---|---|
| Brush | Brush 묶음(6.1절) | 칠한다 |
| Mesh | Edit Selection, Edit Weights 묶음 | 요소를 고른다 |
| Bones | 없음 | 창의 것이다. 본을 고르고 기즈모로 돌려 변형을 본다 |

세 방식 모두 그 아래에 Mesh Display(6.1절)와 Mesh Element Display가 온다. 방식을 바꾸는 것은 설정을 고친 것이다(되돌릴 수 있고 지난번 값으로 남는다). 고른 것은 방식을 바꿔도 남는다.

**Edit Selection** (처음에는 접혀 있다)

| 행 | 내용 |
|---|---|
| 1 | 아이콘 단추 셋 Vertices, Edges, Faces. 하나만 켜진다. 기본 Faces |
| 2 | Grow, Shrink, Flood |
| 3 | Affected, Convert to Border |
| 4 | Influence Count 단추, 정수 1–24(기본 8) |

**Edit Weights** (처음에는 접혀 있다). 고른 정점이 없으면 맨 위에 "Select vertices on target mesh to edit weights..."를 보이고 나머지는 모두 꺼진다.

| 행 | 내용 |
|---|---|
| 1 | 막대 Add, Multiply와 숫자. Add는 −1–1에 기본 0, Multiply는 0–2에 기본 1. 끄는 동안 바로 바뀌고 놓으면 숫자가 기본으로 돌아간다 |
| 2 | Add 단추, 0–1(1) |
| 3 | Replace 단추, 0–1(1) |
| 4 | Average 단추, 0–1(1) |
| 5 | Relax 단추, 0–1(0.5) |
| 6 | 이름 "Mirror Plane"(폭의 40%), 막대 X, Y, Z(기본 X), 막대 "+ to -", "- to +"(기본 "+ to -") |
| 7 | Mirror 단추(폭 전체) |
| 8 | Normalize, Hammer |
| 9 | Prune 단추, 0–1(0.01) |
| 10 | Clamp 단추, 정수 1–24(8) |
| 11 | Copy, Paste |
| 12 | 본마다의 표(7.6절) |

**Mesh Element Display**: Show Polygroup Edges(켬), Polygroup Edge Color(220, 100, 220), Polygroup Edge Thickness(1.5).

칸의 여백은 세로 4, 가로 2다. 단추의 글은 가운데다. 글과 도움말은 UE와 같다. 숫자들은 설정 객체의 필드이고 2.5절대로 남는다. 이 묶음의 행은 고른 것이 바뀌어도 새로 만들지 않고 켜짐만 바꾼다. 표만 다시 채운다.

## 7.2 고르기

고른 것은 `MeshElementSelection`이 갖는다: 종류(정점, 모서리, 면)와 번호 집합이다. 패널의 단추가 정하는 것은 "누르면 무엇이 잡히는가"이고, 고른 것의 종류와 다를 수 있다(7.3절).

**누르기.** 5픽셀(논리)보다 적게 움직이고 떼면 클릭, 더 움직이면 네모 고르기다.

| 수정키 | 맞은 요소 |
|---|---|
| 없음 | 그것만 남는다. 빈 곳이면 모두 푼다 |
| Shift | 더한다 |
| Ctrl | 뺀다 |
| Shift+Ctrl | 뒤집는다 |

- 네모 고르기는 끄는 동안 바로 보인다. 같은 수정키 규칙을 끌기 전의 고른 것에 적용한다. 네모 안의 정점, 네모를 지나는 모서리, 네모가 만드는 절두체에 닿는 면이 잡힌다. 가려진 것도 잡힌다.
- Alt와 다른 단추는 카메라의 것이다.
- 맞힘은 화면에 보이는 자세로 센다. 정점과 모서리는 광선에서 보는 각이 1도×(시야각/90) 안이면 맞는다. 직교 시점에서는 화면 폭/90이다. 여럿이면 "광선에서 떨어진 거리 × 눈에서의 깊이"가 가장 작은 것이고, 면에 가려졌으면 다음 것을 본다. 면은 광선이 처음 만나는 것이다. 뒤를 보는 면도 맞고, 가리기도 한다.
- 직교 시점에서는 겹쳐 보이는 것을 함께 잡는다(UE Select Down Ray, Prefer Projected Element).
  - 정점: 맞은 정점 뒤에 한 줄로 선 정점을 모두 잡는다.
  - 모서리: 맞은 정점에서 시선과 나란히 뒤로 가는 모서리가 있으면 그것과, 한 줄로 선 정점들의 나란한 모서리를 잡는다. 없으면 맞은 모서리와, 그 모서리와 시선이 만드는 평면에 든 모서리를 모두 잡는다.
  - 면: 맞은 모서리에서 뒤로 가는, 옆으로 선 면이 있으면 그것과, 같은 평면에 든 면을 모두 잡는다. 없으면 광선이 처음 만나는 면이다.
- 고른 것이 있을 때 더하거나 빼면 단추가 아니라 고른 것의 종류가 잡힌다. 섞인 집합은 없다. 예: 단추가 Faces인데 Affected로 정점을 골랐으면 Shift는 정점을 더한다.
- 마우스를 올리면 잡힐 요소가 초록으로 보인다. 이미 골라진 것이면 보이지 않는다. 한 프레임에 한 번만 찾는다.

UE와 다른 점:

- UE의 정점은 허용 각 안에서 눈에 가장 가까운 하나만 본다. 촘촘한 메시에서는 포인터 바로 밑의 정점이 아니라 옆의 것이 잡히고, 그것이 가려졌으면 아무것도 잡히지 않는다. 우리는 모서리와 같은 잣대를 쓴다(MMD13).
- UE는 단추와 고른 것의 종류가 다르면 Shift와 Ctrl이 아무것도 잡지 못한다(MMD14).

**종류 바꾸기.** 단추를 그냥 누르면 고른 것을 푼다. Ctrl로 누르면 바꾼다. 고른 것의 실제 종류에서 바꾸므로, 켜진 단추를 Ctrl로 눌러도 종류가 다르면 바뀐다(UE는 켜진 단추의 종류로 여겨 아무 일도 하지 않는다).

| 에서 | 으로 | 규칙 |
|---|---|---|
| 정점 | 모서리, 면 | 꼭짓점이 모두 골라진 것만 |
| 모서리, 면 | 정점 | 꼭짓점 모두 |
| 모서리 | 면, 그 반대 | 정점을 거쳐서 |

**고리 고르기.** 정점 방식에서 Shift+두 번 누르기다. 앞서 누른(아직 골라진) 정점과 지금 누른 정점을 잇는 모서리가 면 묶음의 경계면 그 경계를 따라 고리 전체를 더한다. 둘레에 묶음이 정확히 넷인 정점에서는 맞은편 경계로 이어 가고, 그 밖의 갈림길과 메시의 가장자리에서 멈춘다. 모서리가 메시의 가장자리면 가장자리를 따라간다. 가장자리가 두 번 지나는 정점에서는 멈춘다. 잇는 모서리가 없거나 경계가 아니면 그 정점만 더한다.

앞서 누른 정점은 클릭으로만 정해진다. 네모, Affected와 되돌리기는 정하지 않는다. 두 번 누르기의 첫 클릭이 이미 정점을 고르므로 고리 하나가 되돌리기 둘이다(UE와 같다).

## 7.3 고른 것을 넓히고 좁히기

경계 정점은 고른 요소의 정점 가운데 메시의 가장자리에 있거나, 둘레에 고르지 않은 같은 종류의 요소가 있는 것이다.

| 명령 | 정점 | 모서리 | 면 |
|---|---|---|---|
| Grow | 경계 정점의 이웃을 더한다 | 경계 정점에 붙은 모서리를 더한다 | 경계 정점에 붙은 면을 더한다 |
| Shrink | 경계 정점을 뺀다 | 경계 정점에 붙은 모서리를 뺀다 | 경계 정점에 붙은 면을 뺀다 |
| Flood | 모서리로 이어진 정점 모두 | 정점을 나눠 쓰며 이어진 모서리 모두 | 모서리를 나눠 쓰며 이어진 면 모두 |
| Convert to Border | 경계 정점만 남긴다 | 〃 | 〃 |

- **Affected**: 창에서 고른 본들(여럿일 수 있다)의 가중치가 1/65535 이상인 정점이다. 수정키가 없으면 그것만 남기고, Shift는 더한다. Ctrl은 이미 모두 골라져 있으면 빼고 아니면 더한다. 더하거나 빼기 전에 고른 모서리와 면을 정점으로 바꾼다(UE는 버린다). 고른 본이 없으면 아무 일도 없다(UE는 모두 푼다).
- **Influence Count**: 본이 N개 이상인 정점이다.
- 경계, Affected, Influence Count의 결과는 정점이다. 단추의 종류는 그대로다(UE와 같다).

UE와 다른 점: UE의 Influence Count는 가중치가 0이 된 뒤 기억만 남은 본도 센다(6.4절). 화면에 없는 값을 세는 결함이라 우리는 0보다 큰 것만 센다.

## 7.4 가중치를 고치는 명령

고른 정점은 고른 요소의 꼭짓점 모두다. 6.4절의 나누는 규칙과 나머지 본을 그대로 쓴다. 값은 명령을 시작할 때의 가중치에서 센다. 명령 하나가 되돌리기 하나다.

정점이 **가진 본**은 가중치가 0이 되어 기억만 남은 것까지다(6.4절). 표와 그 평균, Prune은 가진 본을 본다. 그래야 0으로 끈 행이 사라지지 않고, 기억도 지울 수 있다. Average, Copy, Hammer, Mirror가 옮기는 것은 0보다 큰 것뿐이다.

| 명령 | 대상 본 | 새 값 | 되돌리기의 이름 |
|---|---|---|---|
| 숫자 끌기 | 지금 본 | Add는 v + x, Multiply는 v·x. 끌기를 시작한 값에서 센다 | Flood weights on vertices. |
| Add | 지금 본 | v + x | Edit skin weights directly. |
| Replace | 지금 본 | x | 〃 |
| Relax | 모두 | 이웃 평균으로 x만큼 다섯 번 거듭한다 | 〃 |
| Average | 모두 | 고른 정점의 평균으로 x만큼 간다 | Average skin weights. |
| Normalize | 모두 | 합을 1로 맞춘다 | Normalize skin weights. |
| Hammer | 모두 | 고르지 않은 가장 가까운 정점의 값을 베낀다 | Hammer skin weights. |
| Prune | 모두 | x보다 작은 본을 빼고 나머지를 맞춘다 | Prune skin weights. |
| Clamp | 모두 | 큰 것 N개만 남기고 맞춘다 | Clamped influences. |

- 지금 본이 없으면 위 세 명령은 하지 않고 "Select a bone to edit its weights."를 알린다.
- 숫자 칸에 쳐 넣은 값은 한 번 적용하고 기본으로 돌아간다(UE는 돌아가지 않아, 같은 값을 다시 쳐도 적용되지 않는다). 끌기는 제스처 하나다.
- Average: 본마다 더해 12개로 줄이고 맞춘 것이 평균이다. 정점마다 자기 값에서 세기만큼 간다. 평균에 없는 본은 세기가 1이면 0으로 남아 기억된다.
- Hammer: 고른 정점들의 바로 바깥 이웃에서, 기준 자세의 모서리를 따라간 거리가 가장 가까운 것이다. 바깥 이웃이 없으면(떨어진 조각을 통째로 골랐으면) 그 정점은 그대로다.
- Normalize: 도구가 든 가중치의 합은 늘 1이라(6.4절) 바뀌는 것이 없다. UE에 있는 단추이고 누르면 "The selected vertices are already normalized."를 알린다.
- Prune과 Clamp에서 뺀 본은 기억에서도 빠져, 다음에 나눌 때 가중치를 받지 않는다. 모두 빠지면 루트가 1이다. 남은 본이 모두 0이면 고르게 나눈다.
- Hammer, Mirror, Paste는 값을 통째로 바꾸므로 앞의 기억을 잊는다.
- 메시에 넣는 16비트 값과 가진 본이 모두 그대로면 바뀐 것이 아니다. 되돌리기를 남기지 않는다.

계산은 `MeshOperations`의 순수 함수 `MeshWeightEdits`다. 정점 목록과 `EditedBoneWeights` 배열을 받는다.

## 7.5 거울

기준 자세에서 축의 평면 건너편으로 옮긴다. 방향이 "+ to -"면 대상은 좌표가 0보다 작은 정점이다. 평면 위의 정점은 대상이 아니다.

1. 대상마다 건너편 자리에서 14cm 안의 가장 가까운 정점이 짝이다. 같은 거리면 번호가 작은 것이다. 그것이 대상 쪽에 있거나 없으면 짝이 없다.
2. 고쳐지는 것은 고른 대상과, 짝이 고른 소스인 대상 모두다. 그래서 어느 쪽을 골라도 된다. UE는 한 소스를 함께 쓰는 대상 가운데 처음 하나만 고쳐 경계에 옛 값이 남는다(MMD15).
3. 짝의 가중치를 본마다 거울 본으로 바꿔 통째로 넣는다. 두 본이 한 본으로 가면 더한다. 12개로 줄이고 맞춘다.
4. 모든 짝의 값을 먼저 읽고 나서 쓴다. 짝이 없는 정점은 그대로다. N은 고른 대상 가운데 짝이 없는 것의 수이고, 0보다 크면 "{N} vertices have no mirrored vertex and were not changed."를 알린다.

**거울 본.** 이름을 먼저 본다. 아래 차례로 처음 맞은 규칙만 쓴다. 대소문자를 가린다.

1. 앞: `r_`↔`l_`, `R_`↔`L_`.
2. 뒤: `_l`↔`_r`, `_R`↔`_L`.
3. 앞: `right`↔`left`, `Right`↔`Left`.
4. 뒤: 3과 같다.
5. 가운데: `_l_`↔`_r_`, `_L_`↔`_R_`, `_left_`↔`_right_`, `_Left_`↔`_Right_`. 예: `thigh_l_twist`.
6. `spine`, `root`, `pelvis`, `neck`, `head`(첫 글자는 대문자도)로 시작하거나 `ik_hand_gun`이면 자기다.

맞은 규칙이 없거나 바꾼 이름의 본이 없으면 자리로 찾는다. 기준 자세에서 본의 자리를 건너편으로 옮겨 2cm 안에 본이 둘 이상이면 이름이 가장 비슷한 것, 아니면 가장 가까운 것이다. 비슷함은 소문자로 바꾼 이름의 1 − 편집 거리/(두 길이의 합)이고, 같으면 번호가 작은 것이다.

되돌리기의 이름은 "Mirror skin weights."다. 본의 짝은 `MeshOperations`의 `FindMirroredBone`이 찾는다.

## 7.6 본마다의 표

고른 정점이 가진 본(7.4절)을 본 번호 차례(뿌리에서 잎으로)로 보인다. 열은 Bone, "Weight (Average)", Prune(폭 60)이다. 고른 것이 없으면 숨는다.

- Weight는 그 본을 가진 고른 정점들만의 평균이다. 가중치가 0인 것도 센다. 0–1로 끌거나 친다.
- 친 값은 고른 정점 모두에서 그 본의 가중치를 그 값으로 바꾼다("Edit skin weights directly.").
- 끌면 서로의 차이를 지키며 간다. 시작 평균 a에서 b로 끌 때, b가 a보다 크면 정점마다 1 쪽으로 (b − a)/(1 − a)만큼, 작으면 0 쪽으로 (a − b)/a만큼 간다. a가 1인데 더 크게 끌면 그대로다(UE는 0으로 나눈다). 끄는 동안 칸은 끄는 값을 보인다. 이름은 "Scale weights on vertices."다.
- Prune 단추는 그 본을 고른 정점에서 뺀다("Prune skin weights.").
- 행을 누르면 그 본이 창의 지금 본이 되고 본 목록이 그리로 간다.
- 고른 것이나 가중치가 바뀌면 다시 채운다. 남는 본의 행은 그대로 둔다. 끄는 중인 칸이 사라지지 않는다.

## 7.7 복사와 붙여 넣기

Copy는 고른 정점의 평균(Average와 같은 셈)을 클립보드에 글로 쓴다. `ROCKS_VERTEX_WEIGHTS:` 뒤에 JSON이 온다: `[{"BoneName":"hand_l","Weight":0.75}, …]`. Paste는 본 이름으로 찾아 12개로 줄이고 맞춰 고른 정점 모두에 통째로 넣는다("Paste skin weights.").

| 때 | 알림 |
|---|---|
| 복사함 | Copied weights to clipboard. |
| 붙임 | Pasted weights. |
| 머리 글이 다름 | Failed to paste vertex weights from clipboard. Expected header not found. |
| 읽을 수 없는 JSON | Found improperly formatted data while pasting weights from clipboard. Expected array of (BoneName,Weight) pairs. |
| 쓸 수 있는 본이 없거나 모두 0 | No weights were loaded from the clipboard. Paste aborted. |
| 없는 본이 섞임 | 그 본을 빼고 붙인다. "Pasted weights. {N} bones are not in this skeleton." |

음수, 무한, NaN인 가중치는 읽을 수 없는 것으로 친다. 같은 본이 두 번 나오면 뒤의 것이다. UE는 없는 본이 섞였을 때 수를 로그에만 적는다.

## 7.8 그리기

| 무엇 | 모양 |
|---|---|
| 정점(정점 방식에서 모두) | 보라 (0.78, 0, 0.78), 5픽셀 점 |
| 모서리(모서리 방식에서 모두) | 빨강 (1, 0, 0), 굵기 1 |
| 고른 정점 | 노랑 (1, 1, 0), 5픽셀 점 |
| 고른 모서리 | UE `LinearColors::Gold3f`, 굵기 1. 직교 시점에서는 두 끝에 고른 정점의 점 |
| 고른 면 | 주황 (0.886, 0.672, 0.473). 시점에서 비춘 음영 |
| 올린 정점, 모서리 | 초록 (0, 1, 0), 굵기 4. 정점은 반지름이 0.5도인 원. 직교 시점에서는 모서리의 두 끝에 파랑 10픽셀 점 |
| 올린 면 | 초록으로 채운다 |
| 네모 | 흰 점선. 시점 앞에 놓은 선으로 늘 맨 앞에 그린다 |
| 면 묶음의 경계선 | 설정의 색과 굵기. 세 방식 모두 |

- 요소는 Brush와 Mesh에서 보인다. Brush에서는 고른 것을 보며 칠하기 위해서다(UE와 같다). 고르는 것은 Mesh에서만 한다.
- 고르지 않은 정점과 모서리, 고른 면과 올린 면은 다른 면 뒤에 있으면 가린다. 고른 정점과 모서리, 올린 정점과 모서리는 메시 위에 비쳐 보인다(UE와 같다). 자기 면과 겹쳐 깜빡이지 않도록 선은 깊이를 당기고, 점과 면은 시점 쪽으로 거리의 0.001만큼 옮겨 그린다.
- 우리 단순 요소에는 빛을 받는 머티리얼이 없다. 고른 면은 꼭짓점 색에 음영을 넣고, 뒤를 보는 면은 그리지 않는다.
- 경계선의 목록은 메시를 보일 때 한 번 만든다. 보이는 모서리의 점은 자리가 바뀐 프레임에만 다시 읽는다.
- F는 Mesh에서 고른 정점에, Brush에서 마지막 붓 자리에 카메라를 맞춘다. 없으면 고른 본이다.

## 7.9 코드

`MeshOperations`(공개, 시험 대상):

- `MeshElementSelection`: 종류와 집합. 더하기, 빼기, 뒤집기, 7.3절의 셋, 경계, 종류 바꾸기, 정점 모으기.
- `MeshElementPicker`: `MeshBrushSurface`의 트리로 광선 둘레의 삼각형을 모아 7.2절대로 맞히고, 네모로 고른다. `MeshBrushSurface`에 양면을 맞히는 `Trace`와 광선 둘레를 모으는 `CollectNearRay`를 더한다.

- `MeshGroupEdges`: 삼각형 묶음 층 0의 경계 모서리와 고리.
- `MeshWeightEdits`, `MeshWeightMirror`, `FindMirroredBone`.

`MeshModelingTools`:

- `EditSkinWeightsTool`은 누름을 방식에 따라 나눈다. 고르기는 새 class `SkinWeightSelector`(고른 것, 올린 것, 네모, 그리기)가 맡는다. 도구는 명령을 이어 준다.
- 패널은 공개 인터페이스 `EditSkinWeightsActions`로 도구를 부른다(Grow, Mirror, 평균 읽기 등). 설정 객체의 네이티브 필드가 그것을 가리킨다. 도구가 `Start`에서 채우고 소멸자에서 비운다. `Finish`가 실패하면 도구가 켜진 채 남으므로 거기서는 비우지 않는다. 도구가 끝나는 중이면 부른 것은 아무 일도 하지 않는다.
- Shift로 Relax, `[`와 `]`, B 끌기, 붓의 그림과 포인터 옆의 글은 Brush에서만 통한다. 방식이 바뀌면 열린 키 제스처를 닫고 Shift와 B를 뗀 것으로 친다. 알림은 방식의 것으로 바뀐다.
- Mesh에서 도구는 왼쪽 누름을 모두 먹고 5픽셀과 네모를 스스로 센다. 창의 네모 고르기는 놓을 때만 결과를 주기 때문이다.
- 패널은 `EditSkinWeightsActions::Revision()`이 커지면 켜짐과 표를 맞춘다.
- 끌기로 연 제스처를 세션이 닫으면(초점을 잃음, 저장, 도구를 끝냄) 도구는 `MeshTool::OnGestureLost`에서 그때까지 바꾼 것을 기록한다. 도구가 스스로 닫을 때는 불리지 않는다.

`MeshModelingEditor`의 `Toolbox`(비공개):

- `EditSkinWeightsLayout`: 방식의 막대와 방식마다의 묶음. `EditSelectedWeightsRows`를 갖는다.
- `EditSelectedWeightsRows`: Edit Selection과 Edit Weights의 행. 행마다의 단추와 숫자는 `EditSelectedWeightsLook.h`의 표가 정하고, 글은 `EditSelectedWeightsText.h`에 있다.
- `SkinWeightTable`, `SkinWeightTableRow`: 본마다의 표. 행의 키가 본이라 값이 바뀌어도 같은 행이 남는다.
- `SkinWeightPanelLink`: 설정을 읽고 되돌릴 수 있게 고치며 도구의 명령을 찾는다. `SkinWeightControls`: 막대, 단추, 숫자 칸을 만든다.

Flood의 숫자 칸에 쳐 넣은 값은 끌기 한 번으로 적용하고, 칸은 중립값(Add 0, Multiply 1)으로 돌아간다.

`MeshTool`과 창에 더하는 것:

```cpp
// MeshTool. 거짓이면 창이 본을 고르고 기즈모로 움직인다. 도구는 누름을 받지 않는다.
virtual bool BlocksPicking() const noexcept { return true; }
// MeshTool. F가 맞출 범위다. 없으면 창이 정한다.
virtual Optional<Box3d> FocusBounds() const noexcept { return {}; }
// MeshToolHost, MeshToolContext. 창에서 고른 본들의 번호다.
virtual Result<void> ReadSelectedBones(Array<uint32>& bones) const noexcept;
// 지금 본을 바꾼다. 본 목록이 그 본으로 간다.
virtual void SelectBone(uint32 bone) noexcept;
virtual Result<void> ReadClipboardText(String& text) noexcept;
virtual Result<void> WriteClipboardText(StringView text) noexcept;
// MeshToolContext. 열거 값인 설정을 고친다. 실수의 것과 규칙이 같다.
template <class Enum>
Result<void> EditSetting(StringView field, Enum value, StringView title) noexcept;
// EditorViewportPointer. 같은 자리를 잇달아 누른 횟수다. 두 번째 누름이면 2다.
uint32 clickCount = 1;
```

- `MeshToolSession::BlocksPicking()`은 켜진 도구에 묻고, 도구가 끝나는 중이면 늘 참이다.
- F: 창은 먼저 `EditorPreviewViewportTool::FocusBounds`로 확장에 묻는다. 없으면 지금처럼 고른 본, 그다음 메시 전체다.

Bones에서 본을 돌리면 창이 자세의 되돌리기를 문서 기록부에 남긴다. 그것은 도구의 단계가 아니므로 도구를 끝내거나 취소해도 남는다. 소켓은 도구가 켜진 동안 고칠 수 없다(4.1절).

## 7.10 되돌리기

고르기도 되돌릴 수 있다. 앞뒤의 종류와 번호를 담는다. 네모 하나, 누름 하나가 단계 하나이고, 고른 것이 그대로면 남기지 않는다. 이름은 "Selection", "Grow Selection", "Shrink Selection", "Flood Selection", "Select Border", "Select Affected", "Select by Influence Count"다. 종류 바꾸기는 단추의 값과 고른 것을 제스처로 단계 하나에 묶는다("Selection"). 되돌리면 둘 다 돌아간다.

고르기만 한 것은 바뀐 것이 아니다. 가중치가 그대로면 수락할 수 없다.

패널의 명령은 누름이나 다른 제스처가 열려 있으면 하지 않는다. 기록하지 못하면 가중치를 앞값으로 돌리고 알린다(6.7절).

## 7.11 시험

- 고른 것: 더하기, 빼기, 뒤집기. 격자에서 종류마다 Grow, Shrink, Flood, 경계를 손으로 센 것과 견줌. 메시의 가장자리. 떨어진 조각. 종류 바꾸기 여섯 방향.
- 고리: 상자의 면 묶음, 원기둥의 옆 고리, 갈림길에서 멈춤, 가장자리 고리, 두 번 지나는 정점.
- 맞히기: 정점, 모서리, 면을 원근과 직교에서. 허용 각의 안팎. 가려진 정점. 겹친 둘 중 가까운 것. 직교에서 한 줄로 선 정점, 시선과 나란한 모서리, 옆으로 선 면. 옮긴 자세. 네모: 걸친 모서리, 네모보다 큰 면, 시점 뒤의 정점.
- 명령: 표의 값을 손으로 센 것과 견줌. 세기 0과 1. 12칸이 찬 정점, 빈 정점. Prune 뒤에 기억이 없음. Average 뒤에 기억이 남음. Hammer에서 바깥 이웃이 없는 조각. 바뀐 것이 없으면 되돌리기가 없음.
- 거울: 세 축과 두 방향, 평면 위의 정점, 소스 쪽을 고름, 짝 없음, 두 본이 한 본으로. 거울 본의 이름 규칙마다, 이름이 없어 자리로 찾음, 같은 거리의 둘.
- 표: 평균, 끌기의 비율, a가 0과 1, 끄는 중에 남는 행, 행을 눌러 본 바꾸기.
- 클립보드: 오가기, 표의 오류마다. 시험은 사용자의 클립보드를 쓰지 않는다.
- 도구: 방식마다 누름이 가는 곳. Bones에서 창의 기즈모가 누름을 받음. 네모를 끌다가 누름을 잃음. 고르기의 되돌리기. 숫자 끌기가 되돌리기 하나. 끄는 중의 되돌리기는 Busy. 고르기만 하고 수락할 수 없음. 획 중에 누른 명령.
- 패널: 방식에 따른 묶음, 고른 것이 없을 때 꺼짐, 표의 행.
- 화면: self-test가 면을 고른 장면과 정점을 고른 장면을 찍는다. UE 화면과 견준다.
- 속도: 정점 5만 개에서 올린 요소 찾기, 네모 한 번, 모서리 모두 그리기의 시간을 재서 여기에 적는다. 목표는 저마다 8ms 안이다.
