# 16장. 정적 메시의 충돌·소켓 편집(MX8) 세부

상위: [메시 편집기](README.ko.md). 결정은 [2장](02-EditorFrame.ko.md) MXD3·MXD5다. 이 장은 단계를 나누고 함수와 화면을 정한다. UE 근거의 파일은 따로 적지 않으면 `ED/StaticMeshEditor/Private`에 있다.

## 16.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX8a | 충돌 함수(16.2절): 상자·구·캡슐·k-DOP 맞추기, convex 삼각형, 형상 고치기 | 없음 |
| MX8b | 오목한 메시를 convex 여러 개로 나누기(16.3절): V-HACD 모듈과 비동기 실행 | MX8a |
| MX8c | 고른 형상 상태, Collision 메뉴와 툴바 콤보, Convex Decomposition 탭(16.4절) | MX8a·MX8b |
| MX8d | Socket Manager 탭과 소켓 명령(16.5절) | MX8c의 고른 것 상태 |
| MX8e | viewport 그리기와 Show 토글, 클릭으로 고르기, 화면 글, UV 보기(16.6절) | MX8c·MX8d |
| MX8f | gizmo로 옮기기·돌리기·크기 바꾸기(16.7절) | MX8e |

뒤로 미루는 것은 셋이다. 기반이 없어서다.

- Bake Out Materials: 머티리얼을 텍스처로 굽는 기능이 없다.
- Save Generated LODs: 메시 축소기가 없다(MX2c4와 같다).
- Additional Data: 에셋에 붙는 사용자 자료가 없다.

## 16.2 MX8a — 충돌 함수

UE 근거는 `UnrealEd/Private/GeomFitUtils.{h,cpp}`, `GeometryCore/Private/CompGeom/FitKDOP3.cpp`, `StaticMeshEditor.cpp` 1172–1757·2096–2215행, `Engine/Private/PhysicsEngine/BodySetup.cpp`의 `ScaleElem`이다. 자리는 MeshTools `Collision/`이다. 화면과 실행 취소를 모르는 함수들이다.

1. **맞추기**(`CollisionFit.h`). 입력은 LOD 0 원본의 정점 위치와 빌드 배율이다. 위치마다 배율을 곱한 점으로 계산한다.
   - **상자:** 점들의 축 정렬 상자다. 두께가 0인 축은 UE가 실행 때 올리는 하한(전체 크기 2e-4 cm)으로 올린다. 크기 0은 충돌 자료 규칙이 거부한다.
   - **구:** 두 방법으로 구해 반지름이 작은 것을 쓴다. 하나는 Ritter 방법, 하나는 상자 중심에서 가장 먼 점까지다.
   - **캡슐:** 가장 긴 축(같으면 X, Y, Z 순)을 따라 눕힌다. 반지름은 나머지 두 축의 큰 쪽에서 시작해 밖에 있는 점마다 절반씩 넓힌다. 그 뒤 길이를 늘린다. 길이는 0일 수 있다(구와 같다).
   - **k-DOP:** 정해진 방향마다 가장 먼 점을 지나는 평면을 세우고 0.1 cm 밖으로 민다. 평면끼리 잘라 꼭짓점을 얻고, 0.1 cm보다 가까운 꼭짓점은 합친다. 방향은 10DOP-X·Y·Z, 18DOP, 26DOP이다.
   - 점이 없거나 유한하지 않거나, 구·캡슐의 반지름이 0이거나, k-DOP에 부피가 없으면 거짓이다. 화면이 "Could not create geometry."를 알린다.
