# 가상 텍스처 — 1. 범위와 UE 사실

[목차](README.ko.md)

## 1.1 범위

| 항목 | 처리 |
| --- | --- |
| 공용 기반(페이지 관리, 페이지 테이블, 물리 풀, 피드백) | 이 문서 3·4장 |
| 런타임 가상 텍스처(에셋, 볼륨, 페이지 그리기, 머티리얼 노드, 물체와 지형의 설정) | 이 문서 5–8장 |
| adaptive 페이지 테이블, 저장한 낮은 mip | 이 문서 9장. 뒤 단계다 |
| 스트리밍 가상 텍스처(`Texture2D::virtualTextureStreaming`) | 같은 기반 위의 다른 생산자다. 별도 문서에서 다룬다. 지금은 계약 필드로 남는다 |
| 라이트맵(Ignis), 메시 페인트 텍스처, 머티리얼 캐시 | 같은 기반을 쓸 수 있게만 한다. 각 문서가 정한다 |

목표는 다음 셋이 화면과 시험에서 함께 확인되는 것이다.

1. 지형의 layer 조합 결과를 가상 텍스처에 그리고, 지형 머티리얼이 그것을 읽어 픽셀마다의 layer 계산을 없앤다.
2. 길과 데칼 같은 메시를 가상 텍스처에만 그려 지형에 섞는다.
3. 바위와 풀이 지형의 색과 높이를 읽어 바닥과 이어진다.

## 1.2 UE 5.8 사실

