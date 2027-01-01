# 4. GPU 저장소와 스트리밍

## 4.1 버퍼

| 버퍼 | 내용 | 크기 |
|---|---|---|
| `PolytePages` | page 내용. raw 버퍼 | 스트리밍 page는 `render.polyte.streaming.pool_mb`(기본 512)까지, 루트 page는 따로 더한다. 합은 장치의 `storageBufferBytes`를 넘지 못한다 |
| `PolyteHierarchy` | 모든 메시의 계층 노드(노드마다 uint4 열여섯)와 스킨 메시의 본 목록(8.3절) | 필요에 따라 자란다 |
| `PolyteMeshes` | 메시마다 uint4 하나: 계층의 첫 노드, 계층 깊이, 대체 메시의 오차(cm, float의 bit), 형식 | 필요에 따라 자란다 |
| `PolyteLeaves` | cluster마다 "지금은 잎" bit와 "더 자세한 것은 오지 않는다" bit(4.4절) | `PolytePages`와 함께 자란다 |

한 묶음의 조각은 이어진 page에 있으므로 잎 칸 하나가 page 범위를 바로 적는다. 범위 표는 두지 않는다.

**page 자리.** 자리는 32 KiB 단위다. 128 KiB인 칸 하나를 스트리밍 page 하나나 루트 page 넷이 쓴다. 빈 칸 가운데 가장 앞의 것을 준다(`PolytePageAllocator`). 루트 page는 `pool_mb`에 세지 않으므로 큰 장면에서도 스트리밍이 루트를 밀어내지 않는다. GPU가 읽는 cluster 자리는 `자리 << 12 | page 안 번호`이고, 계층의 잎 칸과 화면에 적는 cluster 번호가 같은 값을 쓴다. 안쪽 칸의 자식 번호는 메시를 받을 때 CPU가 메시의 첫 노드를 더해 표 전체의 번호로 바꾼다. 셰이더는 메시 행을 읽지 않고 내려간다.

`PolytePages`는 8 MiB로 시작해 두 배씩 자란다. 새 버퍼를 만들고 그래프의 복사 pass가 옛 내용을 옮긴다. 같은 프레임의 pass는 모두 같은 버퍼를 본다. 쓰는 메시가 없으면 놓는다. 나머지 셋은 CPU 사본이 있는 표(`SceneTableBuffer`)라 바뀐 구간만 올린다.

**등록.** 렌더 lane의 `RendererPolyte`가 메시의 추가·제거를 따라가고 CPU 상태는 `PolytePageStreaming`이 갖는다. 추가하면 메시 행 하나, 계층 노드 구간, 루트 page 자리를 준다. 루트 page는 모두 함께 올라온다. 자리가 모자라면 하나도 올리지 않고, 그 메시는 대체 메시로 그린다(Warning 한 번). 올라오기 전의 행은 계층 깊이가 0이다.

`RendererPolyte`의 갱신은 GPU Scene 갱신과 그리기 목록보다 앞이다. 그래서 그 프레임에 Polyte로 그릴지 CPU가 알고 정한다. GPU 자원을 잃으면(장치 손실, 첫 그래프 실패) 상태를 비우고 같은 프레임에 다시 올린다.

해제한 자리는 기다리지 않고 바로 다시 쓴다. 올리기와 읽기가 한 큐에서 차례로 실행되므로, 앞 프레임이 옛 내용을 읽은 뒤에 새 내용이 들어간다. page를 다른 큐로 올리게 되면 이 규칙을 다시 정한다.

**메시 자료의 길.** `Mesh`의 쿠킹 데이터를 `WorldIntegration`이 `RenderMeshPolyteDesc`로 바꿔 렌더 메시와 함께 넘긴다. 표와 루트 page는 byte로 넘기고, 나머지 page는 `RenderStreamSource`(조각 번호 = page 번호)로 읽는다. 렌더러는 읽은 page의 배치 버전과 cluster 수만 대조한다. 내용은 쿠킹이 검사했고 전송 손상은 bulk의 해시가 잡는다. page 소스를 열 수 없으면(범위 읽기를 지원하지 않는 저장소) Polyte를 빼고 대체 메시로 그리며 Warning을 남긴다.

