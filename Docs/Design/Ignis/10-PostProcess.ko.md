# Ignis — 10. 후처리

[목차](README.ko.md)

## 10. 후처리

누적(7.6절)이 끝난 할당마다 아래 순서로 처리한다. 모든 단계는 결정적이다. denoise만 10.3절의 조건이 붙는다.

| 순서 | 단계 | 입력 → 출력 | UE 대응 |
| --- | --- | --- | --- |
| 1 | 무효 texel 표시 | 누적 값 → 덮음·유효 표시 | GPU Lightmass `IsMapped`·뒷면 판정 |
| 2 | denoise 앞 채우기 | 무효 texel에 이웃 값 | `GL/LightmapDenoising.cpp:204–254` |
| 3 | denoise(선택) | 실수 값 → 실수 값 | `GL/LightmapDenoising.cpp:274–343` |
| 4 | 여백 채우기 | (res − 2)² → res² | `LM/Lighting/TextureMapping.cpp:3505` `PadTextureMapping` |
| 5 | 인코딩 | 실수 값 → byte(9장) | `LM/Lighting/LightmapData.cpp:98–412` |
| 6 | atlas 배치·mip·dilation | byte → atlas 텍스처 | `EN/Private/LightMap.cpp:942–1100` |
| 7 | 압축 | 쿠킹 때 | `EN/Private/LightMap.cpp:1425–1640` |

### 10.1 무효 texel

- 덮이지 않은 texel(라이트맵 UV 삼각형이 닿지 않음, 7.2절)은 덮음 0이다.
- 표본점의 뒷면 hit 비율이 0.5를 넘는 texel(7.7절 유효성 — 벽 안에 든 texel)은 무효다. 무효 texel도 덮음 0으로 바꾼다. 값을 버리고 이웃에서 채운다. 검은 texel이 새어 나오지 않게 하기 위해서다.
- 2단계 채우기: GPU Lightmass와 같이 2번 반복한다. 반복마다 덮음 0인 texel이 8방향 이웃 중 처음 만난 유효 texel 값을 복사한다. 순서는 오른쪽 열을 아래·가운데·위, 가운데 열을 아래·위, 왼쪽 열을 아래·가운데·위다(UE가 마지막에 쓰는 이웃부터다). denoise 입력이 0으로 끌려가지 않게 하는 용도다. 이 texel은 denoise 뒤 다시 덮음 0으로 돌아간다(최종 채우기는 6단계 dilation).
- 무효 texel 수는 할당마다 빌드 보고에 남고, 덮인 texel의 3/4을 넘으면 IGN013(Warning, 인스턴스 경로 — 4.6절)을 낸다. 물체가 거의 묻혔거나 법선이 뒤집힌 경우다. 기준을 더 낮추면 정상 장면에서 늘 경고가 난다. 바닥에 놓인 상자는 묻힌 밑면만으로 16%이고, 두께 있는 방의 벽은 바깥 면 때문에 34–67%다(Cornell box에서 잼).

### 10.2 seam

라이트맵 UV chart 경계(같은 3D 변이 UV에서 두 곳으로 나뉜 변)의 값을 따로 맞추지 않는다(결정 IGD15). UE도 맞추지 않는다 — CPU·GPU Lightmass 모두 chart 경계를 여백 채우기·dilation으로만 다룬다. seam이 보이면 라이트맵 UV(5.3절 chart 잇기)나 해상도로 줄인다.

### 10.3 denoise

- 설정: World `LightBakeSettings.denoise` = `None`·`OnCompletion`(기본)·`DuringInteractivePreview`다(UE `EGPULightmassDenoisingOptions`). `OnCompletion`은 할당이 다 쌓인 뒤 할당 전체를 한 번 denoise한다. `DuringInteractivePreview`는 tile이 다 쌓일 때마다 그 tile을 denoise하고, 그 값이 미리보기(12.7절)와 최종 결과 모두가 된다. 완료 때 전체를 다시 하지 않는다(UE와 같다 — 전체 denoise는 `OnCompletion`일 때만, `GL/Scene/Scene.cpp:2158`, tile denoise는 `GL/LightmapRenderer.cpp:3090–3095`). tile denoise 입력은 그 tile 자신의 texel만이다(가장자리는 복제). 이웃 tile의 진행 상태와 무관하게 결정적이다. headless도 같은 설정이면 같은 방식이다(13.10절 동일성). 방식은 `denoiser` = `Oidn`(기본)·`FireflyRemover`다(UE `EGPULightmassDenoiser`의 `IntelOIDN`·`SimpleFireflyRemover`). UE와 같이 둘 중 하나만 돈다(`GL/Scene/Scene.cpp:2158–2179`).
- OIDN: Intel Open Image Denoise의 `RTLightmap` 필터다. CPU 장치만 쓴다(GPU 장치는 판·드라이버에 따라 결과가 달라진다). 색 계수(입사 조도)는 √ 톤매핑 후 걸고 제곱으로 되돌린다. 방향 SH(휘도 SH)는 `directional` 옵션으로 건다. UE와 같다(`GL/LightmapDenoising.cpp:7–63, 152–343`). 할당 크기는 64 단위로 올린 크기 등급마다 필터를 하나씩 재사용한다.
- FireflyRemover: 5×5 창의 유효한 texel(자기 포함) 75%보다 1.01배 이상 밝으면 중앙값으로 바꾼다(UE `SimpleFireflyFilter`, `:86–150` — 세부 14.15.4절).
- denoise하지 않는 것: 정적 그림자 SDF(UE도 하지 않음 — `GL/LightmapRenderer.cpp:3504–3506`), 볼륨 라이트맵. 하늘 가림 bent normal은 UE `DenoiseSkyBentNormal`(`:345–430`)과 같이 건다.
- 결정성: OIDN은 아키텍처마다 명령 집합 하나(x64 SSE4.2, Arm64 NEON)로만 만들고(IGD97), 스레드 수가 결과를 바꾸지 않는다(14.15.5절). 그래서 x64 기계끼리는 결과가 같다. tiling을 정하는 필터 `maxMemoryMB`는 기계 메모리와 무관한 고정값 2048로 둔다. denoiser의 신원(판, 원본·가중치 파일의 해시, ISPC 신원)은 할당 파일과 게시한 자료의 백엔드 판에 들어간다. 스레드 수 불변은 13.10절 시험으로 확인한다.
- OIDN은 ThirdParty에 둔다(14.4·14.15.5절). OIDN을 쓸 수 없는 빌드(플랫폼 미지원)에서 `denoise` = `OnCompletion`·`denoiser` = `Oidn`이면 굽기는 시작 전에 IGN014 오류다(조용히 끄지 않는다).

