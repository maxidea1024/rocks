# 10. LS3 세부: forward와 반투명

[다층 표면](../LayeredSurface.ko.md)의 단계 LS3이다. 반투명과 Forward+ 불투명이 closure마다 조명하고, 반투명이 표면 뒤의 빛을 색으로 통과시킨다. 근거는 UE 5.8 `SH/Private/Substrate/SubstrateForwardLighting.ush`(전체), `BasePassPixelShader.usf` 2247–2313행(합성)과 2574–2700행(holdout), `TranslucentRendering.cpp`의 `GetTranslucentBlendState`, `MaterialExpressionSubstrate.cpp` 2039행부터(Unlit)다.

## 10.1 언제 closure를 내는가

| 머티리얼 | 조건 |
|---|---|
| 불투명·Masked | 저장 방식이 `Adaptive`일 때(8.9절). 같은 쿠킹 대상의 Forward+ base pass도 closure를 읽는다 |
| 반투명(AlphaHoldout 밖) | 뿌리가 slab이거나 slab만 흐르는 연산이면 늘 낸다(LSD25). 저장 방식은 closure 수의 상한만 정한다. `Blendable`이면 하나다 |
| 얇은 표면(`thinSurface`)의 반투명 | 내지 않는다. ThinTranslucent 모델의 경로를 그대로 쓴다 |
| 셰이딩 모델 노드가 뿌리인 머티리얼 | 내지 않는다. 지금 경로 그대로다 |

반투명 closure는 coverage가 1보다 작을 수 있으므로 늘 연산 트리의 무게를 쓴다(`MATERIAL_LAYERED_COMPLEX` 1). 모바일 forward는 저장이 늘 `Blendable`이라 불투명은 표면 하나이고, 반투명은 closure 하나다(UE 모바일과 같다).

생성 원문의 closure 함수는 pass가 `MATERIAL_PASS_LAYERED_SURFACE`를 켜면 컴파일된다. 다층 base pass, Forward+ 불투명 pass, 투명 pass가 켠다. `CombineMaterialLayeredClosures`는 뿌리 마디(coverage·투과)를 돌려준다. 연산이 없으면 첫 closure의 마디다.

## 10.2 forward 조명

`Layered/LayeredClosurePlacement.rsh`가 closure마다 slab과 자리(무게·위층 투과·거칠기)를 만든다. 다층 base pass의 묶기와 forward 조명이 함께 쓴다. `Layered/LayeredForwardLighting.rsh`가 보이는 closure를 돌며 조명하고 무게로 더한다. 직접광은 Deferred의 closure 조명과 같은 함수(`EvaluateDirectLighting`과 `LayeredSlabShading.rsh`)다.

| 항 | Forward+ 불투명 | 반투명 |
|---|---|---|
| 직접광 | closure마다. 물체별 그림자를 받는다 | closure마다. 정점 구름 그림자를 곱한다 |
| 하늘 확산 | SH × 확산색(부피·fuzz 포함) × 재질 AO의 다중 반사 × 화면 AO | 같음. 화면 AO는 1이고, Radia view는 간접광 볼륨을 쓴다 |
| 환경 반사 | 반사 capture와 하늘 × (F0 · scale + F90 · bias). 흐린 광택은 둘째 반사, 이방성은 법선을 꺾는다 | 같음. Radia view는 맨 위 closure만 앞층 반사를 받는다 |
| 화면 반사 | 맨 위 closure의 첫 lobe | 없음 |
| 화면 간접광, voxel 볼륨 | 화면 간접 확산광 | voxel 간접광 볼륨 × 무게로 더한 확산색 |
| 조명 방식이 볼륨·정점인 반투명 | — | 조명 볼륨(또는 정점 조명) × 무게로 더한 확산색. `Surface TranslucencyVolume`만 환경 반사를 더한다(LSD28) |
| 라이트맵 | 라이트맵 텍스처는 화소마다 한 번 읽고 closure마다 자기 법선으로 푼다. 하늘 확산과 같은 색·AO·fuzz 규칙이다(Renderer 30.6.5절). 이때 구운 하늘빛은 다시 더하지 않는다. 라이트맵이 없으면 볼륨 라이트맵을 같은 방법으로 읽는다. 구운 그림자 mask는 closure가 함께 쓴다(Renderer 30.7.6절) | — |
| 발광 | Σ 발광 × 무게 | 같음 |

- 반사 capture를 찍는 view는 closure를 거친 확산으로 바꾼다: 확산 += 0.45 · F0, F0 = 0, 거칠기 1, 흐린 광택과 이방성을 끈다.
- 반투명에서 빛을 통과시키는 산란은 얇은 부피뿐이다. Diffusion과 산란 profile은 화면 공간 산란이 없으므로 산란 없음이 된다(UE와 같다).
- 보기 모드는 표면 하나인 머티리얼과 같다. Unlit은 Σ (확산색 + 0.45 · F0) × 무게이고, Reflections는 거칠기 0에 직접광이 없다. 불투명의 Lighting Only는 발광을 뺀다.
- decal은 다층 base pass와 같은 함수(8.10절)로 Forward+ 불투명에만 적용한다.

## 10.3 합성

표면은 휘도 L(이미 무게를 곱한 값), coverage c, 투과 T(덮인 부분이 뒤의 빛을 통과시키는 비율, 색)를 낸다. 안개의 색을 F, 투과율을 f라 하면 배경 B는 다음과 같이 바뀐다.