**GPU Scene.** 인스턴스가(정적 메시와 스킨 메시) Polyte로 그릴 수 있으면 `GpuSceneWorldOffsetFloat4`의 z에 메시 행 + 1을 적는다. w는 머티리얼 표의 시작 자리다(6.3절, PY7에서 채운다). 조건은 1.3절이고 머티리얼이 바뀌면 그 행을 다시 적는다. Masked 섹션이 있는 인스턴스는 플래그 32를 세운다. `render.polyte.allow_masked`가 꺼지면 이 인스턴스는 대체 메시로 그린다. 컴포넌트가 `forceNaniteForMasked`를 켰으면 이 플래그를 세우지 않는다. 인스턴스 묶음은 모든 자리에 같은 값을 적는다.

## 4.2 요청

**요청 번호.** 메시를 받을 때 page마다 번호 하나를 준다. 번호는 모든 메시가 함께 쓰는 한 줄의 번호이고, 메시를 놓으면 다시 쓴다. CPU는 GPU로 올리는 계층의 잎 칸에서 page 범위를 `첫 요청 번호(24 bit) | page 수 << 24`로 바꾼다. 묶음의 page가 모두 루트 page이면 0이다. 쿠킹한 데이터는 그대로다.

**요청 판.** `PolytePageRequests`는 요청 번호마다 texel 하나인 R32Uint 텍스처다(폭 1024). 프레임마다 0으로 지운다. 노드 culling은 화면에 보이고 오차가 허용보다 큰 잎 칸마다 그 범위의 texel에 값을 `InterlockedMax`로 적는다. 묶음이 아직 올라오지 않은 칸도 시험하고 적는다. 이미 다 올라온 범위도 적는다. 지금 쓰는 page라는 표시가 되기 때문이다.

값은 `asuint(비율) − asuint(1) + 1`이고, 비율은 허용 오차 대비 지금 그리는 거친 단계의 오차다. 화면을 그리는 view의 요청에는 bit 30(`PolyteRequestPrimary`)을 더 세운다. 그래서 그림자, custom depth, 카드의 요청보다 늘 먼저다(UE도 요청의 위 bit에 view의 종류를 둔다).

UE는 요청을 목록에 이어 적고 CPU가 합친다. 목록은 넘칠 수 있고 같은 page를 여러 번 담는다. 판은 넘치지 않고 GPU에서 이미 합쳐져 있으며, 프레임 경로에 있는 텍스처 readback을 그대로 쓴다(PYD43). 메시 page 100만 개에 4 MiB다.

**받기.** 판은 장치 readback으로 몇 프레임 뒤에 온다. `PolytePageRequestsGpu`가 장면 갱신보다 먼저 `PolytePageStreaming::SetRequests`에 넘긴다. 고리(4칸)가 차면 그 프레임의 판은 버린다. CPU는 page마다 값을 읽고, 뒤 번호부터 종속 page에 자기 값을 넘긴다. 종속 page는 늘 앞 번호이므로 한 번에 끝난다. 그 뒤 아직 없는 page를 급한 차례로 늘어놓는다.

readback이 도는 사이에 메시가 바뀌면 번호가 다른 메시를 가리킬 수 있다. 그 판은 필요 없는 page 몇 개를 올리거나 필요한 page를 한 번 늦출 뿐이고 다음 판이 바로잡는다.

`render.polyte.streaming.load_all_pages`(기본 0)를 켜면 요청과 상관없이 모든 page를 올린다. 화면의 차이가 스트리밍 때문인지 볼 때 쓴다.

## 4.3 page 관리

page의 상태는 없음, 읽는 중, 올라옴, 실패다. 자리는 읽기를 시작할 때 잡는다(PYD44). 다 읽은 page가 자리가 없어 버려지는 일이 없다.

새 page의 자리가 없으면 올라온 page 하나를 내린다.

