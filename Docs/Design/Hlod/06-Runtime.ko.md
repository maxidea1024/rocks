# 6. 런타임

## 6.1 보이기 규칙

> `HlodActor`는 소스 셀이 World에 편입돼 그려질 준비가 끝났을 때만 숨는다. 그 밖에는 보인다.

- 소스 셀이 아직 오지 않았거나, 내려갔거나, 읽기에 실패했으면 보인다. 셀이 `Failed`면 계속 보인다.
- 단계가 여럿이면 사슬로 풀린다. 단계 1의 소스는 단계 0의 셀이므로, 단계 0 셀이 올라와 있으면 단계 1은 숨고, 그 안의 `HlodActor`마다 다시 자기 소스를 본다.
- 소스 표(5.3절)의 셀 번호가 셀 표를 벗어나거나, HLOD 셀의 `HlodActor`가 소스 표에 없으면 그 Actor를 숨기고 Error를 한 번 남긴다. 쿠킹이 이미 걸렀으므로 나오면 안 된다.
- `HlodActor`는 숨긴 상태로 저장한다. 보이는 것은 `HlodSubsystem`이 편입 알림 안에서 정한다. 그래서 소스가 이미 있는 자리에 HLOD 셀이 올라와도 한 프레임도 겹쳐 보이지 않는다.

**짧은 겹침을 고른다.** 소스와 대신이 잠깐 함께 보이는 것과 잠깐 아무것도 없는 것 가운데 앞의 것을 고른다(HLD7). 겹침은 거의 같은 자리에 거의 같은 모양이 둘 있는 것이라 눈에 띄지 않고, 빈 곳은 멀리서도 번쩍인다.

겹침이 조금 길 수 있는 경우가 하나 있다. 소스 셀이 단계 0 셀보다 먼저 편입되면 단계 1이 그 자리를 함께 덮는다. 단계 1은 단계 0 셀 하나의 땅 전체를 덮어 일부만 숨길 수 없다. 단계 0 셀이 오면 끝난다.

## 6.2 `HlodSubsystem`

게임 World의 `WorldSubsystem`이다. 전용 서버, 렌더 장면이 없는 World, 편집 World에는 만들지 않는다.

- 스트리밍이 시작하면 셀 표의 소스 표(5.3절)로 두 방향의 목록을 만든다: 셀 → 그 셀을 대신하는 (HLOD 셀, Actor)들, HLOD 셀 → 든 Actor들. 스트리밍이 끝나면 버린다.
- Level listener로 편입과 내려감을 안다. HLOD 셀이 편입되면 그 안의 `HlodActor`를 등록하고, 내려가면 뺀다.
- 상태가 바뀐 셀만 다시 본다. 아무것도 바뀌지 않은 프레임의 비용은 0에 가깝다.
- `HlodActor`의 보이기는 월드 스트리밍의 `AfterAdvance` 뒤 한 곳에서 계산해 그 프레임의 렌더 갱신 전에 모두 적용한다.

`HlodActor`는 세 상태 가운데 하나다.

| 상태 | 장면 | GPU 메모리 |
|---|---|---|
| `Hidden` | 렌더 장면에 없다 | 메시와 텍스처를 쥐지 않는다 |
| `Preparing` | 장면에 있지만 어느 화면에도 그리지 않는다 | 쥔다 |
| `Shown` | 그린다 | 쥔다 |

## 6.3 준비

숨긴 Component는 렌더 장면에 없다. 그래서 보이기로 바꾼 순간에는 메시도 셰이더도 없고, 렌더러는 준비되지 않은 물체의 draw를 건너뛴다. 그 몇 프레임이 빈 곳이 된다.

**렌더 대기 상태.** `PrimitiveComponent::SetRenderStandby(bool)`을 더한다(요청 R2). 켜면 장면에 들고, 메시·머티리얼·텍스처·파이프라인을 보통 물체처럼 요청하고, 텍스처 mip은 화면에 있는 것처럼 계산하지만, 모든 pass(깊이, 기본, 그림자, 광선 장면, 거리장 장면, 캡처)에서 뺀다. 끄면 다음 packet부터 그린다. 숨은 물체를 그리지 않고 장면에 넣는 길은 이미 둘 있다(숨은 그림자, 숨은 간접광 기여 — `WantsRenderScenePrimitive`). 대기는 셋째 까닭이다.

