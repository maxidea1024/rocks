# 1. 범위·모듈·단계·결정

[목차](README.ko.md)

## 1.1 범위

한다:

- UE `UProceduralMeshComponent`의 공개 기능 전부와 `UKismetProceduralMeshLibrary`의 함수 전부.
- 실행 중 바뀌는 정점을 프레임마다 GPU로 보내는 길(DM4). 케이블(CM28)도 이 길을 쓴다.
- UE `FDynamicMesh3`에 해당하는 편집용 메시와 `UDynamicMeshComponent`(DM8·DM9).

하지 않는다:

- Geometry Script 플러그인의 연산 묶음(불리언, 다시 나누기 등). DM8의 메시 위에 따로 올린다.
- 스킨 메시의 실행 중 편집.

## 1.2 모듈

| 모듈 | 내용 | 의존 |
|---|---|---|
| `ProceduralMesh`(`Engine/Source/Runtime/ProceduralMesh`) | 구간 구조체, 계산 함수, `ProceduralMeshComponent`, 라이브러리 | 공개: `World`, `ScriptWorld`(DM5c — `ProceduralMeshSystem`의 기반), `WorldIntegration`(로드한 정적 메시를 읽는 `Mesh`·`AssetRuntime`·`EngineAssets`·`PhysicsAssets`가 따라온다 — DM5b). 비공개: `Physics`(DM6 — `PrepareBodyShape`), `Task`(DM6b — 작업 스케줄러), `ModuleLoader`(DM6b — World 하위 시스템 목록에 올리기) |
| `DynamicMesh`(`Engine/Source/Runtime/DynamicMesh`) | 편집할 수 있는 메시(DM8a–DM8c), 법선과 접선(DM8d1) | 공개: `Core` |
| `DynamicMeshFramework`(`Engine/Source/Runtime/DynamicMeshFramework`) | 메시 형식 변환, `DynamicMeshComponent`(DM9) | `DynamicMesh`, `MeshSource`, `ProceduralMesh`, `WorldIntegration` |
| `Mesh`(있음) | 정적 메시 LOD의 정점 읽기 `StaticMeshLodVertices`(DM5b) | |
| `Physics`(있음) | 실행 중 만든 볼록 원소(DM1) | |
| `WorldIntegration`·`Renderer`(있음) | 장면 메시의 정점 갱신(DM4) | |

UE도 플러그인 하나로 나눴다. 쓰지 않는 게임은 이 모듈을 빼면 된다.

## 1.3 이름 대응

| UE | Rocks |
|---|---|
| `UProceduralMeshComponent` | `ProceduralMeshComponent` |
| `FProcMeshTangent` | `ProceduralMeshTangent` |
| `FProcMeshVertex` | `ProceduralMeshVertex` |
| `FProcMeshSection` | `ProceduralMeshSection` |
| `UKismetProceduralMeshLibrary` | C++은 이름공간 함수(3장, 4.5절), 스크립트는 `ProceduralMeshSystem` |
| `EProcMeshSliceCapOption` | `ProceduralMeshCapOption` |
| `FDynamicMesh3` | `DynamicMesh`([5장](05-EditableMesh.ko.md)) |
| `EMeshResult` | `MeshEditStatus` |
| `TDynamicMeshOverlay` | `MeshOverlay` |
| `FDynamicMeshAttributeSet` | 따로 없다. 층은 `DynamicMesh`가 바로 갖는다 |
| `FCompactMaps` | `MeshCompactMap` |
| `FMeshNormals`, `FMeshTangents` | 이름공간 함수(5.6절) |
| `FDynamicMeshChange`, `FDynamicMeshChangeTracker` | `MeshChange`(5.7절) |
| `UDynamicMeshComponent` | `DynamicMeshComponent`(DM9) |
| `UDynamicMesh`, `UDynamicMeshPool` | 두지 않는다(DMD37) |
| `ADynamicMeshActor` | `DynamicMeshActor` |

## 1.4 단계