### 10.4 인코딩·mip·dilation·압축

- 인코딩은 9.1·9.3·9.4절 식 그대로이고 덮음 0인 texel은 인코딩 값과 함께 덮음 0을 기록한다.
- **여백 채우기**(5단계): 할당의 안쪽 (res − 2)² 값을 바깥 1 texel 테두리에 가장자리 복사한다(모서리는 모서리 값). UE `PadTextureMapping`과 같다.
- **atlas에 넣은 뒤 mip·dilation**: UE `GenerateLightmapMipsAndDilateColor`·`…Byte`(`EN/Private/LightMap.cpp:942–1100, 1101–1250`)와 같다.
  1. mip: 아래 단계를 2×2 상자 평균으로 만들되 덮인 texel만 덮음 가중으로 평균한다. UE와 같이 **인코딩된 byte 공간**에서 평균한다(UE 코드 주석의 todo 그대로 — 결과를 UE와 맞추기 위해 따른다).
  2. dilation: 모든 mip에서 덮음 0인 texel을 3×3 이웃 가중 {1, 255, 1; 255, 0, 255; 1, 255, 1} × 이웃 덮음으로 평균해 채운다(한 번).
  3. mip 채우기: 거친 mip부터 고운 mip으로, 아직 덮음 0인 texel에 한 단계 위 mip 값을 점 표본으로 복사한다.
- mip 수는 atlas 크기의 전체 mip 사슬이다. 텍스처 설정은 `mipGenSettings` = 기존 mip 유지(UE `TMGS_LeaveExistingMips`), sRGB 아님, LOD 그룹 `Lightmap`·`Shadowmap`.
- **압축**(`compressLightmaps` 참, UE `GCompressLightmaps`): 텍스처 파이프라인의 기본 압축 규칙으로 간다.

| 텍스처 | 원본 형식 | 압축(데스크톱) | 압축 끔 |
| --- | --- | --- | --- |
| HQ 계수 | RGBA8 | BC3(alpha 있음) | RGBA8 |
| LQ 계수 | RGBA8 | BC1(alpha 없음 — UE `CompressionNoAlpha`) | RGBA8 |
| 하늘 가림 | RGBA8 | BC3 | RGBA8 |
| AO mask(IG11) | G8 | BC4 | G8 |
| 정적 그림자 | G8·RGBA8 | 압축 없음(항상) | 같음 |

- 모바일 대상의 형식은 텍스처 파이프라인의 플랫폼 대응(BC3 → ASTC·ETC2 RGBA, BC1 → ASTC·ETC2 RGB)이 정한다. Ignis는 압축 설정만 준다.
- UE 근거: `EN/Private/LightMap.cpp:1433–1435`(하늘 가림), `:1511–1514`(AO mask BC4), `:1588–1589`(그림자 압축 없음), `:1632–1634`(계수, LQ는 alpha 없음).

### 10.5 볼륨 라이트맵

- 무효 표본점(벽 안)은 9.5.1절대로 이웃 유효 값으로 채운다. 벽돌 테두리(패딩 1)는 이웃 벽돌의 값으로 채운다(UE `CopyPaddingFromUniqueData`와 같은 뜻).
- 인코딩은 9.5절 층 형식 그대로다. 압축·mip은 없다(UE와 같다).
- `volumeLightmapMaximumBrickMemoryMiB`(4.2절, 기본 30)를 넘으면 가장 고운 단계 벽돌을 기하에서 먼 것부터 거둔다. UE `TrimBricksForMemoryLimit`(`ED/Lightmass/ImportVolumetricLightmap.cpp:899`)와 같은 규칙이지만 표본을 뽑기 전에 한다(14.18.4절, IGD114). 거둔 수는 IGN024(Warning)로 남긴다. 상한은 맵 전체의 벽돌에 걸린다. 스트리밍 레벨은 고운 벽돌을 셀마다 읽고 내리므로(14.17.7절) 화면에 상주하는 양이 이보다 훨씬 적다. 큰 스트리밍 맵은 맵의 크기에 맞춰 올린다.
- 차례와 식은 14.18.7절이다.