2. **UE와 다른 점.** UE는 상자와 캡슐, 상자 중심에서 재는 구의 중심에 빌드 배율을 곱하지 않는다. 그래서 배율이 1이 아니고 중심이 원점이 아닌 메시에서 형상이 어긋난다. Ritter 구는 중심의 일부에만 배율을 두 번 곱한다. Rocks는 모두 배율을 곱한 점으로 계산해 메시에 맞춘다. 배율이 1이어도 다른 것은 셋이다. 두께 0인 상자를 하한으로 올리고, k-DOP에 부피가 없으면 만들지 않으며(UE는 빈 convex를 더한다), convex 경계를 돌린 점에서 바로 구해 더 좁다.
3. **convex 삼각형**(`CollisionHull.h`). 충돌 자료는 삼각형 번호를 비워도 된다(MeshAnimationAssets 4.8절 3). 그런 형상도 그려야 하므로 점에서 삼각형을 다시 구한다. 천 충돌이 쓰는 정확 부호 hull(천 시뮬레이션 11.5.3절)을 `Cloth/ConvexHullTriangles.h`로 내보내 함께 쓴다. 감김은 엔진 메시와 같다(앞면이 바깥).
4. **형상 가리키기.** `CollisionShapeRef`는 종류(`SimpleCollisionShapeKind`)와 그 배열의 번호다. UE `FPrimData`와 같다.
5. **형상 고치기**(`CollisionEditing.h`).
   - **지우기:** 종류마다 번호가 큰 것부터 지운다. 같은 형상을 두 번 가리켜도 한 번 지운다.
   - **복제:** 원본을 그 배열 끝에 더하고 옮긴다. 가리키던 참조는 새 형상을 가리키게 된다. convex는 같은 bulk를 나눠 쓴다.
   - **자세 읽기·쓰기:** 구는 위치만, 나머지는 위치와 회전, convex는 크기까지 갖는다.
   - **크기 바꾸기:** 인자는 배율의 바뀐 양이다. 구·상자·캡슐 등은 여기에 메시 경계 구의 반지름을 곱한 만큼 자란다. 하한은 0.5 cm다. 캡슐은 반지름이 커진 만큼 길이가 준다(UE `FKSphylElem::ScaleElem`과 같다). convex는 자기 크기에 더한다. convex의 크기가 0이 되면 자료 규칙을 어기므로 부호를 지킨 1e-4로 둔다. 자세를 쓸 때도 같다.
   - **겹침:** 같은 종류에 자세가 같은 형상이 또 있는가다. UE는 이 함수로 새 형상을 (10, 10, 10)씩 밀어 겹치지 않게 한다.
   - **경계:** 형상 하나의 축 정렬 상자다. convex는 점을 함께 받는다.
   - **상자를 convex로:** 꼭짓점 여덟과 삼각형 열둘이다. 상자의 위치와 회전은 convex의 자세가 된다. 이름과 충돌 설정도 옮긴다(UE는 자세만 옮긴다).
   - **실린더와 테이퍼드 캡슐**은 UE 화면이 만들지 않지만, 임포트한 메시에 있을 수 있어 모든 함수가 받는다.

### 시험

- 상자·구·캡슐: 손으로 구한 값, 한쪽으로 치우친 점, 음수 배율, 두께 0, 점 하나, 빈 입력, NaN. 구는 두 방법이 각각 이기는 입력을 본다. 모든 점이 구와 k-DOP 안에 있다.
- k-DOP: 정육면체의 10·18·26DOP 꼭짓점 수와 부피, 평평한 메시, 작은 메시. 결과가 `ValidateConvexGeometry`를 통과하고 삼각형이 바깥을 본다.
- hull: 번호가 있으면 그대로, 없으면 다시 구함, 한 평면의 점은 거짓.
- 고치기: 종류마다 자세·크기·복제·지우기·겹침·경계, 하한, 없는 형상, 할당 실패마다 원래 값.

## 16.3 MX8b — convex로 나누기

UE 근거는 `Developer/PhysicsUtilities/Private/ConvexDecompTool.cpp`와 `StaticMeshEditor.cpp` 2408–2502행이다. 자리는 MeshTools `Collision/ConvexDecomposition.h`다.

1. **V-HACD 4.1.0**을 `ThirdParty/Vhacd`에 넣는다(BSD 3조항, 헤더 하나). UE 5.8은 같은 라이브러리의 옛 2.x판을 쓴다. 라이브러리의 스레드는 끈다. C++ 예외는 모듈 안의 파일 하나가 받아 결과 값으로 바꾼다. 메모리는 C++ 힙이다(연결할 자리가 없다). 같은 입력이면 같은 결과다. 고친 것은 `ThirdParty.json`에 적는다.
   - 여러 실행이 함께 쓰는 번호를 원자 값으로 바꾼다. 취소한 실행과 새 실행이 겹칠 수 있어서다.
   - 가까운 점을 합치지 않는다. 원본은 가장 긴 변의 0.1%보다 가까운 점을 합쳐서 얇은 부분이 사라졌고, 큰 격자 메시에서는 그 찾기만으로 수십 초가 걸렸다. UE의 2.x판에도 없는 단계다. 넓이가 없는 삼각형만 뺀다.
   - hull의 점을 메시 표면으로 옮겼을 때 납작해지면 옮기기 전 hull을 쓴다. 그래서 큰 메시에 달린 아주 가는 부분은 voxel 한두 칸만큼 굵게 덮일 수 있다.
   - 진행과 취소를 voxel 채우기의 한 겹, 나누기·합치기 한 번마다 본다. 원본은 한 단계가 끝나야 보거나 아예 보지 않아서 몇 초씩 걸렸다. 한 번에 도는 가장 긴 일은 가속 트리 만들기이고 삼각형 160만 개에서 약 2.6초다.
   - 마지막 단계의 hull은 주인이 하나다. 원본은 할당에 실패하면 두 번 놓았고, 취소하면 샜다.
   - 빈 점 목록의 경계를 읽지 않고, 퇴화한 입력에서 `assert`로 멈추지 않는다.