| 단계 | 내용 | 선행 | 상태 |
|---|---|---|---|
| DM1 | 물리: 실행 중 만든 볼록 원소를 모든 구성에서 만들기, 다른 원소와 함께 있는 삼각형 메시의 정점 교체 | — | 구현 |
| DM2 | 모듈, 구간 구조체, 계산 함수(상자·격자·접선·자르기·자른 면·볼록 자르기) | — | 구현(빌드 전) |
| DM3 | `ProceduralMeshComponent`의 데이터·경계·충돌·재질·저장 | DM1, DM2 | 구현(빌드 전) |
| DM4 | 렌더: DM4a `SceneMesh`의 UV 넷·빈 구간·정점 갱신, DM4b 장면 연결과 경계 갱신, DM4c 컴포넌트 연결과 화면 시험 | DM3, UH6e | 구현(빌드 전) |
| DM5 | 라이브러리: DM5a 컴포넌트 자르기, DM5b 정적 메시에서 구간 꺼내기·컴포넌트 복사, DM5c 스크립트 함수 | DM3 | 구현(빌드 전) |
| DM6 | 비동기 충돌(`useAsyncCooking`): DM6a 물리 형상 미리 만들기, DM6b 컴포넌트와 World 하위 시스템 | DM3 | 구현(빌드 전) |
| DM7 | 편집기 모듈 `EditorProceduralMesh`: DM7a 정적 메시로 값 옮기기, DM7b Details 단추와 경로 대화 상자(4.7절) | DM5 | 구현(빌드 전) |
| DM8 | 편집할 수 있는 메시(UE `FDynamicMesh3`): DM8a 저장과 기본 연산, DM8b 모서리 연산, DM8c 속성, DM8d1 법선·접선, DM8d2 변환, DM8e 변경 기록(5.1절) | — | DM8a–DM8e 구현(빌드 전) |
| DM9 | `DynamicMeshComponent`: DM9a 저장 byte, DM9b 그릴 정점, DM9c 공통 충돌 기반, DM9d 컴포넌트, DM9e 충돌, DM9f Actor·스크립트·편집기([6장](06-DynamicMeshComponent.ko.md)) | DM4, DM8 | 구현(빌드 전) |

DM5·DM6은 DM4를 기다리지 않는다. 컴포넌트 도입 목록의 CM20은 DM9까지 빌드하고 시험한 뒤에 구현으로 적는다.

