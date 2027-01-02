# 파이프라인 미리 준비 설계 — 6. 장면에서 모으기(PPW4)

[목차](README.ko.md)

## 6. 장면에서 모으기(PPW4)

### 6.1 그리기와 같은 함수로 요청을 만든다(PPD4)

미리 만든 키가 그릴 때의 키와 한 byte라도 다르면 쓸모가 없다. 그래서 요청을 만드는 코드를 하나만 둔다. `recordMaterialDraws`에 섞여 있는 셰이더 고르기(`ChooseMaterialPassShaders`), 정점 배치(`BuildMaterialVertexLayout`), 고정 상태(`SetMaterialPassState`)를 순수 함수 하나로 뺀다.

`DrawItemKey`만으로는 키가 정해지지 않는다. 나머지는 묶음을 만들 때(`InstanceBatches.cpp`) 행에서 붙는다. 이 값을 변형으로 묶어 넘긴다.

```cpp
// view와 pass가 정하는 값이다. 물체와 무관하다.
struct MaterialPassConfig { /* pass, gbuffer, attached, layered, prepass, viewSamples, 형식들 … */ };

// 행이 정하는 값이다. 묶음 만들기와 모으기가 같은 함수로 얻는다.
struct MaterialDrawVariant {
    graphics::CullMode cull;            // 양면 그림자·뒷면 그리기·거울상 인스턴스를 반영한 값
    DeformedMeshInput vertexInput;      // 정적·skin·morph·cloth·spline·입자
    StaticLightingKind staticLighting;  // 없음·라이트맵·볼륨
    RenderStencilMask customStencilMask;
    bool virtualTextureFeedback;
};

Result<GraphicsPipelineRequest> BuildMaterialPipelineRequest(
    const MaterialPassConfig& config, const DrawItemKey& item, const MaterialDrawVariant& variant,
    MaterialGpu& material, const RenderMesh* mesh, MaterialVertexLayout& layout) noexcept;
```

- **한 행이 변형을 여럿 가질 수 있다.** 거울상과 보통 인스턴스가 섞인 행은 cull이 둘이다.
- **대체 그리기는 섞인 조합이다.** 엔진 기본 머티리얼로 바꿔 그릴 때 셰이더는 기본 머티리얼의 것이고 고정 상태는 원래 머티리얼의 것인 경로가 있다(`RendererGpu.cpp` `recordMaterialDraws`의 `passState.material`). 모으기도 두 머티리얼을 따로 받는다.
- **중복은 완성된 캐시 키로 없앤다.** 몇 칸만 골라 비교하면 블렌드나 스텐실이 다른 요청이 하나로 합쳐진다. 물체마다 키를 만드는 비용이 크면 (메시 배치, 머티리얼, 변형, pass 설정)을 앞 단계 필터로 쓴다.

위치 전용 pass(`PipelineFor`, `VertexInputPositionPipelineFor`), 지형(`TerrainMaterialPipelineFor`), Polyte(`RecordPolyteBinDraw`·`RendererPolyteListPass.cpp`)도 같은 방식으로 각자의 요청 함수를 하나씩 갖는다.

항목이 없는 그리기 전용 pass는 다른 항목에서 나온다.

| pass | 나오는 곳 |
|---|---|
| `VoxelMaterial`, `RadiaCardCapture`, `LightmapDensity` | `BasePass` 항목 |
| `TranslucentShadowDepth`, `TranslucencyVolumeMark` | `Translucent` 항목 |
| `EditorSelection` | `HitProxy`·`HitProxyTranslucent` 항목 |
| `RuntimeVirtualTexture` | 가상 텍스처에 그리는 행의 section |

### 6.2 pass 설정 모으기

pass 설정은 셋에서 정해진다.

1. **view 설정과 장치 능력.** 렌더 경로, MSAA, prepass, 다층 저장, 굴절, 그림자, custom depth.
2. **장면의 상태.** 볼륨 라이트맵이 켜졌는가. 이 값이 바뀌어도 그리기 항목은 다시 만들어지지 않으므로 설정 쪽에 둔다.
3. **화면의 내용.** GBuffer D·E는 그 view에 보이는 묶음과 지형이 쓰는지를 보고 켠다(`RendererGBuffer.cpp` `ViewNeedsGBufferD`·`ViewNeedsGBufferE`). prepass도 가상 텍스처 피드백 때문에 켜질 수 있다.