**준비 질의.** 지금의 `PrimitiveReadiness(id)`는 primitive 하나의 답이고 두 가지가 모자라다. 지형은 primitive가 아니라 따로 둔 지형 항목이라 물을 수 없고, 장면에 없는 것이 "아직 안 들어왔다"인지 "들어갈 일이 없다"인지 가르지 않는다. 그래서 `RenderSceneSubsystem::ComponentReadiness(component)`를 더한다(요청 R2).

| 답 | 뜻 | 준비가 끝났나 |
|---|---|---|
| `Excluded` | 장면에 들 Component가 아니다: 숨김, 등록이 풀림, 그릴 메시가 없음 | 예 |
| `Waiting` | 들 것이지만 아직 장면에 없거나 메시·머티리얼·셰이더·텍스처를 기다린다 | 아니요 |
| `Drawn` | 다음 프레임에 그릴 수 있다 | LOD나 대체 머티리얼을 기다리는 중(`lodsPending`, `overridesPending`)이 아니면 예 |
| `Unavailable` | 더 올 것이 없다(실패) | 예. 기다려도 오지 않는다 |

- 지형 Component도 같은 네 답을 준다. 지형의 답은 `TerrainEntry`에서 나온다.
- 편입한 프레임에는 아직 아무것도 장면에 없다. 그때 "장면에 없음"을 끝난 것으로 보면 대신이 바로 숨어 빈 곳이 생긴다. `Waiting`이 그것을 막는다.
- "그릴 수 있다"는 뜻이지 가장 선명하다는 뜻은 아니다. 텍스처의 높은 mip, Polyte page, 처음 쓰는 파이프라인은 지금의 질의가 보지 않는다. `Preparing`인 물체는 `texturesPending`(바라는 mip이 아직 오지 않음)도 기다린다(요청 R2). 올라오는 소스 셀은 기다리지 않는다. 가까이 올수록 선명해지는 것은 보통 스트리밍의 일이다.
- 한 번 끝난 Component는 그 Level이 있는 동안 다시 묻지 않는다. 게임이 머티리얼을 바꿀 때마다 대신이 깜빡이면 안 된다.

**판정.** UE는 정해진 프레임 수(`WarmupNumFrames` 5)를 기다린다. Rocks는 물어서, 준비가 끝나면 바로, 끝나지 않으면 상한까지 기다린다(HLD8). 상한은 `hlod.transition.max_wait_ms`(기본 2000)이다. 넘으면 그대로 바꾸고 통계에 센다.

## 6.4 셀이 내려갈 때

대신이 준비될 때까지 셀을 내리지 않는다. `WorldStreaming`에 물어보는 자리를 더한다.

```cpp
// 셀을 World에서 내리기 전에 묻는다. WorldStreamingSubsystem에 등록한다. 게임 스레드에서 불린다.
class IStreamingCellHold {
public:
    virtual ~IStreamingCellHold() = default;
    // 편입된 cell을 더 바라지 않는다. 참이면 이번 프레임에는 내리지 않고 다음 프레임에 다시 묻는다.
    virtual bool ShouldHold(World& world, uint32 cell) noexcept = 0;
    // 참이라 답했던 cell을 다시 바란다. 셀은 편입된 채 남는다.
    virtual void OnHoldCancelled(World& world, uint32 cell) noexcept = 0;
};
```

`StreamingCellTable::Release`는 `Activated`이고 바라는 상태가 그보다 낮은(`Unloaded`, `Loaded`) 셀에서 묻는다. 참이면 그 셀은 `Activated`로 남고 표가 쥔 셀이라고 적는다. 쥔 셀을 판정이 다시 바라면 표시를 지우고 `OnHoldCancelled`를 부른다. 셀이 내려간 것은 Level listener로 안다.

### 6.4.1 답하는 법

셀 S의 **대신**은 S를 소스로 삼는 `HlodActor`들이다. S를 내려도 되는가는 대신마다 다음으로 정하고, 모두 되면 내린다.

대신 A가 든 HLOD 셀을 H라 하면

