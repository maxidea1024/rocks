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

UE 근거는 `StaticMeshEditor.cpp` 640–760행(메뉴)·1172–1757행(고른 형상)·2096–2300행(명령)·2408–2502행(나누기), `StaticMeshEditorActions.cpp`, `ConvexDecomposition` 탭의 `StaticMeshEditorTools.cpp`다. 자리는 EditorMesh `Private/Collision/`과 MeshTools `Collision/`이다.

1. **고른 것**(`CollisionViewState`). 창이 하나를 갖는다. 고른 형상 참조의 목록(끝이 마지막에 고른 것)과 단순 충돌 보기의 켬이다. 형상을 고르면 보기가 켜지고, 보기를 끄면 고른 것이 비워진다(UE와 같다). 문서가 바뀔 때마다 없어진 형상을 뺀다. 그리기와 클릭으로 고르기는 MX8e다.
2. **옮길 형상**(MeshTools `CollisionClip`). 형상 묶음과 convex마다의 점을 함께 담은 메모리 값이다. 더하기·복사·붙여넣기·다른 메시에서 복사·나누기의 결과가 모두 이것을 거친다. convex의 점은 고치기 전에 패키지의 저장 전 bulk로 옮기고, 고치기가 실패하면 뗀다.
3. **메뉴 자리.** 메뉴 막대의 Asset 뒤에 "Collision"을 둔다. 툴바의 `Command` 묶음에 있는 Collision 콤보도 같은 메뉴를 연다.
4. **항목 순서.** Add Sphere·Capsule·Box, Add 10DOP-X·Y·Z·18DOP·26DOP Simplified Collision, Convert Boxes to Convex, Remove Collision, Delete·Duplicate·Copy Selected Collision, Paste Copied Collision, 구분선, Auto Convex Collision, Copy Collision from Selected Static Mesh, Find Source다. 글과 도움말은 UE와 같다. UE 도움말의 오타 "coppied"는 고치고, "Content Browser"는 "Asset Browser"로 쓴다. 앞 묶음의 머리글은 "Edit Collision"이다. UE는 Delete·Duplicate·Copy·Paste를 공용 편집 명령으로 내어 Delete, Ctrl+D, Ctrl+C, Ctrl+V가 붙는다. Rocks는 그 키를 창 전체에 걸지 않고 초점이 있는 소켓 목록(16.5절 7)과 viewport(16.6절)가 받게 한다. 메뉴 항목에는 단축키를 적지 않는다. 모두 정적 메시 편집기 명령 셋에 있다.
5. **켜짐.** 형상이나 선택이 있어야 하는 명령은 없으면 꺼진다. 읽기 전용 문서에서는 Copy·Auto Convex·Find Source만 켜진다. 클립보드, 에셋 창의 고름, 소스 파일의 유무는 메뉴를 열 때 한 번 본다.
6. **더하기.** 새 형상을 고르고 보기를 켠다. 구·캡슐·상자는 겹치지 않을 때까지 (10, 10, 10)씩 밀고, k-DOP은 밀지 않는다. 더하기와 밀기가 실행 취소 하나다(UE는 미는 것을 기록하지 않는다). 만들지 못하면 "Could not create geometry."를 알린다.
7. **Convert Boxes to Convex.** "Are you sure you want to convert all box collision?"을 묻는다. 묻는 동안 문서가 바뀌었으면 하지 않는다. 새 convex를 고른다. UE는 실행 취소를 남기지 않지만 Rocks는 남긴다.
8. **복제·지우기.** 복제는 (20, 20, 20) 옮기고 새 형상을 고른다. 지우기는 고른 것을 비운다.
9. **복사·붙여넣기.** 클립보드의 글은 `rocksCollision` 판 번호로 시작하는 JSON이다. 모든 종류의 값과 이름, convex의 점·삼각형을 담아 다른 메시에도 붙는다. 수는 그대로 되돌아온다. 붙여넣기는 규칙에 맞지 않는 값을 하나라도 보면 아무것도 바꾸지 않는다. 고른 것은 그대로 두고 보기를 켠다(UE는 켜지 않아 붙인 결과가 보이지 않는다).
10. **Copy Collision from Selected Static Mesh.** 에셋 창에서 이 메시가 아닌 정적 메시 하나만 골랐을 때 켜진다. 단순 충돌과 함께 충돌 복잡도, 기본 충돌 값, 양면, 물리 머티리얼도 바꾼다(UE `CopyBodyPropertiesFrom`). 고른 것을 비우고 보기를 켠다.
11. **Find Source.** 파일 관리자에서 소스 파일을 보인다. 임포트 기록이 없거나 파일이 없으면 꺼진다.
12. **Convex Decomposition 탭.** Details 아래에 따로 된 묶음(0.3)으로 닫힌 채 둔다(UE와 같다). Auto Convex Collision이 이 탭을 열고 앞으로 가져온다. 설정 셋(Hull Count, Max Hull Verts, Hull Precision — 이름 1 : 값 3)과 가운데의 Apply·Defaults 단추, 진행 막대다. 범위와 기본값은 16.3절 3이다.
    - **Apply:** worker에서 나누기를 시작하고, 고른 것을 비우고 보기를 켠다. 시작하지 못하면 고른 것은 그대로다. LOD 0에서 충돌을 켠 섹션이 대상이다. 그런 삼각형이 없으면 "Could not create geometry."를, 다른 까닭이면 충돌을 바꾸지 못했다고 알린다.
    - **도는 동안** Apply는 Cancel로 바뀐다(UE는 멈출 길이 없다). 탭을 닫아도 계속 돌고, 창을 닫으면 취소한다.
    - **끝나면** 단순 충돌을 결과로 한 번에 바꾼다(실행 취소 "Create Convex Collision"). 도는 동안 사용자가 충돌을 고쳤어도 바꾸고, 실행 취소로 돌아간다. 문서가 읽기 전용이 되었거나 만들 것이 없으면 알리고 그대로 둔다.
    - worker는 모듈에 하나다. 처음 쓸 때 만들고 모듈을 내릴 때 취소하며 닫는다.
