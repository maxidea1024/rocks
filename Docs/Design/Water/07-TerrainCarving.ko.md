# 7. 지형 파기

[목차](README.ko.md)

## 7.1 어디서 계산하는가

물을 놓으면 지형이 파이고 물가의 layer가 칠해진다. 원본 높이는 건드리지 않고, 편집 layer 하나가 결과를 더한다. 물을 지우면 원래 지형이 돌아온다.

UE는 `AWaterBrushManager`가 GPU render target에 바디를 그리고, jump flood로 물가까지의 거리를 구하고, 머티리얼로 높이를 섞는다. 지형의 편집 layer 병합도 GPU다.

**Rocks는 CPU에서 계산한다.** 이유는 셋이다.

- Rocks의 지형 병합이 CPU다(지형 결정 TND9. 예산을 넘으면 GPU 길을 더하기로 한 결정이다). GPU로 만들면 매번 CPU로 읽어 와야 한다.
- 창과 GPU가 없는 시험과 명령줄 도구에서도 같은 지형이 나온다.
- 거리를 정확히 계산할 수 있다. jump flood는 텍셀 단위의 근사이고, 곡률이 큰 강굽이에서 계단이 보인다.

**런타임 비용은 없다.** 병합은 편집기에서만 하고 결과를 레벨에 저장한다. 쿠킹은 저장한 결과를 확인할 뿐 다시 병합하지 않고, 게임과 서버는 쿠킹한 지형만 읽는다. 계산하는 곳이 영향을 주는 것은 편집할 때의 반응 속도뿐이다. 실행 중에 지형을 바꾸는 기능은 이 설계에 없고, 생기면 계산하는 곳을 다시 정한다.

UE와 처리 구조가 다르지만, 런타임 성능에 영향이 없으므로 CPU로 하기로 사용자가 확인했다(2027-01-03). 보이는 모습의 규칙은 UE의 필드와 이름을 따르지만, UE의 식은 머티리얼 콘텐츠 안에 있어 클론에서 읽을 수 없다. 7.4절의 식은 필드의 설명과 C++이 넘기는 파라미터에 맞춰 새로 정한 것이다.

## 7.2 지형에 필요한 자리(WE6)

지형에는 이미 **brush 단**이 있다(지형 18장). UE `ALandscapeBlueprintBrushBase`의 대응인 `TerrainBrush`가 쓰고, UE의 `AWaterBrushManager`가 바로 그 파생이다. 단은 물 파기에 필요한 것을 거의 다 가진다.

- 입력이 "그 layer까지 병합한 값"이다. 물가의 기울기를 원래 지형과 만나는 곳까지 이으려면 이것이 있어야 한다.
- 결과를 component마다 저장한다(`TerrainMergedData::brushStages`). 그래서 플러그인을 꺼도 파인 모양이 남는다.
- 입력과 상태의 해시로 낡음을 판정하고, 낡은 component는 쿠킹을 거절한다.

지금의 단은 GPU로 그리는 Actor만 채울 수 있다. 여기에 CPU 계산원을 더한다.

| 지금의 brush | 넓히는 것 |
|---|---|
| `TerrainBrush` Actor가 render target에 그린다 | 등록한 `TerrainStageSource`가 작업 스레드에서 계산해도 된다 |
| 절차 layer에는 붙지 않는다 | `SupportsStageSource()`를 낸 절차 layer는 자기가 단이 된다 |
| 지형 전체를 다시 그린다 | 바뀐 범위의 component만 다시 계산한다 |
| 지형과 같은 레벨에 있어야 한다 | 다른 레벨의 물도 모은다. 로드하지 않은 레벨은 아래의 규칙을 따른다 |
| 한 layer에 여럿이 이어진다 | 계산원은 layer에 하나다. 그 layer에는 brush를 붙이지 못한다 |

```cpp
// brush 단 하나를 CPU로 채운다. World를 보는 것은 Collect뿐이고, 나머지는 여러 component를 작업 스레드에서 함께 부른다.
class TerrainStageSource {
public:
    virtual ~TerrainStageSource() = default;
    virtual StringView LayerType() const noexcept = 0;
    // 결과가 달라지게 고칠 때마다 올린다. 단의 상태 해시에 든다.
    virtual uint32 Version() const noexcept = 0;
    // World에서 값을 모은다. 게임 스레드다.
    virtual Result<void> Collect(World& world, TerrainStageInput& out) const noexcept = 0;
    // 병합한 높이(16 bit)를 받아 새 높이를 쓴다. 결과는 단의 출력으로 저장된다.
    virtual Result<void> ComputeHeights(const TerrainStageInput& input, IntVec2 component,
                                        Span<const uint16> below, Span<uint16> out) const noexcept = 0;
    // 바꾸는 칠 layer의 평면만 쓴다. 섞기는 단의 규칙(Replace)이다.
    virtual Result<void> ComputeWeights(const TerrainStageInput& input, IntVec2 component,
                                        TerrainStageWeights& weights) const noexcept = 0;
};
```