약어: **R/** = `Engine/Source/Runtime/Renderer/Private/VT`, **E/** = `Engine/Source/Runtime/Engine`, **S/** = `Engine/Shaders/Private`.

### 에셋과 볼륨

1. `URuntimeVirtualTexture`(`E/Classes/VT/RuntimeVirtualTexture.h`)의 기본값: 타일 수 2^8 = 256, 타일 크기 256 texel(`TileSize` 2 → `1 << clamp(v + 6, 6, 10)`), 테두리 4 texel(`2 × clamp(v, 0, 4)`), 내용 종류 `BaseColor_Normal_Specular`, 압축 켬, `bSinglePhysicalSpace` 켬, `bPrivateSpace` 켬, `bAdaptive` 끔, `bContinuousUpdate` 끔, `RemoveLowMips` 0(0–5).
2. 볼륨에서 긴 축이 타일 수를 받고, 짧은 축은 `round(log2(긴 축 ÷ 짧은 축))`만큼 줄인다. 가장 높은 level은 `ceilLog2(최대 타일 수) − RemoveLowMips`다(`E/Private/VT/RuntimeVirtualTexture.cpp:335–355`).
3. 내용 종류마다 layer 수와 형식이 정해져 있다(`:376–538`). 2.4절 표가 이를 따른다.
4. 볼륨 component(`E/Classes/Components/RuntimeVirtualTextureComponent.h`)는 로컬 [0, 1]³ 상자를 변환으로 늘린 것이다. 로컬 XY가 UV이고 Z가 높이 범위다. 변환이 바뀌면 가상 텍스처를 통째로 다시 만든다(`E/Private/Components/RuntimeVirtualTextureComponent.cpp`의 `SendRenderTransform_Concurrent`).
5. 한 에셋을 두 볼륨이 쓰면 나중에 등록한 쪽이 갖는다. PIE가 끝나면 에디터의 볼륨이 다시 등록해 되찾는다(같은 파일 `OnRegister`).
6. `bHidePrimitives`는 장면 전체에 걸린다. 켠 볼륨이 하나라도 있으면 `Exclusive`인 물체를 모두 숨긴다(`Renderer/Private/RendererScene.cpp:3168`). 숨김은 view마다 정한다(`E/Private/PrimitiveSceneProxy.cpp:1324–1342·1559·1577·1659`):
   - 에디터 view에서는 고른 물체와, show flag `VirtualTexturePrimitives`를 켠 view의 물체는 보인다.
   - 그림자도 함께 빠진다. `bCastHiddenShadow`를 켠 물체의 그림자는 남는다.

### 요청과 풀

7. **피드백.** 화면 16×16 픽셀(`r.vt.FeedbackFactor` 16)마다 한 픽셀이 프레임마다 다른 자리에서 요청 하나를 적는다. 요청은 32 bit이고 x 12, y 12, level + 3이 4, 공간 4 bit다. GPU가 (페이지, 수) 쌍으로 모아 CPU로 읽는다(`R/VirtualTextureFeedbackResource.cpp`).
8. **요청 처리**(`R/VirtualTextureSystem.cpp`의 `GatherRequestsTask`):
   - 있는 페이지는 쓴 프레임만 고친다.
   - 가상 텍스처를 만들기 전 프레임의 피드백과, 잠근 페이지가 아직 없는 가상 텍스처의 요청은 버린다.
   - 없는 페이지는 가장 가까운 조상 타일을 먼저 잇는다. 그 조상보다 두 단계 자세한 페이지가 요청보다 거칠면 그것도 함께 요청한다(튀는 느낌을 줄인다).
   - 가장 거친 mip의 페이지는 늘 잠가 둔다. 잠글 페이지는 예산을 넘어도 모두 만든다(`R/UniqueRequestList.h:426–431`).
   - 다시 그릴 페이지가 예산을 먼저 쓰고, 남은 예산을 없는 페이지에 쓴다(`R/VirtualTextureSystem.cpp:2184–2196`). 없는 페이지의 순서는 생산자의 우선순위, 그다음 요청 수 × (1 + level)이다(`R/UniqueRequestList.h:398–400`).
   - 다시 그릴 페이지 가운데 오래 쓰지 않은 것은 풀지만, 잠근 페이지는 풀지 않는다(`R/TexturePagePool.cpp:155–159`).
9. **풀.** LRU로 재사용한다. 최근 15프레임(`r.VT.PageFreeThreshold`) 안에 쓴 타일은 빼지 않는다. 쓰는 타일의 비율이 0.95를 넘으면 mip bias를 (비율 − 0.95) × 0.2만큼 올리고 낮으면 그만큼 내린다. 상한은 4다. 잠근 타일이 0.65를 넘으면 bias를 0으로 둔다. 잠근 타일은 bias로 줄지 않기 때문이다(`R/VirtualTexturePhysicalSpace.cpp:20–290`).
10. **페이지 테이블.** 항목은 level 4 bit와 타일의 x, y다. 0은 비었다는 뜻이다. CPU가 만든 사각형 목록을 mip마다 거친 것부터 그린다.
11. **예산**(`E/Private/VT/VirtualTextureScalability.cpp`): 프레임마다 만드는 타일 2(에디터 32), 이어 고치기 1(에디터 8), 다시 그릴 타일을 옛 내용으로 두는 프레임 8. 풀 크기 기본은 64 MB다.
12. 페이지를 만들 수 있는 장면이 아니면 요청을 미룬다(`R/RuntimeVirtualTextureProducer.cpp:33`).

### 페이지 그리기

13. 볼륨의 위에서 아래로 보는 직교 투영이다. 깊이 시험이 없고, translucency 정렬 우선순위 순서로 그린다. 타일마다 물체를 frustum과 문턱 하나로 거르고 LOD를 고른다(`R/RuntimeVirtualTextureRender.cpp:1660–1790`). 문턱은 `VirtualTextureMinCoverage`가 0이 아니면 그것이고, 0이면 `VirtualTextureCullMips`다(`Renderer/Private/PrimitiveSceneInfo.cpp:1596`).
14. 정적 mesh batch를 그린다. 정적 batch가 없는 물체는 동적 mesh 요소를 모아 그린다(`:1772–1785`). Nanite 메시는 대체 메시로 그린다.
15. 블렌드는 `One, InvSrcAlpha`이고 색을 불투명도로 미리 곱한다. 쓰는 채널은 머티리얼이 연결한 출력으로 정한다. 연결한 출력이 없는 머티리얼은 그리지 않는다. 색 target의 alpha는 섞기에만 쓰고 결과에 남기지 않는다(`Zero, One`). 높이는 불투명도를 곱하지 않고 `Max`로 섞는다(`:596–865`). 높이는 세계 Z이고, 볼륨의 세계 bounds의 Z 범위로 나눠 적는다(`:2217–2219`).
16. 이 pass의 셰이더는 `RuntimeVirtualTextureOutput` 노드가 있는 머티리얼과 기본 머티리얼만 컴파일한다(`:569–573`). 종류는 여덟이지만 셰이더는 여섯이다: `BaseColor_Normal_Specular`와 두 YCoCg 종류가 하나를 함께 쓰고, 차이는 압축에서 만든다.
17. 그린 결과는 compute shader로 BC 블록을 만들어 풀에 복사한다.

### 읽기

18. 셰이더는 UV 변화량으로 level을 구하고, trilinear 대신 프레임마다 바뀌는 noise로 정수 level을 고른다(`S/VirtualTextureCommon.ush`). 두 level을 읽는 방식에서는 요청을 프레임마다 번갈아 적는다(`:395–403`). 비등방 필터는 기본으로 꺼져 있다(`r.VT.AnisotropicFiltering` 0).
19. 없는 페이지는 이은 조상을 읽고, 조상도 없으면 정해진 값을 쓴다.
20. 피드백을 쓰는 픽셀 셰이더는 이른 깊이 시험을 켠다. discard가 있으면 깊이 쓰기는 늦게 하는 방식(`DEPTHSTENCIL_EARLYTEST_LATEWRITE`)을 쓰고, 없는 컴파일러에서는 깊이 pass가 먼저 도는 것에 기댄다(`S/BasePassPixelShader.usf:2720–2752`). 데칼, 볼륨, UI, 후처리도 피드백을 쓴다.
21. 노드의 내용 종류와 에셋의 종류가 다르면 컴파일 오류다. 가상 텍스처를 끈 플랫폼에서는 상수가 된다. 값은 BaseColor (0, 0, 0), Specular 0.5, Roughness 0.5, Normal (0, 0, 1), WorldHeight 0, Mask 1, Displacement 0, Mask4 0이다.

### 물체의 설정

22. `UPrimitiveComponent`(`E/Classes/Components/PrimitiveComponent.h:908–939`): 가상 텍스처 목록, LOD bias(−7–8), cull mip(0–7), 최소 덮음(0–7), 주 pass 종류(기본 `Exclusive`).
23. 지형(`Landscape/Classes/LandscapeProxy.h:625–662`): 목록, 사각형으로 그리기(끔)와 고품질(켬), LOD 수 6, LOD bias 0, 주 pass 종류(기본 `Always`).
24. 물체가 더해지고 빠지고 움직이면 그 bounds가 덮는 페이지를 다시 그린다(`Renderer/Private/RendererScene.cpp:5868–6498`). 지형은 고친 범위를 직접 알린다.
