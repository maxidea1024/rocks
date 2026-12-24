# 4. GPU 저장소와 스트리밍

## 4.1 버퍼

| 버퍼 | 내용 | 크기 |
|---|---|---|
| `PolytePages` | page 내용. raw 버퍼 | 스트리밍 page는 `render.polyte.streaming.pool_mb`(기본 512)까지, 루트 page는 따로 더한다. 합은 장치의 `storageBufferBytes`를 넘지 못한다 |
| `PolyteHierarchy` | 모든 메시의 계층 노드(노드마다 uint4 열넷) | 필요에 따라 자란다 |
| `PolyteMeshes` | 메시마다 uint4 하나: 계층의 첫 노드, 계층 깊이, 섹션 수, 형식 | 필요에 따라 자란다 |
| `PolyteLeaves` | cluster마다 "지금은 잎" bit 하나(4.4절) | `PolytePages`와 함께 자란다 |

한 묶음의 조각은 이어진 page에 있으므로 잎 칸 하나가 page 범위를 바로 적는다. 범위 표는 두지 않는다.

**page 자리.** 자리는 32 KiB 단위다. 128 KiB인 칸 하나를 스트리밍 page 하나나 루트 page 넷이 쓴다. 빈 칸 가운데 가장 앞의 것을 준다(`PolytePageAllocator`). 루트 page는 `pool_mb`에 세지 않으므로 큰 장면에서도 스트리밍이 루트를 밀어내지 않는다. GPU가 읽는 cluster 자리는 `자리 << 12 | page 안 번호`이고, 계층의 잎 칸과 화면에 적는 cluster 번호가 같은 값을 쓴다. 안쪽 칸의 자식 번호는 메시를 받을 때 CPU가 메시의 첫 노드를 더해 표 전체의 번호로 바꾼다. 셰이더는 메시 행을 읽지 않고 내려간다.

`PolytePages`는 8 MiB로 시작해 두 배씩 자란다. 새 버퍼를 만들고 그래프의 복사 pass가 옛 내용을 옮긴다. 같은 프레임의 pass는 모두 같은 버퍼를 본다. 쓰는 메시가 없으면 놓는다. 나머지 셋은 CPU 사본이 있는 표(`SceneTableBuffer`)라 바뀐 구간만 올린다.

**등록.** 렌더 lane의 `RendererPolyte`가 메시의 추가·제거를 따라가고 CPU 상태는 `PolytePageStreaming`이 갖는다. 추가하면 메시 행 하나, 계층 노드 구간, 루트 page 자리를 준다. 루트 page는 모두 함께 올라온다. 자리가 모자라면 하나도 올리지 않고, 그 메시는 대체 메시로 그린다(Warning 한 번). 올라오기 전의 행은 계층 깊이가 0이다.

`RendererPolyte`의 갱신은 GPU Scene 갱신과 그리기 목록보다 앞이다. 그래서 그 프레임에 Polyte로 그릴지 CPU가 알고 정한다. GPU 자원을 잃으면(장치 손실, 첫 그래프 실패) 상태를 비우고 같은 프레임에 다시 올린다.

해제한 자리는 기다리지 않고 바로 다시 쓴다. 올리기와 읽기가 한 큐에서 차례로 실행되므로, 앞 프레임이 옛 내용을 읽은 뒤에 새 내용이 들어간다. page를 다른 큐로 올리게 되면 이 규칙을 다시 정한다.

**메시 자료의 길.** `Mesh`의 쿠킹 데이터를 `WorldIntegration`이 `RenderMeshPolyteDesc`로 바꿔 렌더 메시와 함께 넘긴다. 표와 루트 page는 byte로 넘기고, 나머지 page는 `RenderStreamSource`(조각 번호 = page 번호)로 읽는다. 렌더러는 읽은 page의 배치 버전과 cluster 수만 대조한다. 내용은 쿠킹이 검사했고 전송 손상은 bulk의 해시가 잡는다. page 소스를 열 수 없으면(범위 읽기를 지원하지 않는 저장소) Polyte를 빼고 대체 메시로 그리며 Warning을 남긴다.