- add = c · F + f · L
- mul = lerp(1, f · T, c)
- 결과 = add + mul · B

| 블렌드 모드 | 셰이더 출력 | 블렌드 |
|---|---|---|
| Translucent | (add, 1 − mean(mul)). 투과가 회색이 된다 | 색 One, InvSrcAlpha |
| TranslucentColoredTransmittance | 첫째 (add, 0), 둘째 (mul, 1). dual-source가 없는 형식은 Translucent와 같다 | 색 One, Src1Color |
| Additive | (f · L, 0). 안개 색을 더하지 않는다(LSD26) | One, One |
| AlphaComposite | T = 0, c = Opacity 핀. (add, 1 − mean(mul)) | One, InvSrcAlpha |
| Modulate | lerp(1, T, f · c). 빛을 내지 않는다 | DestColor, Zero |

| 머티리얼 | L | c | T |
|---|---|---|---|
| closure를 낸 slab | Σ 빛 × closure 무게 | 뿌리 마디의 coverage | 뿌리 마디의 시선 투과 |
| Unlit 노드 | 발광 × c | 무게 연산의 곱(없으면 1) | 노드의 `TransmittanceColor`(기본 1 — UE) |
| 그 밖이고 모드가 TranslucentColoredTransmittance | 표면 색 × Opacity | Opacity | 0 |

- 셰이딩 모델 노드가 뿌리인 머티리얼은 모드가 TranslucentColoredTransmittance일 때만 이 합성을 쓴다. 나머지는 지금 식 그대로다.
- Unlit 노드의 투과 기본값이 1이므로, 투과를 잇지 않은 Unlit 노드는 배경에 발광을 더하기만 한다. 배경을 가리려면 투과에 0을 잇는다.
- AlphaHoldout은 이 합성을 쓰지 않는다(LSD27).
- holdout과 굴절의 덮개는 c다. 굴절 IOR이 있으면 1로 바꾼다(28·46장 규칙 그대로).

**생성 정의와 traits.** 번역기는 이 합성을 쓰는 머티리얼에 `MATERIAL_COMPOSES_TRANSMITTANCE 1`과 traits `composesTransmittance`를 낸다. Unlit의 투과는 진입점 `EvaluateMaterialTransmittance`다. TranslucentColoredTransmittance는 형식 사실 `dualSourceBlending`을 읽어 `DUAL_SOURCE_COLOR_BLENDING_ENABLED`를 정한다. 렌더러는 블렌드 상태를 `TransmittanceBlendOf`로 고른다.

## 10.4 결정

| ID | 결정 |
|---|---|
| LSD25 | 반투명 slab은 저장 방식과 상관없이 closure로 조명한다. UE도 Blendable 프로젝트의 반투명을 Substrate forward로 조명한다. 표면 하나로 접으면 투과·F90·흐린 광택이 사라진다 |
| LSD26 | Additive는 안개 색을 더하지 않는다. UE 주석도 같은 규칙을 적지만 코드는 Unlit에만 적용한다. Rocks는 모두에 적용한다 |
| LSD27 | AlphaHoldout은 Opacity를 덮개로 쓰는 지금 경로를 유지한다. UE는 1 − mean(mul)을 쓰는데, Unlit 노드의 투과 기본값이 1이라 아무것도 가리지 않는다 |
| LSD28 | 조명 볼륨과 정점 조명은 closure마다 읽지 않고 무게로 더한 확산색에 한 번 곱한다. 방향이 있는 방식은 픽셀 법선을 쓴다. UE는 closure 법선마다 읽는다. 볼륨의 해상도에서 차이가 거의 없고 표본 수가 closure 수만큼 줄어든다 |
| LSD29 | Forward+ 불투명의 closure 여럿은 `renderPaths`에 `DeferredLayered`가 있을 때만 낸다. UE도 프로젝트의 저장 형식 하나가 forward의 closure 수까지 정한다 |

## 10.5 시험

| 시험 | 기대 |
|---|---|
| 번역 단위 시험 | 블렌드 모드와 뿌리마다 closure를 내는지, 정의·traits·진입점, Unlit 투과의 기본값과 Select·무게 |
| 생성 원문 컴파일 | 투명 pass와 Forward+ 불투명 pass가 dxc·fxc에서 컴파일된다(closure 하나와 여럿, 정점 조명과 볼륨 조명) |
| 블렌드 단위 시험 | 모드·합성·형식마다의 블렌드 상태 |
| GPU 시험 `LayeredSurface.Operators`(8.5절) | 연산 다섯의 뿌리 coverage와 투과가 손 계산과 같다. forward도 같은 함수를 쓰므로 따로 두지 않는다 |
| 화면 시험(장면 LS), 불투명 | Forward+ view가 decal이 없는 자리에서 slab 하나인 벽을 GBuffer 저장과 같게 그린다. closure 여럿을 쿠킹한 형식(LSD29)은 가로로 섞은 벽과 덮은 벽이 8.11절과 같은 무게 합을 낸다 |
| 화면 시험(장면 LS), 반투명 | Unlit 벽 앞에 세운 판 넷: 색 투과 부피(`M_LayerGlass`)는 배경 × T^(1 ÷ NoV), 절반 덮은 회색 부피(`M_LayerGlassGrey`)는 그 평균과 1의 가운데, Unlit 투과(`M_UnlitTransmittance`)는 배경 × 투과 + 발광, 절반 덮은 lit slab(`M_LayerHalfLit`)은 배경과 불투명 벽의 평균이다 |