1. H가 층 상태나 `hlod.enabled`로 꺼졌으면 세지 않는다. 소스도 같은 층이라 함께 사라지는 것이 맞다.
2. H를 바라고 편입돼 있으면 A의 준비가 끝나야 한다. A가 `Hidden`이면 `Preparing`으로 바꾼다. 이미 `Shown`이면 준비된 것이다. 그리고 있던 것을 `Preparing`으로 되돌리지 않는다.
3. H를 바라지만 아직 편입되지 않았으면 기다린다. H가 `Failed`면 세지 않는다.
4. H도 거리로 바라지 않게 됐으면 A 대신 **H의 대신**들로 1–4를 되풀이한다. 순간 이동처럼 멀리 가면 S와 H가 함께 내려가고 그 자리는 더 먼 단계가 덮는다. 그 단계가 준비되기 전에 S를 내리면 빈다.
5. 대신이 하나도 없거나 모두 세지 않으면 바로 내린다. 가장 먼 단계보다 멀거나 HLOD가 없는 셀이다.

- 처음 참이라 답한 때부터 상한(`hlod.transition.max_wait_ms`)이 지났으면 거짓이다. 시계는 셀마다 하나고 셀이 내려가거나 `OnHoldCancelled`가 오면 지운다.
- `OnHoldCancelled`가 오면 그 셀 때문에 `Preparing`이 된 대신을 `Hidden`으로 되돌린다. 다른 쥔 셀도 기다리는 대신이면 그대로 둔다.
- S의 답은 셀들의 상태만 보므로 같은 프레임에 S와 H를 묻는 차례와 무관하다.

### 6.4.2 묻지 않는 때

- 스트리밍이 멈추거나 맵이 바뀜, World가 끝남.
- 게임이 부른 전체 막기(`BlockTillStreamed(AllCells)`). 화면이 가려진 로딩이므로 바로 내린다.
- 스크립트 reload로 셀을 다시 올릴 때(`reload`). 개발 중에만 있는 일이다.

스트리밍이 밀려 엔진이 스스로 거는 막기(`SlowCells`, `world_streaming.block_on_slow`)는 보통 플레이 중에 일어난다. 이때는 묻는다. 쥔 셀은 쥔 채로 둔다.

`Activated`가 아닌 셀은 묻지 않는다. 화면에 없던 것이다.

### 6.4.3 쥐고 있는 동안

- 쥔 셀은 메모리를 더 쓴다. 상한이 있고, 한 번에 내리는 셀은 로드 범위의 가장자리뿐이라 보통 몇 개다. 통계 `heldCells`로 보인다.
- 쥔 셀은 준비 자리(`max_loading_cells`)를 쓰지 않는다. 그래서 기다리는 HLOD 셀의 읽기를 막지 않는다.
- `QueryLayer`는 바라지 않지만 아직 편입된 셀을 끝나지 않은 것으로 센다. 쥔 셀은 세지 않게 한다. 게임이 층을 끈 셀은 애초에 쥐지 않으므로(6.4.1절의 1) 층을 끄고 기다리는 게임도 늦어지지 않는다.

내리는 프레임에는 Level이 내려간다는 알림(`Removing`)에서 대신을 `Shown`으로 바꾼다. 보이기가 소스의 제거보다 늦게 화면에 닿는 일은 없어야 하고, 한 프레임 겹치는 것은 괜찮다. 실제 차례는 HL3에서 확인한다(8.6절).

## 6.5 셀이 올라올 때

편입은 미루지 않는다. 게임은 셀을 먼저 쓸 수 있고, 대신이 늦게 숨는다.

1. 소스 셀이 편입되면(`AdoptionFinished`) 그 Level의 렌더 Component(primitive와 지형)의 목록을 만든다.
2. 프레임마다 목록의 앞에서부터 `ComponentReadiness`를 묻고, 끝나지 않은 것을 만나면 멈춘다. 다음 프레임은 그 자리부터다. 그래서 물어보는 수는 모두 더해 물체 수 + 기다린 프레임 수다.
3. 모두 끝나거나 상한이 지나면 대신을 `Hidden`으로 바꾼다.
4. 묻기 전에 사라진 Component는 끝난 것으로 본다.