13. **Details의 "Primitives".** Collision 범주에 형상의 값이 보이고 고칠 수 있다. 형상을 더하고 빼는 단추와 되돌리기 화살표는 없다(UE와 같다). 필드의 표시는 [EditorMetadata 5.18절](../EditorMetadata/05-Migration/5.18-PhysicsAssets.ko.md)이다.
14. **Secondary Toolbar 탭**은 두지 않는다. UE의 이 탭은 확장이 항목을 더해야 보이고 기본은 비어 있다. 쓸 항목이 생기면 더한다.

### 시험

- `CollisionClip`: 종류마다 글을 거쳐 같은 값으로 돌아온다. convex, 이름, 음수·아주 작은 수. 깨진 글, 다른 판, 규칙에 어긋난 값, 할당 실패에서는 대상이 그대로다. bulk는 실패하면 떼어진다.
- 상태: 고르기·더하기·빼기, 보기와의 관계, 실행 취소 뒤 없어진 형상.
- 편집: 명령마다 값·고른 것·실행 취소 하나·되돌리기. 겹침 밀기. 읽기 전용. 다른 메시에서 복사, 이 메시와 정적 메시가 아닌 것.
- 명령과 메뉴: 항목 차례, 켜짐, 묻기의 예·아니요와 묻는 동안의 변경, 클립보드.
- 탭: 값의 범위와 Defaults, Apply → 진행 → 결과, Cancel, 탭을 닫아도 계속, 창을 닫으면 취소, 만들 것 없음.
- self-test: 펼친 Collision 메뉴와 Convex Decomposition 탭의 캡처.

## 16.5 MX8d — Socket Manager

UE 근거는 `UnrealEd/Private/SSocketManager.cpp`, `StaticMeshEditor.cpp` 173–377행(탭과 배치)·508–520행(Edit 메뉴)·2505–2680행(명령)·2852–2863행(고른 소켓)이다. 자리는 EditorMesh `Private/Sockets/`다.

1. **고른 것**(`SocketViewState`). 창이 하나를 갖는다. 소켓 목록의 사본(이름, 임포트한 것인지)과 고른 번호들(끝이 마지막에 고른 것)이다. 소켓은 값이고 정체성이 없으므로(MeshAnimationAssets MA-D6) 문서가 바뀔 때 번호와 이름으로 다시 찾는다.
   - 같은 번호의 이름이 같으면 그대로다. 아니면 그 이름을 가진 다른 번호를 찾는다.
   - 못 찾았고 소켓 수가 그대로면 번호를 유지한다(이름 바꾸기와 그 실행 취소). 수가 다르면 뺀다.
2. **배치.** 탭 "Socket Manager"는 Details와 같은 묶음의 뒤쪽 탭으로 열려 있다. 세로로 나눈 칸의 위 0.3이 목록, 아래 0.7이 Details다. 기본 배치가 바뀌므로 정적 메시의 배치 판이 3이 된다(스킨 메시는 2 그대로).
   - **위:** 검색 칸, 머리 줄("SOCKETS"와 Create Socket 단추 — 읽기 전용이면 없다), 구분선, 여러 개를 고를 수 있는 목록, "{0} sockets"(거르지 않은 수)다.
   - **행:** 이름 칸(누른 채 다시 누르면 고친다)과, 임포트한 소켓이면 오른쪽 아이콘이다. 아이콘의 도움말은 "Socket was imported from the source mesh."다.
   - **아래:** 고른 소켓의 Details다. 없으면 가운데에 "Select a Socket"이다.