3번 때문에 라이트맵 물체 하나가 화면에 들어오면 **다른 물체의** base pass 파이프라인까지 모두 바뀐다. 그래서 목록은 지금 화면이 아니라 **장면에 있는 행으로 만들 수 있는 조합 전부**다. D를 쓰는 행이 장면에 있으면 켬과 끔을 모두 넣고, 없으면 끔만 넣는다. base pass는 많아야 세 배(없음, D, D와 E)다. 실제 수는 PPW4에서 재서 적는다.

그리기 코드도 이 목록에서 자기 설정을 찾아 쓴다. 목록에 없는 설정으로 그리려 하면 Development에서 Error를 남기고 센다.

### 6.3 후보 항목과 그릴 항목을 나눈다(PPD8)

지금 `RebuildDrawItems`는 기다리는 section의 항목을 만들지 않는다. 그대로 두면 기다리는 물체가 무엇을 요청해야 하는지 알 수 없고, 기다리는 동안 설정이 바뀌면 새 요청이 나오지 않아 끝없이 기다린다.

- **후보 항목:** 머티리얼이 준비됐다고 보고 만든 항목이다. 머티리얼의 셰이더가 정해지면 바로 만든다. 텍스처를 기다리는 중에도 만들어, 텍스처와 파이프라인을 함께 기다린다.
- **그릴 항목:** 지금의 항목이다. 후보 가운데 판정이 `Own`이나 `EngineDefault`인 section의 것이다.

모으기와 재판정은 후보에서만 한다. 후보를 따로 저장할지 같은 배열에 표시를 둘지는 구현이 정한다.

모으는 때는 셋이다.
- 행의 후보가 다시 만들어졌을 때(추가, 머티리얼·메시 교체): 그 행만.
- pass 설정 목록에 새 설정이 생겼을 때: 모든 행을 새 설정으로만.
- 셰이더 집합이 바뀌었을 때: 모든 행. 코드가 같으면 적중하므로 실제 컴파일은 바뀐 것뿐이다.

모으기 비용은 PPW1 통계에 함께 넣는다. 보기 모드와 에디터 pass(`Wireframe`·`HitProxy`·`HitProxyTranslucent`·`EditorSelection`·`LightmapDensity`)는 `Low`로 요청하고 물체를 기다리게 하지 않는다. Shipping에서는 요청하지 않는다.

### 6.4 section을 거치지 않는 머티리얼 그리기

머티리얼로 그리지만 section 판정을 거치지 않는 경로다. 경로마다 정한다. "기다려서 만든다"는 lane이 멈춘다는 뜻이고, 드물고 수가 적어 받아들인다.

| 경로 | 모으는 때 | 준비 전 |
|---|---|---|
| 입자(`ParticleDrawTable`) | 효과의 그리기가 등록될 때 | 그 묶음을 모든 pass에서 뺀다 |
| 데칼(`RendererDecals`) | 데칼 추가·머티리얼 교체 | 그 데칼을 모든 단계에서 뺀다 |
| 지형 | 지형 추가·머티리얼 교체 | 엔진 기본 머티리얼로 그린다. 땅은 비우지 않는다 |
| 지형 풀 지도(`RendererTerrainGrass`) | 요청이 들어올 때 | 요청을 다음 프레임으로 미룬다 |
| render target 그리기(`RendererTargetDraws`) | 요청이 들어올 때 | 요청을 다음 프레임으로 미룬다. 순서는 지킨다 |
| 후처리 머티리얼(`RendererPostMaterials`) | view 설정에 나타날 때 | 그 효과를 뺀다. capture는 미룬다 |
| 광원 함수(`RendererLightFunctionAtlas`) | 광원 추가·머티리얼 교체 | 기다려서 만든다. 함수 없는 광원이 번쩍이면 안 된다 |
| 볼륨 구름(`RendererVolumetricCloud`) | 구름 추가·머티리얼 교체 | 기다려서 만든다 |
| 이종 볼륨(`RendererHeterogeneousVolume`) | 볼륨 추가·머티리얼 교체 | 그 볼륨을 뺀다 |
| 광선 적중(`RendererGpuRayHit`) | 광선 장면에 든 머티리얼이 바뀔 때 | 지금의 `NotReady` 길 |
| 가상 텍스처 페이지(`RuntimeVirtualTextureDraws`) | 6.1절 표 | 페이지를 미루고 다시 굽는다. 지금은 section 판정도 보지 않으므로 함께 고친다 |