- `WaterCarvingLayer`는 절차 layer(`TerrainProceduralLayer`)의 파생이고 `WaterTools`가 계산원을 등록한다. 이름, 버전, 모은 값의 해시가 단의 상태 해시다.
- **값으로 모은다.** `Collect`가 바디의 윤곽, 점마다의 값, 설정을 복사한다. 계산은 그 값만 본다. 그래서 스레드 수와 차례에 상관없이 결과가 같다. 이웃한 component가 나눠 갖는 정점도 같은 값이 나온다.
- **바로 계산한다.** GPU를 기다리지 않으므로 병합이 단의 입력을 만든 자리에서 결과를 낸다. 낡은 결과로 임시 값을 만드는 일(지형 18.5절)은 계산원이 등록되지 않았을 때만 생긴다.
- **바뀐 범위**: 바디가 바뀌면 옛 범위와 새 범위의 합만 다시 병합한다. 범위는 윤곽 상자에 falloff가 닿는 거리를 더한 것이다. Angle 방식은 닿는 거리가 지형 높이에 달려 있으므로, 그 지형의 최고·최저 높이로 상한을 정한다.
- **낡음은 편집기가 저장 전에 적는다.** 지형의 쿠커는 World를 열지 않고 저장된 표시만 본다. 쿠커가 지금의 물과 견줘 주지 않으므로, 물이 바뀌었는데 병합이 끝나지 않았으면 편집기가 `staleStates`를 적어 둔다.
- **로드하지 않은 레벨의 물**: 단에 들어간 바디의 목록(레벨, 번호, 상태 해시)을 component마다 적는다. 그 레벨이 없는데 지형을 다시 병합해야 하면 물이 빠진 채 병합하고, 목록에 `missing`으로 남기고, 레벨 이름을 경고하고, 쿠킹을 거절한다. 레벨이 돌아오면 다시 병합한다. 지형 패치의 규칙(지형 15.7절)과 같다.
- **계산원이 등록되지 않았으면**(플러그인을 끈 경우) 저장한 결과를 쓴다. 입력이 그대로면 쿠킹도 된다. 아래의 지형이나 layer가 바뀌면 낡은 것이 되어 쿠킹이 거절된다.
- **layer는 지형마다 하나**다. `affectsTerrain`인 첫 물을 놓을 때 편집기가 만든다. 사용자는 지형의 Layers 패널에서 차례를 바꾸고, 숨기고, alpha를 줄일 수 있다. 처음 자리는 맨 위 표준 layer의 바로 위, 스플라인과 패치 layer의 아래다. 강을 건너는 길의 둑이 강에 지워지지 않는다. 지형의 layer는 여덟이 상한이라, 다 찼으면 만들지 못하고 이유를 알린다.

## 7.3 필드

UE와 같은 필드와 기본값이다.

| 묶음 | 필드 | 기본 |
|---|---|---|
| 섞기 | `blendMode`: `AlphaBlend`, `Min`(파기만), `Max`(올리기만), `Additive` | `AlphaBlend` |
| 물가 | `falloffMode`: `Angle`, `Width` | `Angle` |
| | `falloffAngle` | 45도(1–89로 자름) |
| | `falloffWidth` | 1024 cm(0.1 이상) |
| | `edgeOffset`, `zOffset` | 0, 0 |
| 바닥 커브 | `useCurveChannel` | 참 |
| | `elevationCurve`, `channelEdgeOffset`, `channelDepth`, `curveRampWidth` | 없음, 0, 0, 512 cm |
| 흐림 | `blurShape`, `radius`(흐림을 되풀이하는 횟수) | 참, 2 |
| 구불거림 | `curl1Amount`, `curl2Amount`, `curl1Tiling`, `curl2Tiling` | 0, 0, 16, 3 |
| 요철 | `displacementHeight`, `displacementTiling`, `texture`, `midpoint`, `channel`, `weightmapInfluence` | 0, 0, 없음, −128, (0,0,0,1), 0 |
| 다듬기 | `innerSmoothDistance`, `outerSmoothDistance` | 0.01, 0.01 |
| 계단 | `terraceAlpha`, `terraceSpacing`, `terraceSmoothness`, `maskLength`, `maskStartOffset` | 0, 256, 0, 0, 0 |

layer마다의 칠(`layerWeights`, 지형 layer → 값): `falloffWidth` 512, `edgeOffset` 0, `modulationTexture` 없음, `textureTiling` 4, `textureInfluence` 0.5, `midpoint` 0.5, `finalOpacity` 1.

위는 타입의 기본값이라 그대로 쓰면 깊이가 0이고 바닥이 평평하다. 편집기가 물을 놓을 때는 종류마다의 값을 복사한다. UE의 편집기 설정과 같은 값이다.