## 1.5 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| DMD1 | 정점 위치는 단정밀도(`Vec3`)로 저장한다 | 컴포넌트 공간 값이라 범위가 좁다. UE는 배정밀도로 들고 있다가 렌더와 물리에 단정밀도로 넘긴다 |
| DMD2 | 길이가 맞지 않는 배열, 범위 밖 정점 번호, 3의 배수가 아닌 번호 수는 `InvalidArgument`로 거부한다. 비어 있는 선택 배열은 기본값이다 | UE는 길이가 다르면 조용히 기본값을 쓰고 번호를 마지막 정점으로 자른다. 잘못된 입력이 화면에서야 드러난다 |
| DMD3 | 같은 정점을 두 번 쓰는 삼각형은 버리고 Warning 하나에 개수를 적는다 | UE와 같다 |
| DMD4 | 계산 함수는 컴포넌트와 떨어진 자유 함수다. 입력은 `Span`, 출력은 `Array`나 구간이다 | World 없이 시험하고 작업 스레드에서 부를 수 있다 |
| DMD5 | 볼록 충돌은 평면이 아니라 점으로 자른다: 남는 쪽 점과, 남는 점–빠지는 점 선분이 평면과 만나는 점들의 볼록 껍질이 곧 자른 볼록체다 | UE는 껍질의 평면들을 구해 다시 껍질을 만든다. 점만으로도 같은 볼록체가 나오고 평면 계산의 오차가 없다 |
| DMD6 | 자른 면은 겹친 다각형을 구멍으로 본다(짝홀 규칙). 관을 자르면 고리가 나온다 | UE는 다각형마다 따로 채워 관의 속까지 막는다 |
| DMD7 | 자른 모서리의 새 정점은 늘 남는 쪽에서 빠지는 쪽으로 보간한다 | 이웃한 두 삼각형이 비트까지 같은 점을 만든다. 자른 면의 선을 이을 때 오차로 끊기지 않는다 |
| DMD8 | 자르기는 UV 넷을 모두 보간한다 | UE는 UV0만 보간하고 나머지는 0이 된다 |
| DMD9 | 면 번호에서 구간을 찾을 때 충돌이 켜진 구간만 센다 | UE는 모든 구간을 세어, 충돌이 꺼진 구간이 앞에 있으면 다른 구간의 재질을 준다 |
| DMD10 | 구간 경계 상자는 저장하지 않고 정점에서 다시 센다 | 저장한 값과 정점이 어긋날 수 없다 |
| DMD11 | 반대쪽 조각의 자른 면은 접선 방향을 두고 `flipBitangent`를 바꾼다 | UE는 접선에 −1을 곱하는데 UV는 그대로라, normal map의 좌우가 뒤집힌다 |
| DMD12 | 자른 선은 속이 찬 쪽을 한쪽에 두는 방향을 가진다. 한 점에 선이 넷 이상 모이면 속이 찬 쐐기 하나를 사이에 둔 두 선끼리 잇는다 | 한 점에서 만나는 윤곽을 거리나 번호로 이으면 줄이 서로 가로질러 자른 면이 빠지거나 두 번 덮인다(UE가 그렇다). 바깥 윤곽의 오목한 모서리에 닿은 구멍은 한 줄로 이어져야 삼각형으로 나눌 수 있다 |
| DMD13 | 똑같은 자리의 끝점을 먼저 묶고, 짝이 없는 끝점에만 0.01 cm를 허용한다 | 같은 모서리를 자른 점은 값이 똑같다. 모두에 허용 거리를 쓰면 그보다 짧은 선이 이어지며 사라진다 |
| DMD14 | 포개진 다각형은 도는 방향으로 가린다. 같은 방향이면 하나만 남기고, 반대 방향이면 다른 다각형 안에서는 함께 없앤다 | 두 번 든 메시는 한 겹으로 메우고, 구멍을 꼭 채운 덩어리는 이어진 면이 된다. 밖에서 반대로 도는 한 쌍은 양면 메시로 보므로, 벽을 양면으로 만든 관은 속까지 메워진다. 두께 없는 벽의 속이 비었는지는 단면만으로 알 수 없다 |
| DMD17 | 부피 없는 볼록체와 넓이 없는 구간은 충돌에서 뺀다. 함수로 넣는 볼록체는 `InvalidArgument`로 거부한다. 물리가 그래도 형상을 거부하면 Error를 남기고 body 없이 등록한다 | body의 형상은 원소 하나만 잘못되어도 통째로 거부된다. 그 실패를 등록까지 올리면 읽어 온 컴포넌트가 지워진다 |
| DMD15 | 정적 메시에 "CPU 접근 허용" 설정을 더하지 않는다. 스트리밍하지 않는 LOD는 패키지가 메모리에 들고 있으므로 그대로 읽고, 스트리밍하는 LOD는 `Unsupported`로 거부한다 | 이미 있는 `numStreamedLods`를 0으로 두면 모든 LOD가 메모리에 남는다. 뜻이 같은 설정이 둘이면 서로 어긋난다 |
| DMD16 | 정적 메시에서 복사한 구간의 머티리얼은 그 구간의 `materialIndex`가 가리키는 슬롯에서 가져온다 | UE는 구간 번호를 슬롯 번호로 그대로 써서, 두 구간이 한 슬롯을 나눠 쓰는 메시의 머티리얼이 밀린다 |
| DMD18 | 스크립트의 구간 함수는 위치·번호·법선·UV0만 받고, 나머지 채널과 색·접선은 함수를 따로 둔다 | UE의 `CreateMeshSection_LinearColor`는 배열 여덟을 받는다. Sparks의 배열 인자는 기본값을 가질 수 없어 부를 때마다 빈 배열을 넷씩 적게 된다 |
| DMD19 | 비동기 충돌은 쿠킹 바이트가 아니라 미리 만든 형상(`PreparedShape`)을 넘긴다 | 쿠킹 바이트는 저장하려고 있는 것이다. 만든 뒤 바이트로 쓰고, 해시를 재고, 게임 스레드에서 다시 읽으면 줄이려던 시간이 도로 든다. 원소마다 쿠킹 형상 슬롯을 하나씩 쓰므로 볼록체 수도 32개로 묶인다 |
| DMD20 | 컴포넌트마다 도는 작업을 하나로 하고, 끝나면 그때의 값으로 다시 보낸다 | UE는 요청마다 작업을 하나씩 만들고 나중 것이 먼저 끝나면 앞의 것을 버린다. 매 프레임 바꾸는 메시는 버릴 작업이 쌓인다. 결과가 적용되는 차례는 같고 버리는 일이 없다 |
| DMD21 | 자르는 평면이 남는 쪽의 끝에 닿기만 하면 비껴간 것으로 본다 | UE는 거리가 0인 정점을 빠지는 쪽으로 세어, 상자 바닥에 맞춘 평면이 바닥 면만 떼어 두께 없는 컴포넌트를 만든다 |
| DMD22 | 정적 메시로 저장할 때 볼록체를 늘 옮기고, `useComplexAsSimpleCollision`은 `complexity`로 옮긴다 | UE는 이 값이 참이면 볼록체를 버리고 충돌 설정도 옮기지 않는다. 저장한 에셋이 단순 질의에 맞지 않고, 움직이는 body로도 쓸 수 없다 |
| DMD23 | 라이트맵 UV를 옮긴 채널 바로 다음에 만든다 | UE는 늘 채널 1에 만들어, 컴포넌트가 UV1을 쓰면 덮어쓴다 |
| DMD24 | 머티리얼이 같아도 충돌 여부가 다른 구간은 슬롯을 나눈다 | 정적 메시의 충돌은 섹션마다 정한다. UE는 머티리얼로만 합쳐 지나갈 수 있던 구간이 막힌다 |
| DMD25 | 자른 두 조각의 충돌은 `useAsyncCooking`을 켰어도 바로 만들고, 새 조각에 이 값을 옮긴다 | 한쪽만 먼저 준비되면 새 조각이 자르기 전 형상과 겹쳐 튕겨 나간다. UE는 새 조각에 값을 옮기지 않아, 원본만 늦게 바뀌며 겹친다 |
| DMD26 | 편집할 수 있는 메시의 모서리 고리는 모서리 안에 앞뒤 번호로 둔다 | UE는 정점마다 번호 블록을 잡는다. 고리는 더하고 뺄 때 할당이 없어, 편집이 도중에 실패할 자리가 줄고 한 정점의 모서리 수에 상한이 없다 |
| DMD27 | 편집은 필요한 자리를 먼저 모두 잡고 고친다. 결과는 `MeshEditStatus`로 준다 | 실패하면 메시가 그대로다. 다시 나누기는 거절된 까닭에 따라 다음 일을 정하므로 `ErrorCode`로는 모자라다 |
| DMD28 | 속성의 이음매를 망가뜨리는 돌리기와 접기는 거부한다 | UE는 부르는 쪽이 막아야 하고, 빠뜨리면 UV가 조용히 틀어진다 |
| DMD29 | 정점마다 하나뿐인 법선·UV·색을 두지 않는다 | 코너 값 층으로 같은 일을 한다. 두 벌이면 어느 쪽이 맞는지 늘 정해야 한다 |
| DMD30 | 접선은 부호를 든 `Vec4` 층 하나다 | 정적 메시와 렌더 정점이 이 꼴이다. UE처럼 종법선을 따로 두면 저장할 때 부호로 되돌려야 한다 |
| DMD31 | 변경 기록은 고치기 전의 사본과 비교해 만든다 | 고치는 쪽이 자리를 하나씩 저장하는 방식은 빠뜨려도 드러나지 않는다. 비교하면 어떤 연산으로 고쳤든 맞다(5.7절) |
| DMD32 | 기록을 적용하기 전에 지금 값이 기록과 같은지 본다 | 어긋난 메시에 적용하면 이웃 관계가 깨진다. 비용은 기록의 크기와 새로 이을 모서리의 이웃 수에 비례한다. 층을 켜고 끄는 기록은 메시의 크기에도 비례한다 |
| DMD33 | 정점과 구간 보이기의 변경은 장면이 메시의 판 번호를 견줘 안다 | 컴포넌트가 장면에 알리는 길을 두면 여러 장면이 한 메시를 나눠 쓸 때와 packet이 거부될 때를 저마다 챙겨야 한다. 한 프레임에 여러 번 바꿔도 한 번만 보낸다 |
| DMD34 | 절차 메시의 UV는 늘 네 채널을 올린다 | 쓰는 채널만 올리면 갱신이 새 채널을 쓸 때 메시를 다시 만들어야 하고, 그 프레임만 느려진다. UE도 늘 넷이다 |
| DMD35 | 메시의 저장 형식은 하나이고 번호와 이웃의 차례를 그대로 담는다 | 저장, 복사, 되돌리기가 같은 byte를 쓴다. UE처럼 저장할 때만 번호를 당기면, 다시 연 레벨에서 앞서 적은 삼각형 번호와 변경 기록이 맞지 않는다. 대신 빈 번호와 이웃까지 담아 크다 |
| DMD36 | `EditMesh`를 부르는 쪽은 무엇을 고쳤는지 알리지 않는다 | 메시가 버전을 세므로 견주면 안다. UE의 플래그는 잘못 주면 그림이 틀리거나 멈춘다 |
| DMD37 | 메시는 컴포넌트가 바로 갖는다 | UE의 `UDynamicMesh`는 Geometry Script가 메시를 값처럼 주고받으려고 둔 객체다. 그 연산 묶음을 만들 때 스크립트에 맞는 형태를 정한다 |
| DMD38 | 그릴 때 삼각형마다 정점 셋을 따로 둔다 | 배치가 이음매에 매이지 않아 속성을 고쳐도 정점 값만 보내면 된다. 정점을 합치면 메모리가 줄지만 편집마다 다시 합쳐야 한다. UE도 이렇게 한다 |
