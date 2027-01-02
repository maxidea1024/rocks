# 6. 렌더러

[목차](README.ko.md)

이 장의 6.1–6.5절은 엔진(렌더러)에 더하는 것이다. 물 플러그인은 이 자리에 값과 함수를 건다. 구현은 렌더러를 맡은 세션과 나눈다.

## 6.1 플러그인이 pass를 넣는 자리(WE1)

지금 렌더러는 게임 lane이 만든 값 packet(`RendererFramePacket`)만 받고, 플러그인이 pass를 넣을 길은 업스케일러처럼 기능마다 만든 등록부뿐이다. UE는 `FSceneViewExtension`이 그 일을 한다. 물, 얕은 물, 바다 잔물결이 모두 이것을 쓰고(`FWaterViewExtension`), 앞으로의 플러그인도 쓴다.

```cpp
// 호스트 서비스다. 플러그인의 ClientOnly 모듈이 Startup에서 등록하고 Shutdown에서 뺀다.
class SceneFeatureRegistry final {
public:
    Result<void> Register(SceneFeatureId id, SceneFeatureFactory factory) noexcept;
    void Unregister(SceneFeatureId id) noexcept;
};

// 렌더러 하나마다 하나 생긴다. 모두 렌더 lane에서 부른다.
class SceneFeature {
public:
    virtual ~SceneFeature() = default;
    // 장면마다 프레임에 한 번, view를 그리기 전이다. 정보 텍스처와 시뮬레이션이 여기 든다.
    virtual Result<void> PrepareScene(SceneFeaturePrepare& prepare) noexcept;
    // view마다 한 번, GPU Scene을 고친 뒤다. 그릴 타일을 고르고 view의 자원(WE3)을 준다.
    virtual Result<void> PrepareView(SceneFeatureView& view) noexcept;
    // 정한 자리마다 부른다. 자리는 SceneFeaturePass의 값이다.
    virtual Result<void> AddPasses(SceneFeaturePass pass, SceneFeatureView& view) noexcept;
};
```

- **게임 lane의 값**: packet에 `Span<const SceneFeatureValue> features`를 더한다. 값은 기능 id와, 그 기능만 아는 바이트 덩어리다. 프레임 arena에 있고 `ROCKS_LANE_TRANSFERABLE`을 지키는 타입만 담는다. 바이트로 바꾸면 lane 전송 검사가 걸리지 않고 소멸자도 불리지 않는다. 그래서 넣는 함수를 템플릿으로 두어, 타입이 전송 가능으로 등록됐는지, trivially copyable인지, 정렬이 맞는지를 그 자리에서 정적으로 검사한다. 렌더러는 내용을 보지 않고 같은 id의 기능에 넘긴다. 등록되지 않은 id의 값은 오류다(말없이 버리지 않는다).
- **값을 내는 쪽**: packet은 `RenderSceneConnection`이 정해진 함수만 불러 만들고, 플러그인이 끼어들 자리가 없다. WorldIntegration에 World마다의 등록부 `SceneFeatureSources`를 더한다. Subsystem이 자기 id와 함수를 걸면, packet을 만들 때 id 순서로 불러 값을 받는다.
- **호스트**: 등록부는 프로그램이 만들어 서비스로 올리고 렌더러에 넘긴다. 앞선 예인 `TemporalUpscalerRegistry`는 `Sandbox`만 올리므로, 그대로 따라 하면 Strata에서 물이 나오지 않는다. `RocksStrata`, `Sandbox`, 게임 프로그램과 템플릿이 모두 올려야 한다. 올리지 않은 호스트에서 플러그인이 등록하려 하면 오류를 남긴다.
- **자리**: `AfterDepthPrepass`, `BeforeWater`, `AfterWater`, `BeforePostProcess` 넷으로 시작한다. 더할 때는 쓰는 기능과 함께 더한다.
- **없을 때의 비용**: 등록된 기능이 없으면 하는 일이 없다. 프레임 그래프와 셰이더 키가 지금과 같아야 하고, 시험이 확인한다.
- **순서**: 기능은 id 순서로 부른다. 얕은 물은 물보다 먼저 준비돼야 하므로 기능이 `Dependencies()`로 앞설 id를 낸다. 돌면 등록이 실패한다.
- **실패**: 기능 하나가 실패하면 그 프레임에서 그 기능만 빼고, 오류를 한 번 남긴다. 다른 그리기는 계속한다.
- 기능이 가진 GPU 자원은 렌더러가 닫힐 때 놓는다. 어댑터와 같은 순서다(`TemporalUpscalerRegistry`).