1. 마지막 여덟 판(`PolyteKeepRequests`) 안에 요청한 page는 쓰는 것으로 보고 내리지 않는다. 다시 그린 그림자 타일이나 몇 프레임에 한 번 그리는 view는 판마다 요청하지 않는다. 내릴 것이 없으면 급하지 않은 요청은 기다린다. Info를 한 번 낸다.
2. 가장 오래 요청하지 않은 것부터 내린다. 종속 page의 요청은 거기에 기대는 page보다 오래되지 않으므로 기대는 page가 늘 먼저 내려간다.
3. 읽고 있거나 올라온 page가 기대는 page는 내리지 않는다.

설정이 자리를 줄이면 넘친 만큼 요청한 page도 내린다. 장치의 상한까지 찼는데 새 메시의 루트 page가 들어갈 자리가 없으면 스트리밍 page를 내려서 만든다.

한 번에 읽고 있는 page는 128개, 한 프레임에 올리는 page는 128개까지다(UE 기본값). 읽기는 거리장 스트리밍과 같은 `RenderStreamSource`로 한다. 읽기 실패는 세 번까지 다시 하고, 그 뒤에는 그 page를 실패로 표시하고 Warning에 메시 번호를 적는다. 실패한 page를 기다리는 자리는 부모 단계로 그려진다.

## 4.4 올리기와 내리기

page 하나가 올라오면 세 가지를 같은 프레임에 바꾼다.

- `PolytePages`: page 내용
- `PolyteHierarchy`: 이 page로 모든 조각이 갖춰진 묶음의 잎 칸에 cluster 시작을 적는다
- `PolyteLeaves`: 새 cluster의 bit를 쿠킹한 플래그로 채우고, 자식 묶음이 모두 갖춰진 부모 cluster의 bit를 지운다. 내릴 때는 반대로 세운다

bit가 선 cluster는 오차가 커도 그린다. 메시에 더 자세한 cluster가 없는 것과 아직 올라오지 않은 것이 모두 여기에 든다. 그래서 없는 page 때문에 구멍이 생기지 않는다. 세 변경이 한 프레임에 함께 보이므로 부모와 자식이 함께 그려지는 프레임도 없다.

UE는 page 안의 플래그를 compute로 고친다(`FStreamingManager`의 fixup). Rocks는 bit를 따로 둔다. 그러면 page 내용이 올라온 뒤 바뀌지 않고, 고치기 pass도 없고, 상태 전체를 CPU에서 시험할 수 있다. 비용은 32 KiB마다 44 byte다(PYD13).

두 번째 bit는 읽지 못해 포기한 page를 기다리는 cluster에 선다. 가상 그림자가 더 자세한 단계를 기다릴 cluster를 가리는 데 쓴다(VirtualShadows 9.6절). page를 포기할 때 세우고, 그 cluster의 page가 내려갔다 다시 올라오면 그때 다시 세운다. 같은 크기만큼 더 쓴다.

## 4.5 자리가 모자랄 때

쓰는 page 수(4.3절 — 최근 여덟 판의 합, 종속 page 포함, 포기한 page 제외)가 스트리밍 자리의 85%를 두 판 이어서 넘으면 화질 배율에 판마다 0.97을 곱한다. 70% 아래가 서른 판 이어지면 판마다 1.01을 곱해 되돌린다. 배율은 1.0–0.3이다(UE `FQualityScalingManager`와 같은 값). 5.3절의 LOD 배율에 곱하므로 배율이 0.5이면 모서리 하나의 픽셀 한계가 두 배가 된다. 모든 view에 같이 쓴다. 줄어든 채로 600판(60 Hz에서 10초)이 지나면 자리가 모자란다는 Info를 한 번 낸다.

자리는 설정한 수와, 장치 상한에서 루트 page가 쓰는 칸을 뺀 수 가운데 작은 쪽이다.

배율은 그림자 캐시와 목록 캐시를 무효로 만들지 않는다(PYD45). page를 내리는 것도 그렇다. 그림자 캐시의 서명은 page가 올라올 때만 바뀐다(PYD49).