2. **입력:** LOD 0의 정점과, 충돌을 켠 섹션의 삼각형이다. 빌드 배율을 곱한다. 삼각형이 쓰는 점만 본다(UE는 모든 정점으로 크기를 잰다). 가장 긴 변이 1 cm보다 짧거나 가장 짧은 변이 0.1 cm보다 짧은 메시는 나누지 않는다(UE와 같다). 가장 긴 변의 2%보다 얇은 축은 그만큼 늘려서 나누고 결과를 되돌린다. 라이브러리의 허용치가 가장 긴 변에 맞춰져 있어 긴 막대와 넓은 판이 부피 없는 것으로 버려지기 때문이다. 축마다 늘려도 볼록한 것은 볼록하고 부피의 비도 그대로다.
3. **설정:** Hull Count(1–64, 기본 4), Max Hull Verts(6–32, 기본 16), Hull Precision(10000–1000000, 기본 100000)이다. 밖의 값은 끝값으로 고친다.
4. **실행:** `ConvexDecompositionRun` 하나가 worker에서 돈다. 삼각형 4096개인 고리를 기본 설정으로 나누는 데 Release에서 약 3초다. 라이브러리의 스레드 여덟을 켜도 같은 메시에서 두 배쯤 빠를 뿐이라 worker 하나로 한다(UE도 작업 하나로 돌린다). 화면은 tick마다 진행률을 묻고, 끝나면 결과를 가져간다. 문서가 닫히거나 다시 Apply를 누르면 앞 실행을 취소하고 기다리지 않는다. 실행이 입력의 사본을 갖고 있어서다. scheduler를 취소하며 닫아도 도는 실행이 곧 멈춘다.
5. **결과:** hull마다 convex 하나다. 점만 받고 삼각형은 16.2절 3의 hull로 다시 구한다. 부피가 없는 hull은 버린다. 끝났을 때 한 번에 기존 단순 충돌을 바꾼다. UE는 시작할 때 지운다. Rocks는 취소하거나, 실패하거나, 만들 것이 없으면 원래 충돌이 남는다.

### 시험

- 상자: 하나, 부피와 자리, 음수 배율. L자: 오목한 자리가 비고, 수 1이면 덮인다. 두 번 부르면 같다.
- 입력: 작은·얇은 메시, 빈 삼각형, 쓰지 않는 먼 점, 번호 밖, 셋씩이 아닌 번호, 무한대, 범위 밖 설정.
- 열린 상자, 흩어진 작은 삼각형, 같은 점을 되풀이하는 삼각형에서 죽지 않는다.
- 2000×1×1 막대와 2000×2000×1 판이 삼각형 순서와 상관없이 제 두께로 덮인다. 큰 상자에 달린 가는 막대도 덮이고, 기울어진 면은 두께가 있는 hull이 된다.
- 취소: 통지 가운데 고르게 고른 25곳 어디서 취소해도 통지 한 번 안에 멈춘다. 할당 실패.
- 실행: 결과가 바로 부른 것과 같음, 입력을 버린 뒤, 다시 시작, 소멸, 닫힌 scheduler. 몸체가 도는 중의 취소와 다시 시작, 도는 중에 scheduler를 취소하며 닫으면 hull을 만들지 않고 멈춤.

## 16.4 MX8c — Collision 메뉴와 탭