플러그인 모듈의 반납(hot reload)은 다루지 않는다. 편집기에서 플러그인을 켜고 끄면 다시 시작한다.

### 바닥을 직교로 그리기(WE12)

`PrepareScene`이 부르는 렌더러의 기능이다. 월드의 상자, 해상도, 보는 방향(위나 아래), 그릴 것(지형, 정한 primitive의 목록)을 주면 깊이 텍스처를 준다. 묶음과 그리기는 렌더러 안의 타입이라 플러그인이 만들 수 없다.

- 지형에는 높이를 render target에 그리는 공개 함수(`RenderHeightmap`)가 있지만, 지형 하나의 높이만 부른 때 한 번 그린다. 기울인 지형, 겹친 지형, 지형이 아닌 바닥은 담지 못한다.
- 아직 올라오지 않은 메시나 텍스처가 있으면 `NotReady`로 답하고, 부른 쪽이 다음 프레임에 다시 부른다.
- 물 정보 텍스처(4.3절)와 강 굽기의 바닥(9.4절)이 쓴다.

## 6.2 `SurfaceTile` 정점 입력(WE2)

플러그인은 정점 입력을 등록할 수 없다(셰이더 시스템 16.9절). 그래서 엔진에 물 이름이 없는 일반 정점 입력을 더한다.

- 정점 버퍼가 없다. 정점 번호로 격자를 만든다. 밀도(칸 수)마다 index buffer를 나눠 쓴다.
- 인스턴스마다: 월드 위치와 크기, 단계와 morph, 사용자 값 넷. 물은 사용자 값에 바디 번호와 전환 종류를 담는다.
- 쓰임은 비트가 아니라 정점 입력의 이름 목록(`VertexInputUsage::vertexInputs`)이다. 더할 것은 넷이다: 이름 상수 `SurfaceTileVertexInputName`, 정점 입력의 등록, 머티리얼 편집기의 쓰임 표의 행, 쿠커가 쓰임을 알아내는 패키지 태그. 태그가 없으면 물 바디가 가리킨 머티리얼이 이 정점 입력으로 쿠킹되지 않는다.
- 이름이 든 머티리얼만 이 정점 입력의 셰이더를 만든다. 나머지의 셰이더 수는 늘지 않는다.
- 렌더러의 `InstanceBatch`는 메시, 지형, 입자 가운데 하나를 전제한다. 입자처럼 메시가 없는 묶음의 종류를 더한다. GPU Scene의 행은 바디마다 하나다: 그림자를 받을지, 편집기에서 고를 때의 번호, 머티리얼이 읽는 Primitive 값이 거기서 온다.
- 새 정점 입력은 엔진 셰이더의 해시를 바꿔 시험 콘텐츠를 다시 쿠킹해야 한다. 묶음 하나에 모아서 들인다.

기능이 `PrepareView`에서 타일 묶음(머티리얼, 밀도, 인스턴스 범위 또는 간접 인자)을 내면 렌더러가 그 머티리얼의 pass로 그린다. 물이면 물 pass이고, 일반 shading model이면 보통 pass다.

## 6.3 view의 자원(WE3)

기능은 view마다 읽기 전용 자원을 준다: 구조 버퍼 둘, 2D 배열 텍스처 둘. 머티리얼 생성 코드는 문맥 비트가 켜졌을 때만 이 자리를 읽는다. UE의 View uniform `WaterIndirection`, `WaterData`, 물 정보 텍스처에 해당한다.

- 비트는 `MaterialContextFeature::Water`(13번, 이미 예약됨)를 쓴다. 다른 플러그인이 쓸 때를 위해 자원은 물 이름이 아니라 `SceneFeatureData`로 부른다. 지금은 비트 하나에 기능 하나다.
- **공급을 켜는 pass.** 공급하지 않는 pass와 이 비트를 쓰는 머티리얼의 조합은 컴파일이 거부된다. 지금은 `MATERIAL_SUPPLY_WATER`를 켠 pass가 하나도 없다. World Position Offset이 이 자원을 읽으므로 정점을 계산하는 pass는 모두 켜야 한다: 물 pass, 물의 깊이와 velocity(6.4절), custom depth, 편집기의 고르기와 외곽선, 머티리얼 미리보기. 수중 화면을 위해 후처리 pass도 켠다.
- 머티리얼 pass의 자원 자리에 버퍼 둘과 배열 텍스처 둘이 더 들어가는지는 WAT0a에서 먼저 확인한다.
- 주지 않은 view에는 빈 버퍼와 검은 텍스처를 건다. 첫 float4가 0이면 "없음"이다.
- 광선 장면의 hit와 Radia의 카드 그리기도 같은 자리를 읽는다. 물은 둘 다에 넣지 않는 것이 기본이다.