**GPU Scene.** 인스턴스가 Polyte로 그릴 수 있으면 `GpuSceneWorldOffsetFloat4`의 z에 메시 행 + 1을 적는다. w는 머티리얼 표의 시작 자리다(6.3절, PY7에서 채운다). 조건은 1.3절이고 머티리얼이 바뀌면 그 행을 다시 적는다. Masked 섹션이 있는 인스턴스는 플래그 32를 세운다. `render.polyte.allow_masked`가 꺼지면 이 인스턴스는 대체 메시로 그린다. 컴포넌트가 `forceNaniteForMasked`를 켰으면 이 플래그를 세우지 않는다.

## 4.2 요청

culling 셰이더는 잎 칸을 방문할 때 그 page 범위를 요청으로 적는다. 범위가 이미 다 올라와 있어도 적는다. 최근에 쓴 page라는 표시가 되기 때문이다. 요청은 (메시 번호, page 범위, 우선순위) 3 word이고 최대 262144개다. 우선순위는 "필요한 오차 / 지금 오차"다.

CPU는 GPU가 끝낸 프레임의 요청을 읽어(지연 2–4 프레임) 메시·page별로 합친다. 우선순위는 가장 큰 값, 종속 page는 그 page보다 높은 우선순위를 준다.

요청 readback은 버퍼 readback이다. 지금 렌더 그래프의 프레임 경로 readback은 텍스처만 받으므로(Renderer 37.5l절) 버퍼 readback을 선행 요구 PYR2로 둔다. 광원 그리드 되먹임처럼 텍스처로 우회하지 않는다.

## 4.3 page 관리

page 자리는 마지막 요청 프레임 순서(LRU)로 관리한다. 새 page를 올리려면 다음을 지킨다.

1. 종속 page가 모두 올라왔거나 같은 묶음으로 함께 올라온다.
2. 내보내는 page를 종속으로 가진 상주 page가 없다. 있으면 그 page부터 내보낸다.
3. 이번 프레임이나 아직 GPU가 도는 프레임이 요청한 page는 내보내지 않는다.

한 번에 읽고 있는 page는 128개, 한 프레임에 올리는 page는 128개까지다(UE 기본값). 읽기는 거리장 스트리밍과 같은 `RenderStreamSource`로 한다. 읽기 실패는 세 번까지 다시 하고, 그 뒤에는 그 page를 실패로 표시하고 Warning에 메시 이름을 적는다. 실패한 page를 기다리는 자리는 부모 단계로 그려진다.

## 4.4 올리기와 내리기

page 하나가 올라오면 세 가지를 같은 프레임에 바꾼다.

- `PolytePages`: page 내용
- `PolyteHierarchy`: 이 page로 모든 조각이 갖춰진 묶음의 잎 칸에 cluster 시작을 적는다
- `PolyteLeaves`: 새 cluster의 bit를 쿠킹한 플래그로 채우고, 자식 묶음이 모두 갖춰진 부모 cluster의 bit를 지운다. 내릴 때는 반대로 세운다

bit가 선 cluster는 오차가 커도 그린다. 메시에 더 자세한 cluster가 없는 것과 아직 올라오지 않은 것이 모두 여기에 든다. 그래서 없는 page 때문에 구멍이 생기지 않는다. 세 변경이 한 프레임에 함께 보이므로 부모와 자식이 함께 그려지는 프레임도 없다.

UE는 page 안의 플래그를 compute로 고친다(`FStreamingManager`의 fixup). Rocks는 bit를 따로 둔다. 그러면 page 내용이 올라온 뒤 바뀌지 않고, 고치기 pass도 없고, 상태 전체를 CPU에서 시험할 수 있다. 비용은 32 KiB마다 44 byte다(PYD13).

## 4.5 자리가 모자랄 때

최근 요청이 자리의 85%를 넘으면 화질 배율을 낮추고 70% 아래로 내려오면 되돌린다. 배율은 1.0–0.3이고 5.3절의 허용 오차에 곱한다(UE `QualityScale`). 배율이 바뀐 채 10초를 넘으면 자리가 모자란다는 Info를 한 번 낸다.