1. **고른 것.** 창 상태가 형상 참조 목록을 갖는다. 실행 취소나 재임포트로 없어진 형상은 빠진다.
2. **메뉴 자리.** 메뉴 막대의 Asset 뒤에 "Collision"을 둔다. 툴바 `Command` 묶음의 Collision 콤보도 같은 메뉴를 연다.
3. **항목 순서.** Add Sphere·Capsule·Box, Add 10DOP-X·Y·Z·18DOP·26DOP Simplified Collision, Convert Boxes to Convex, Remove Collision, Delete·Duplicate·Copy Selected Collision, Paste Copied Collision, 구분선, Auto Convex Collision, Copy Collision from Selected Static Mesh, Find Source다. 글과 도움말은 UE와 같다. UE 도움말의 오타 "coppied"는 고친다.
4. **더하기.** 새 형상을 고르고 단순 충돌 보기를 켠다. 구·캡슐·상자는 겹치지 않을 때까지 밀고, k-DOP은 밀지 않는다. 더하기와 밀기가 실행 취소 하나다(UE는 미는 것을 기록하지 않는다).
5. **Convert Boxes to Convex.** "Are you sure you want to convert all box collision?"을 묻는다. UE는 실행 취소를 남기지 않지만 Rocks는 남긴다.
6. **복사·붙여넣기.** 고른 형상을 글로 클립보드에 둔다. convex의 점도 함께 담아 다른 메시에 붙일 수 있다.
7. **Copy Collision from Selected Static Mesh.** 에셋 창에서 이 메시가 아닌 정적 메시 하나를 골랐을 때 켜진다.
8. **Convex Decomposition 탭.** 오른쪽 아래 묶음에 닫힌 채 둔다. 설정 셋과 Apply·Defaults 단추, 진행 표시다. Auto Convex Collision이 이 탭을 연다.
9. **Secondary Toolbar 탭**은 생성기만 두고 기본 배치에 넣지 않는다(UE와 같다).

## 16.5 MX8d — Socket Manager

1. **배치.** 위에 검색 칸과 머리 줄("SOCKETS"와 Create Socket 단추), 여러 개를 고를 수 있는 목록, "{0} sockets" 글이 있다. 아래는 고른 소켓의 Details다. 고른 것이 없으면 "Select a Socket"이다.
2. **이름.** 새 이름은 "Socket", "Socket0", "Socket1" 순이고 바로 이름 바꾸기로 들어간다. 빈 이름은 "Sockets must have a name!", 쓰는 이름은 "Socket name in use!"로 막는다.
3. **명령.** Edit 메뉴의 "Sockets" 묶음에 Delete Socket·Duplicate Socket, 목록 문맥 메뉴에 Delete·Duplicate·Rename이다. Delete 키는 고른 소켓과 형상을 모두 지운다.
4. 임포트한 소켓에는 아이콘과 도움말 "Socket was imported from the source mesh."를 붙인다.

## 16.6 MX8e — viewport 그리기

1. **Show 메뉴.** Mesh Components 묶음에 Sockets(Alt+S)·Vertices(Alt+V)·Vert Colors·Normals(Alt+N)·Tangents(Alt+T)·Binormals(Alt+B)를 둔다. 구분선 뒤는 Show Pivot(Alt+P)·Grid·Bounds·Simple Collision·Complex Collision·Physical Material Masks다. 소켓만 처음부터 켜져 있다. Nanite Fallback·Distance Field·Ray Tracing Fallback은 Rocks에 대응하는 자료가 생길 때 더한다.
2. **색**(0–255). 단순 충돌은 고른 것 (20, 220, 20)·나머지 (0, 125, 0), 복잡 충돌은 (0, 0, 125), 소켓은 고른 것 (255, 220, 220)·나머지 (255, 128, 128)이다. 법선은 녹색, 접선은 빨강, 종법선은 파랑이고 길이는 5 cm다.
3. **클릭.** 형상이나 소켓을 고른다. Ctrl은 더하고 뺀다. 빈 곳은 모두 푼다. 단순 충돌 보기를 끄면 형상 고르기도 풀린다.
4. **화면 글.** LOD, Current Screen Size, Triangles, Vertices, UV Channels, Approx Size, Num Collision Primitives다.
5. **UV 콤보.** None과 채널마다 "UV Channel {0}"이다. 고른 채널의 UV를 화면 위에 겹쳐 그린다. 고른 변은 노란색이다.

## 16.7 MX8f — gizmo

1. 마지막으로 고른 형상이나 소켓의 자리에 두고 지역 축을 쓴다. 옮기기·돌리기·크기 바꾸기는 W·E·R이다. 소켓은 크기를 바꿀 수 없다.
2. 끌기 한 번이 실행 취소 하나다. 값은 끌기를 시작할 때의 값에서 계산한다. Alt를 누르고 끌면 복제해 옮긴다.
3. Vertices를 켜고 소켓을 고른 채 정점을 누르면 소켓이 그 정점으로 간다. Z축은 법선, Y축은 접선에서 만든다.
