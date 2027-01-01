# 6. 런타임

## 6.1 보이기 규칙

> `HlodActor`는 소스 셀이 World에 편입돼 그려질 준비가 끝났을 때만 숨는다. 그 밖에는 보인다.

- 소스 셀이 아직 오지 않았거나, 내려갔거나, 읽기에 실패했으면 보인다. 셀이 `Failed`면 계속 보인다.
- 단계가 여럿이면 사슬로 풀린다. 단계 1의 소스는 단계 0의 셀이므로, 단계 0 셀이 올라와 있으면 단계 1은 숨고, 그 안의 `HlodActor`마다 다시 자기 소스를 본다.
- `HlodActor`의 소스 셀 id가 셀 표에 없으면 숨기고 Error를 한 번 남긴다. 쿠킹이 이미 걸렀으므로 나오면 안 된다.

**짧은 겹침을 고른다.** 소스와 대신이 잠깐 함께 보이는 것과 잠깐 아무것도 없는 것 가운데 앞의 것을 고른다(HLD7). 겹침은 거의 같은 자리에 거의 같은 모양이 둘 있는 것이라 눈에 띄지 않고, 빈 곳은 멀리서도 번쩍인다.

겹침이 조금 길 수 있는 경우가 하나 있다. 소스 셀이 단계 0 셀보다 먼저 편입되면 단계 1이 그 자리를 함께 덮는다. 단계 1은 단계 0의 여러 셀에 걸쳐 있어 숨길 수 없다. 단계 0 셀이 오면 끝난다. UE도 같다.

## 6.2 `HlodSubsystem`

게임 World의 `WorldSubsystem`이다. 전용 서버와 편집 World에는 만들지 않는다.

- 셀 표에서 셀 id → 셀 번호의 표를 만든다. 스트리밍이 시작하고 끝날 때 만들고 버린다.
- Level listener로 편입과 내려감을 안다. 편입된 Level이 HLOD 셀이나 주 본문이면 그 안의 `HlodActor`를 등록하고, 내려가면 뺀다.
- 보통 셀이든 HLOD 셀이든, 그 셀을 소스로 삼는 등록된 `HlodActor`의 목록을 셀마다 가진다.
- 상태가 바뀐 셀만 다시 본다. 아무것도 바뀌지 않은 프레임의 비용은 0에 가깝다.

`HlodActor`는 세 상태 가운데 하나다.

| 상태 | 장면 | GPU 메모리 |
|---|---|---|
| `Hidden` | 렌더 장면에 없다 | 메시와 텍스처를 쥐지 않는다 |
| `Preparing` | 장면에 있지만 어느 화면에도 그리지 않는다 | 쥔다 |
| `Shown` | 그린다 | 쥔다 |

## 6.3 준비

숨긴 Component는 렌더 장면에 없다. 그래서 보이기로 바꾼 순간에는 메시도 셰이더도 없고, 렌더러는 준비되지 않은 물체의 draw를 건너뛴다. 그 몇 프레임이 빈 곳이 된다.

**렌더 대기 상태.** `PrimitiveComponent::SetRenderStandby(bool)`을 더한다(요청 R2). 켜면 장면에 들고, 메시·머티리얼·텍스처·파이프라인을 보통 물체처럼 요청하고, 텍스처 mip은 화면에 있는 것처럼 계산하지만, 모든 pass(깊이, 기본, 그림자, 광선 장면, 캡처)에서 뺀다. 끄면 다음 packet부터 그린다.

**판정.** `RenderSceneSubsystem::PrimitiveReadiness(id).IsSettled()`가 모든 Component에서 참이면 준비가 끝났다. 준비에 실패한 것(`Unavailable`)도 끝난 것으로 본다. 기다려도 오지 않는다.

UE는 정해진 프레임 수(`WarmupNumFrames` 5)를 기다린다. 물어볼 방법이 없어서다. Rocks는 물어볼 수 있으므로 준비가 끝나면 바로, 끝나지 않으면 상한까지 기다린다(HLD8). 상한은 `hlod.transition.max_wait_ms`(기본 1000)이다. 넘으면 그대로 바꾸고 통계에 센다.

## 6.4 셀이 내려갈 때

대신이 준비될 때까지 셀을 내리지 않는다. `WorldStreaming`에 물어보는 자리를 더한다.

```cpp
// 셀을 World에서 내리기 전에 묻는다. WorldStreamingSubsystem에 등록한다. 게임 스레드에서 불린다.
class IStreamingCellHold {
public:
    virtual ~IStreamingCellHold() = default;
    // 편입된 cell을 더 바라지 않는다. 참이면 이번 프레임에는 내리지 않고 다음 프레임에 다시 묻는다.
    virtual bool ShouldHold(World& world, uint32 cell) noexcept = 0;
};
```

`StreamingCellTable::Release`는 `Activated`이고 바라는 상태가 `Unloaded`인 셀에서 묻는다. 참이면 그 셀은 `Activated`로 남는다. 판정이 셀을 다시 바라면 아무 일도 없었던 것과 같다.