## 6.4 물 shading model의 빈칸(WE5)

렌더러 32.13절이 후속으로 적어 둔 것 가운데 물 시스템에 필요한 것이다.

| 항목 | 지금 | 필요한 까닭 | 단계 |
|---|---|---|---|
| velocity | 물 픽셀의 velocity가 0 | 파도가 움직이면 TAA와 업스케일러에서 번진다 | WAT3 |
| depth prepass | 없음 | 겹친 파도의 뒷면이 먼저 그려진다. UE `r.Water.SingleLayer.DepthPrepass` | WAT3 |
| MSAA view | 물을 그리지 않음(Error 한 번) | 편집기의 MSAA view에서 바다가 사라진다 | WAT3 |
| 굴절 culling | 없음. 물보다 앞인 표본을 빼는 깊이 거르기는 이미 있다(`SingleLayerWater.rsh`) | 물에 가린 것까지 굴절 계산을 한다 | WAT11, 잰 뒤 |
| 수면 SSR(RS9d3d) | 트렁크에 없음(`wip/sky-*` 브랜치에만 있음) | 물의 모습을 가장 크게 바꾼다 | 렌더러가 정함. WAT4의 화면 확인 전 |
| 구름 합성의 물 아래 순서 | 물 위 순서만 있음(44.5f절 VC6j) | 물속에서 안개와 구름이 물 앞에 그려진다 | WAT9 |
| 타일 분류 합성, 낮은 해상도 그리기 | 없음 | 비용 | WAT11, 잰 뒤 |
| 물 아래에서 본 수면(전반사, 뒷면) | 없음 | 잠수 | WAT9 |

물의 깊이를 그리는 pass는 이미 하나 있다: virtual shadow map이 물 위의 그림자를 받으려고 custom depth 셰이더로 그린다(`SingleLayerWaterDepth.h`). prepass를 따로 더하면 물을 두 번 그린다. 둘을 한 pass로 합쳐 깊이와 velocity를 함께 쓰고, `SurfaceTile` 묶음도 이 길을 탄다.

MSAA view는 물을 단일 표본으로 그려 합친다. UE의 forward MSAA도 물의 굴절용 장면 색은 resolve한 것을 읽는다.

## 6.5 카메라와 물(WE4)

`ViewDesc`에 매질의 상태를 더한다.

```cpp
enum class ViewMediumIntersection : uint8 {
    Outside,      // near plane 전체가 물 밖이다
    Possible,     // near plane이 수면을 가로지를 수 있다
    Inside        // near plane 전체가 물속이다
};
// ViewDesc: mediumIntersection, mediumDepth(카메라의 잠긴 깊이 cm)
```

**판정**은 `Water` 모듈이 프레임마다 view마다 한다. 서로 다른 값 셋을 낸다. UE `ComputeUnderwaterPostProcess`와 같은 규칙이다.

1. 카메라를 둘러싼 반지름 100 cm 안의 바디를 모은다. 파도가 있는 것 먼저, `overlapMaterialPriority`가 큰 것 먼저 본다. 제외 볼륨 안이면 그 바디를 뺀다.
2. 바디마다 카메라 자리에서 한 번 묻는다. `h`는 파도를 뺀 수면 − 카메라의 높이, `d`는 카메라에서 near plane 모서리까지의 거리다.
3. `|h| − d ≤ 최대 파고`인 바디가 하나라도 있으면 `Possible`이다. 없고 `h − d > 최대 파고`인 것이 있으면 `Inside`, 나머지는 `Outside`다.
4. **카메라가 물속인가**(`mediumDepth`): 파도까지 넣은 잠긴 깊이다. 0보다 크면 물속이다.
5. **수중 화면을 켜는가**: 잠긴 깊이가 0 이상이거나, 수면이 카메라 위아래 `max(최대 파고, 감쇠 × 10 cm)` 안이면 켠다. 물 밖이라도 마루가 화면을 가릴 수 있어 넉넉하게 잡는다.