| | `channelDepth` | `curveRampWidth` | `channelEdgeOffset` | `edgeOffset` | `zOffset` | `falloffMode` |
|---|---|---|---|---|---|---|
| 강 | 256 | 512 | 0 | 256 | 16 | `Width` |
| 호수 | 500 | 2000 | 0 | 500 | 0 | `Angle` |
| 바다 | 2000 | 8000 | −1000 | 1000 | 32 | `Angle` |
| 섬 | 0 | 1024 | 0 | 0 | 0 | `Angle`, 섬 전용 커브 |

## 7.4 식

점 p에서 물가까지의 부호 있는 거리 s를 구한다. 물속이 음수, 밖이 양수다.

- 호수와 바다: 윤곽 꺾은선까지의 거리. 바다는 부호를 뒤집는다.
- 강: 가운데 선에서 가장 가까운 점까지의 거리 − 그 점의 폭/2. 수면 높이와 깊이도 그 점에서 보간한다. 양 끝은 둥글게 닫지 않고 선의 방향에서 자른다.
- 섬: 윤곽까지의 거리. 안쪽이 땅이다.
- `curl`이 0이 아니면 p를 두 겹의 curl noise로 옮긴 뒤 구한다. `blurShape`면 s를 3×3 평균으로 `radius`번 흐린다.

높이는 이렇게 정한다. W는 수면의 높이, H는 아래 layer까지의 지형이다.

1. **물속(s ≤ 0)**: `u = −s − channelEdgeOffset`일 때 바닥은 `W − D·curve(saturate(u/curveRampWidth))`다. D는 강이면 그 점의 깊이 + `channelDepth`, 나머지는 `channelDepth`다. `useCurveChannel`이 거짓이거나 커브가 없으면 curve는 0에서 1까지의 직선이다.
2. **물 밖(s > 0)**: 물가의 높이는 `E = W + zOffset`이고 `v = max(s − edgeOffset, 0)`이다.
   - `Angle`: `clamp(H, E − v·tan(각도), E + v·tan(각도))`. 지형이 물보다 높으면 기울기대로 깎이고, 낮으면 기울기대로 메워져 물이 새지 않는다.
   - `Width`: `lerp(E, H, smoothstep(0, falloffWidth, v))`.
3. `smooth` 거리로 물가의 꺾임을 안팎에서 둥글게 한다.
4. 계단과 요철을 더한다. 요철은 물가에서 0이 되도록 줄인다. 그래야 수면선이 삐뚤어지지 않는다.
5. `blendMode`로 H와 섞는다. `Min`은 작은 값, `Max`는 큰 값, `Additive`는 지형이 평평한 0일 때의 결과를 H에 더한다.

여러 바디가 겹치면 바다, 호수, 강, 전환, 섬의 차례로 섞는다. 같은 종류 안에서는 `carvingPriority`가 작은 것 먼저, 같으면 2.4절의 고정 차례다. UE는 종류 다음에 객체의 전체 이름으로 정하므로, 액터의 이름을 바꾸면 지형이 바뀐다.

**강이 호수나 바다와 만나는 곳**: 강의 물속과 호수의 물속이 겹치면 더 깊은 쪽을 쓴다. 강의 falloff가 호수 안에 둑을 만들지 않게, 이미 물속인 자리에는 2번을 적용하지 않는다.

weight는 layer마다 `saturate(1 − (|s| − edgeOffset)/falloffWidth)`를 밖에서 쓰고 물속은 1이다. 변조 텍스처로 가장자리를 흩뜨리고 `finalOpacity`를 곱한 뒤 지형의 weight 섞기 규칙으로 더한다.

## 7.5 속도

- component마다 닿는 바디만 본다. 상자로 먼저 거른다.
- 거리는 꺾은선의 선분을 격자로 나눠 가까운 것만 계산한다. 2 km 강(선분 약 400개)과 127×127 정점에서 선분을 모두 보면 650만 번이므로 격자가 필요하다.
- 목표는 지형의 예산(TND9: 붓 한 번 4 ms, 지형 전체 200 ms)에 맞춘다. 끄는 동안에는 기본으로 병합하지 않는다(2.5절). 놓은 뒤 바뀐 범위의 병합은 200 ms 이하다. 끌면서도 맞추는 설정을 켜면 절반 해상도로 계산하고 놓을 때 온전히 계산한다.
- 지형의 높이는 16 bit라 세로 배율 100에서 한 칸이 약 0.8 cm다. 아주 완만한 강바닥에서는 이만한 계단이 생긴다.

## 7.6 반대 방향: 지형이 바뀌면

편집기에서는 `TerrainWorldSubsystem::OnHeightsChanged()`를 받아 물 정보 텍스처의 바닥을 그 범위만 다시 그리고, 구역의 구운 바닥(3.5절)을 다시 굽는다. 자기가 판 것도 이 알림으로 돌아오지만, 지형은 건드리지 않으므로 돌지 않는다. 물의 높이는 지형에서 읽지 않는다.

게임에는 이 알림이 없다. 지형의 component가 들고 나는 알림(WE13)으로 텍스처의 바닥만 다시 그린다. 실행 중에는 지형을 파지 않는다.