`HlodSubsystem::ShouldHold`의 답:

1. 그 셀을 소스로 삼는 등록된 `HlodActor`가 없으면 거짓.
2. 그 `HlodActor`가 든 셀도 이제 바라지 않는 셀이면 그 Actor는 세지 않는다. 월드 층이 꺼져 소스와 대신이 함께 내려갈 때가 이렇다.
3. 남은 것을 `Preparing`으로 바꾸고, 모두 준비됐으면 거짓, 아니면 참.
4. 처음 참이라 답한 때부터 상한이 지났으면 거짓.

묻지 않고 바로 내리는 때: 스트리밍이 멈추거나 맵이 바뀜, 막고 기다리기(`Block`), 편입한 셀을 `Loaded`로 낮추거나 다시 올리기(`reload`), World가 끝남. 이때는 대신이 준비 없이 보이기 시작한다.

`Activated`가 아닌 셀은 묻지 않는다. 쥐고 있는 셀은 메모리를 더 쓴다. 상한이 있고, 한 번에 내리는 셀은 로드 범위의 가장자리뿐이라 보통 몇 개다. 통계 `heldCells`로 보인다.

내리는 프레임에는 Level이 내려간다는 알림(`Removing`)에서 대신을 `Shown`으로 바꾼다. 같은 프레임의 render packet에 소스의 제거와 대신의 보이기가 함께 든다.

## 6.5 셀이 올라올 때

편입은 미루지 않는다. 게임은 셀을 먼저 쓸 수 있고, 대신이 늦게 숨는다.

1. 소스 셀이 편입되면(`AdoptionFinished`) 그 Level의 보이는 메시 Component의 목록을 만든다.
2. 프레임마다 목록의 앞에서부터 `PrimitiveReadiness`를 묻고, 끝나지 않은 것을 만나면 멈춘다. 다음 프레임은 그 자리부터다. 그래서 물어보는 수는 모두 더해 물체 수 + 기다린 프레임 수다.
3. 모두 끝나거나 상한이 지나면 대신을 `Hidden`으로 바꾼다.
4. 묻기 전에 사라졌거나 숨은 Component는 끝난 것으로 본다.

HLOD 셀이 소스일 때(단계 0 셀이 올라와 단계 1이 숨을 때)도 같다. 그 셀의 `HlodActor` 가운데 `Shown`인 것만 목록에 넣는다.

기다리는 동안 셀이 다시 내려가면 목록을 버리고 대신을 그대로 둔다.

한 프레임에 묻는 수의 상한은 `hlod.transition.max_queries`(기본 256)다.

## 6.6 시작할 때

맵을 열 때 HLOD 셀도 보통 셀과 함께 바라는 셀이다. 로딩 화면은 `World::IsLoadSettled`로 둘 다 기다린다. 처음 프레임에 먼 풍경이 비지 않는다.

`QueryStreaming`도 HLOD 셀을 센다(UE도 HLOD가 켜져 있으면 센다). 순간 이동을 준비하는 게임이 먼 대신까지 기다리고 싶지 않으면 소스의 `targetGrids`로 보통 격자만 고른다.

## 6.7 끄기와 디버그

| CVar | 기본 | 뜻 |
|---|---|---|
| `hlod.enabled` | 참 | 거짓이면 모든 `HlodActor`를 숨기고, HLOD 셀을 바라지 않는다 |
| `hlod.transition.enabled` | 참 | 거짓이면 준비를 기다리지 않고 바로 바꾼다 |
| `hlod.transition.max_wait_ms` | 1000 | 6.3절 |
| `hlod.transition.max_queries` | 256 | 6.5절 |
| `hlod.shadows` | 참 | 거짓이면 HLOD가 그림자를 드리우지 않는다. 낮은 품질 묶음이 끈다 |
| `hlod.debug` | 0 | 1: 셀 상자와 상태, 2: HLOD만 그리기, 3: 소스만 그리기 |

`hlod.enabled`는 도는 중에 바꿀 수 있다. 층의 상태가 바뀐 것과 같은 길로 셀 판정을 다시 한다.

통계(`HlodStats`): 상태마다 Actor 수, 쥔 셀 수, 상한을 넘긴 수, 준비에 걸린 시간의 최댓값. Trace 계수로도 낸다.

## 6.8 비용

- 게임 스레드: 상태가 바뀐 셀과 기다리는 셀에만 든다.
- GPU 메모리: `Shown`과 `Preparing`만. 소스 셀이 올라와 있는 대신은 CPU 쪽 에셋만 상주한다. HLOD 셀의 `assets`는 셀이 올라 있는 동안 상주하기 때문이다.
- HLOD 셀도 `world_streaming.max_loading_cells`와 편입 예산을 보통 셀과 나눠 쓴다. 순서는 소스 priority, 단계, 셀 priority, 거리다. 보통 셀을 먼저 읽고 싶으면 HLOD 격자의 `priority`를 올린다.