- HLOD 셀이 소스일 때(단계 0 셀이 올라와 단계 1이 숨을 때)도 같다. 그 셀의 `HlodActor` 가운데 `Shown`인 것만 목록에 넣는다.
- 셀이 올라온 뒤에 따로 오는 것은 기다리지 않는다: 따로 읽는 레벨 인스턴스, 게임이 나중에 만든 물체. HLOD의 소스도 아니라서(7.3절) 대신에 그 모양이 없다.
- 기다리는 동안 셀이 다시 내려가면 목록을 버리고 대신을 그대로 둔다.
- 한 프레임에 묻는 수의 상한은 `hlod.transition.max_queries`(기본 256)다.

## 6.6 시작할 때와 완료 질의

맵을 열 때 HLOD 셀도 보통 셀과 함께 바라는 셀이다. 로딩 화면은 `World::IsLoadSettled`로 둘 다 기다린다. 처음 프레임에 먼 풍경이 비지 않는다.

- `QueryStreaming`도 HLOD 셀을 센다(UE도 HLOD가 켜져 있으면 센다). 순간 이동을 준비하는 게임이 먼 대신까지 기다리고 싶지 않으면 소스의 `targetGrids`로 보통 격자만 고른다.
- 읽기에 실패한 HLOD 셀은 `QueryStreaming`, `QueryLayer`, `IsAllStreamingCompleted`에서 세지 않는다. 지금 규칙으로는 셀 하나의 실패가 완료를 영영 막는다. 보통 셀이면 게임을 이을 수 없으니 맞지만, 먼 그림 하나 때문에 순간 이동이 끝나지 않으면 안 된다. 실패는 셀의 Error 로그와 통계로 남는다.
- 모든 셀을 올리는 방식(`WorldStreamingMode::AllCellsWithoutClientOnly`)은 `clientOnlyVisible` 셀을 빼므로 HLOD 셀도 빠진다. 대신할 것이 없으니 맞다.

## 6.7 끄기와 디버그

| CVar | 기본 | 뜻 |
|---|---|---|
| `hlod.enabled` | 참 | 거짓이면 모든 `HlodActor`를 숨기고, HLOD 셀을 바라지 않는다 |
| `hlod.transition.enabled` | 참 | 거짓이면 준비를 기다리지 않고 바로 바꾼다 |
| `hlod.transition.max_wait_ms` | 2000 | 6.3절 |
| `hlod.transition.max_queries` | 256 | 6.5절 |
| `hlod.shadows` | 참 | 거짓이면 HLOD가 그림자를 드리우지 않는다. 낮은 품질 묶음이 끈다 |
| `hlod.debug` | 0 | 1: 셀 상자와 상태, 2: HLOD만 그리기, 3: 소스만 그리기 |

`hlod.enabled`는 도는 중에 바꿀 수 있다. HLOD 셀의 층 목표를 `Unloaded`로 두는 것이라(`RefreshLayerTargets`) 셀 판정도 완료 질의도 저절로 그 셀을 뺀다.

통계(`HlodStats`): 상태마다 Actor 수, 쥔 셀 수, 상한을 넘긴 수, 준비에 걸린 시간의 최댓값. Trace 계수로도 낸다.

## 6.8 비용

- 게임 스레드: 상태가 바뀐 셀과 기다리는 셀에만 든다.
- GPU 메모리: `Shown`과 `Preparing`만. 소스 셀이 올라와 있는 대신은 CPU 쪽 에셋만 상주한다. HLOD 셀의 `assets`는 셀이 올라 있는 동안 상주하기 때문이다.
- HLOD 셀도 `world_streaming.max_loading_cells`와 편입 예산을 보통 셀과 나눠 쓴다.
- 읽는 차례는 지금 정렬 그대로다: 바라는 상태(`Activated` 먼저) → 소스 priority → 칸 높이(`hierarchyLevel`, 큰 것 먼저) → 셀 priority → 거리와 방향. 그래서 HLOD 격자의 `priority`는 칸 높이가 같은 셀 사이에서만 듣는다. 칸 높이는 격자마다 자기 칸 크기로 재므로 0이 아닌 HLOD 셀은 칸보다 큰 소스 상자가 든 것뿐이다. 정렬은 바꾸지 않는다.
- 셀 경계를 오가면 셀이 오르내릴 때마다 대신도 바뀐다. 월드 스트리밍에는 경계에서 떨리는 것을 막는 장치가 없고 HLOD도 더하지 않는다. 8.5절에서 비용을 잰다.