3. **거르기.** 이름에 글이 들어 있으면 보인다(대소문자 무시). 거르기를 바꿔 보이지 않게 된 소켓은 고른 것에서 뺀다. 보이지 않는 소켓을 지우지 않게 하기 위해서다(UE는 목록이 바뀌면 모두 비운다). 새로 만들거나 복제하거나 이름을 바꾼 소켓이 걸러지면 거르기를 비운다.
4. **이름.** 앞뒤 빈칸은 뗀다. 빈 이름은 "Sockets must have a name!", 다른 소켓이 쓰는 이름은 "Socket name in use!"로 막는다(대소문자 무시). "None"은 빈 이름과 같은 값이라 막는다(UE는 막지 않는다).
5. **편집**(`MeshSocketEditing`). 명령 하나가 실행 취소 하나다. 실패하면 메시와 고른 것은 그대로이고 "The sockets could not be changed."를 알린다.

   | 명령 | 실행 취소 글 | 하는 일 |
   |---|---|---|
   | Create | Create Socket | 끝에 기본값으로 더하고 고른 뒤 이름 바꾸기로 들어간다. 이름은 "Socket", "Socket0", "Socket1" 순에서 비어 있는 첫 이름이다 |
   | Duplicate | Duplicate Socket | 고른 소켓을 번호 차례로 끝에 복제하고 새것을 고른다. 이름은 밑이름에 번호를 붙인 "Muzzle_0", "Muzzle_1" 순에서 비어 있는 첫 이름이다. 복제한 것은 임포트한 소켓이 아니다 |
   | Delete | Delete Sockets | 고른 소켓을 모두 지운다 |
   | Rename | Set Socket Name | 하나를 골랐을 때만이다 |

   UE는 복제한 소켓의 임포트 표시를 그대로 둔다. 그러면 다음 재임포트가 복제본을 지운다. Rocks는 사용자가 만든 것으로 본다.
6. **Details.** 창의 Details에는 소켓이 없다(UE와 같다). 이 탭의 Details는 메시의 필드를 모두 숨기고 고른 소켓의 필드만 "Static Mesh Socket" 범주로 보인다. 하나면 Inspector의 필드 경로 행(`sockets[i].…`)이라 되돌리기·복사·끌기가 그대로 된다. 여럿이면 필드마다 칸을 직접 만든다(필드 경로 행은 객체마다 경로 하나다).
   - 성분마다 값이 같으면 그 값, 다르면 "Multiple Values"다. 성분 하나를 확정하면 고른 소켓 모두의 그 성분만 바꾼다. 손대지 않은 칸을 지나가면 줄여 보인 수가 아니라 원래 값이 남는다. 끌기는 없다(UE도 여럿이면 없다). 바꾼 필드가 하나라도 기본값과 다르면 되돌리기 화살표가 있다.
7. **명령.** 창이 Generic 셋 위에 명령 목록 하나를 갖는다(`MeshSocketTools`). 소켓 목록이 초점을 가졌을 때 키를 이 목록으로 처리하고, Edit 메뉴도 이 목록에서 찾는다.
   - **Delete·Duplicate:** 고른 소켓과 고른 충돌 형상이다(UE `DeleteSelected`·`DuplicateSelected` — 저마다 실행 취소 하나). 지우기는 소켓이 먼저이고 복제는 형상이 먼저다. 새 소켓을 고르면 고른 형상이 비워지기 때문이다(9). 둘 다 없거나 읽기 전용이면 꺼진다.
   - **Copy·Paste:** 충돌 형상이다(16.4절 9). **Rename:** 소켓 하나를 골랐을 때다. 탭이 닫혀 있으면 연다.
   - viewport에 초점이 있을 때의 키는 고르기가 생기는 MX8e에서 잇는다.
8. **메뉴.** 정적 메시 편집기의 Edit 메뉴에 "Sockets" 묶음을 두고 Delete Socket·Duplicate Socket을 넣는다. 목록 문맥 메뉴는 Delete·Duplicate·Rename이고, 고른 소켓이 있을 때 연다.
9. **충돌 형상과의 관계.** 소켓을 고르면 고른 충돌 형상을 비운다(UE `OnSocketSelectionChanged`). 반대쪽은 MX8e의 클릭이 맡는다.
10. **이름 바꾸기를 여는 일**(행이 놓이기를 기다렸다가 칸을 연다)은 천 목록과 같으므로 `PendingRowRename`으로 떼어 함께 쓴다. 소켓 목록은 스크롤하므로 먼저 그 행으로 스크롤한다. 고치는 동안 그 번호의 소켓이 다른 이름이 되면(재임포트, 실행 취소) 고치던 글을 버린다.

### 시험

- 상태: 문서가 바뀐 뒤의 고른 것 — 같은 자리, 옮겨진 이름, 이름 바꾸기, 지워진 소켓, 같은 이름 둘. 거르기로 빠지는 것.
- 편집: 명령마다 값·고른 것·실행 취소 하나·되돌리기. 이름 만들기, 이름 검사. 읽기 전용. 여러 소켓의 성분·태그·기본값.
- 목록: 행과 아이콘, 여러 개 고르기, 칸 안 이름 바꾸기, 만들고 바로 이름 바꾸기, 거르기와 비우기, 키, 문맥 메뉴.
- Details: 없음·하나·여럿, 섞인 값, 밖에서 바뀐 값.
- 명령과 메뉴: 소켓과 형상을 함께 지우기, 켜짐, 메뉴 항목 차례.
- 창: 탭의 기본 배치, 창을 닫은 뒤.
- self-test: 소켓 둘을 만든 탭의 캡처.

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