UE는 수중 머티리얼이 없는 바디를 1번에서 빼서, 머티리얼을 비우면 깊이와 소리까지 사라진다. Rocks는 5번에서만 뺀다.

**그리기.** 물보다 안개를 먼저 그릴지는 세 상태가 아니라 4번이 정한다.

- 카메라가 물 밖: 지금과 같다. 물 → 안개와 구름 → 반투명.
- 카메라가 물속: 빛줄기, 하늘, 안개, 구름 → **물속의 반투명** → 물 표면 → 수중 머티리얼. 렌더러는 반투명을 물속 것과 나머지로 나눠야 한다. 지금 있는지는 WAT9를 시작할 때 확인한다.
- `Possible`인데 카메라는 물 밖: 화면 아래쪽이 물에 걸친 드문 경우다. 물 없는 장면에도 구름을 한 번 합성해, 수면 아래로 보이는 쪽에 구름이 빠지지 않게 한다.

수중 머티리얼은 픽셀마다 수면 위인지 아래인지를 물 정보 텍스처와 파도로 판정해, 걸친 화면을 수면을 따라 나눈다.

**수중 화면**은 바디의 `underwaterMaterial`을 후처리 머티리얼로 그리고, `underwaterPostProcess`의 후처리 설정(노출, 색 보정)을 함께 섞는다. 머티리얼에는 깊이에 따른 흡수, 산란, 굴절의 흔들림, 수면의 경계선(meniscus)을 넣는다. 강도는 `blendWeight`로 섞는다. 경로 추적에서는 하지 않는다(물 매질을 경로가 직접 지난다).

판정은 view마다 따로 한다. UE는 World 하나에 둔 깊이를 view마다 덮어써서, 화면 분할에서는 마지막 view의 값이 남는다.

**소리**: 카메라가 아니라 듣는 자리(listener)로 따로 판정한다. 듣는 자리가 파도까지 넣어 실제로 잠기면 `WaterWorldSubsystem`이 이벤트를 낸다. 수중 머티리얼이 없는 바디에서도 낸다. 오디오가 이 이벤트로 저역 필터를 건다. 거는 일은 게임이 정하고, 기본은 아무것도 하지 않는다.

## 6.6 Virtual shadow map과 간접광

- 물은 그림자를 드리우지 않는다. 물 위에 지는 그림자는 물의 깊이로 받는다. VSM에서 물 깊이를 표시하는 일은 이미 있는 `SingleLayerWaterDepth.h`를 쓴다.
- 수면은 Radia의 카드와 distance field에 넣지 않는다(UE와 같다). 물에 비치는 반사는 장면과 같은 방법으로 한다. 장면이 Radia 반사를 쓰면 물도 Radia이고, SSR이면 SSR, 그다음 하늘과 반사 캡처다(UE `r.Water.SingleLayer.Reflection` 1과 같다). 설정으로 낮은 방법을 고정할 수 있다. 물이 Radia 반사를 받을 수 있는지는 렌더러에 묻는다(11.7절).

## 6.7 모바일과 낮은 품질

대상 타깃은 Windows와 Linux다. 품질 묶음에 물을 넣는다.

| 품질 | 달라지는 것 |
|---|---|
| Low | SSR 끔, 밀도 두 단계 낮춤, 파도 8개까지, 얕은 물 시뮬레이션 끔 |
| Medium | 밀도 한 단계 낮춤, 파도 16개까지 |
| High | 기본 |
| Epic | 정보 텍스처를 구역이 정한 크기 그대로, 시뮬레이션 512 |

낱낱의 값은 CVar로도 바꾼다: 밀도와 단계의 치우침, 정보 텍스처의 최대 크기, 바닥을 그릴 때의 지형 mip, 수중 화면, 얕은 물의 켜기와 해상도와 힘의 개수.

파도 수를 줄이는 것은 화면에만 적용하고, 큰 파도부터 남긴다. 질의와 부력은 늘 모든 파도를 쓴다. 줄인 화면에서 배가 조금 떠 보일 수 있으므로, 남긴 파도의 진폭 합이 전체의 90%보다 작으면 수를 더 늘린다.
