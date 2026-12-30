# UiDemo 갤러리 콘텐츠

UiDemo Effects 탭 "UI Material"·"Asset Brush" 묶음이 쓰는 UI 머티리얼·텍스처와 Text 탭 "FONT ASSET" 묶음이 쓰는 글꼴이다([UiToolkit 41.15절](../../../Docs/Design/UiToolkit/41-EditorDialogsAndUiMaterial/41.15-B7Design.ko.md), [41.16절](../../../Docs/Design/UiToolkit/41-EditorDialogsAndUiMaterial/41.16-AssetBrushDesign.ko.md), [글꼴 14.7절](../../../Docs/Design/Font/14-Ft4Design.ko.md)). 원본(`Sources/`)과 임포트 결과(`Content/*.rasset`)는 저장소에 있고, 쿠킹 결과(`Saved/`)와 임포트 캐시(`Intermediate/`)는 gitignore다.

| 에셋 | 원본 | 내용 |
| --- | --- | --- |
| `/Game/Textures/T_UiPlaceholder` | `Sources/Placeholder.png` | 4×4 흰색 자리표시 — `M_UiRetainerRipple` Surface 파라미터 기본값(텍스처 파라미터 노드는 기본 텍스처가 필요하다) |
| `/Game/Textures/T_UiSample` | `Sources/UiSample.png` | 64×64 네 사분면(왼쪽 위 빨강·오른쪽 위 초록·왼쪽 아래 파랑·오른쪽 아래 흰색) — 텍스처 에셋 brush 줄과 self-test 픽셀 판정 |
| `/Game/Textures/T_UiGlassDrop` | `Sources/GlassDrop.png` | 128×128 물방울 덮임(알파, RGB 흰색). `distanceField` 켬·spread 32라 192×192 R16Float 거리장으로 쿠킹된다 — "Liquid Glass (asset)" 줄과 self-test 195–197([UiToolkit 43.8절 16](../../../Docs/Design/UiToolkit/43-LiquidGlass.ko.md)) |
| `/Game/Materials/M_UiTimeGradient` | `Sources/Materials/M_UiTimeGradient.rmaterial` | Translucent, 머티리얼 시간으로 흐르는 가로 그라디언트 |
| `/Game/Materials/M_UiProgress` | `Sources/Materials/M_UiProgress.rmaterial` | Translucent, `Progress`(기본 0.5)까지 `FillColor`로 채운 진행 막대 |
| `/Game/Materials/M_UiRetainerRipple` | `Sources/Materials/M_UiRetainerRipple.rmaterial` | AlphaComposite, retainer 표면(`Surface`)을 `Strength`(기본 0.02) 사인 물결로 흔든다(Clamp sampler) |
| `/Game/Materials/M_UiNoise` | `Sources/Materials/M_UiNoise.rmaterial` | Translucent, LUT Noise 둘(Simplex - Texture Based, Fast Gradient - 3D Texture)로 세 색을 섞는다 — 내장 팩 noise 텍스처 공급 확인([UiToolkit 41.17절](../../../Docs/Design/UiToolkit/41-EditorDialogsAndUiMaterial/41.17-NoiseSystemTextures.ko.md)) |
| `/Game/Fonts/RobotoCondensed_BoldItalic` | 엔진의 `TestFontRoboto` | 라틴 face, LazyLoad(처음 쓸 때 전체를 읽는다) |
| `/Game/Fonts/NanumGothic_ExtraBold` | 엔진의 `TestFontNanumGothic` | 한글 face, Stream(필요한 부분만 읽는다) |
| `/Game/Fonts/RobotoArabic` | 엔진의 `TestFontGenerated`(`ttc`) | 아랍 face(두 번째 하위 face), Inline(에셋과 함께 읽는다) |
| `/Game/Fonts/GalleryFont` | 없음 | 위 셋을 문자 구간으로 조합한 글꼴 |

글꼴 원본은 복사하지 않는다. 임포트 기록이 엔진 원본 루트로 `Engine/Source/ThirdParty`의 파일을 가리킨다.

## 쿠킹

UiDemo는 `Saved/Cooked/<프로파일>`에 `CookedManifest.rman`이 있으면 그 쿠킹의 셰이더를 붙이고 머티리얼을 읽는다(Release 제외). 셰이더나 머티리얼 형식을 바꾼 뒤에는 다시 쿠킹한다 — 낡은 쿠킹은 `--self-test`가 종료 코드 16으로 실패한다.

```sh
# 저장소 루트에서, Commandlet 대상을 빌드한 뒤
cd Programs/UiDemo/GalleryContent
../../../out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe asset-cook --profile=Windows --project=.
```

다른 쿠킹 루트는 `UiDemo --gallery-content=<루트>`로 넘긴다.

## 다시 임포트

원본을 고친 뒤 이 폴더에서 `asset-reimport`로 기록된 원본·번역기를 다시 돌린다(id·참조는 그대로). Git Bash는 `MSYS_NO_PATHCONV=1`로 `/Game` 경로 변환을 끈다.

```sh
cd Programs/UiDemo/GalleryContent
export MSYS_NO_PATHCONV=1
CMD=../../../out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe
$CMD asset-reimport /Game/Materials/M_UiProgress
```

형식이 바뀌어 `.rasset`을 원본에서 새로 만들 때는 지운 뒤 같은 id로 임포트한다. 텍스처는 머티리얼이 id로 참조하므로 먼저 만든다.

```sh
$CMD asset-import /Game/Textures/T_UiPlaceholder Sources/Placeholder.png --asset-id=0b70a001-5c3e-4d21-9f6a-0000000000a1
$CMD asset-import /Game/Textures/T_UiSample Sources/UiSample.png --asset-id=0b70a001-5c3e-4d21-9f6a-0000000000a2
$CMD asset-import /Game/Textures/T_UiGlassDrop Sources/GlassDrop.png --asset-id=0b70a001-5c3e-4d21-9f6a-0000000000a3
$CMD asset-set /Game/Textures/T_UiGlassDrop distanceField=true distanceFieldSpread=32
$CMD asset-import /Game/Materials/M_UiTimeGradient Sources/Materials/M_UiTimeGradient.rmaterial --asset-id=9c303723-b73b-436d-912a-a595d7d1820f
$CMD asset-import /Game/Materials/M_UiProgress Sources/Materials/M_UiProgress.rmaterial --asset-id=85351bfd-33ca-4311-9dc3-acfb7bf0d8ee
$CMD asset-import /Game/Materials/M_UiRetainerRipple Sources/Materials/M_UiRetainerRipple.rmaterial --asset-id=5f0f35d9-cb09-43c2-b3fd-c81a0f89f034
$CMD asset-import /Game/Materials/M_UiNoise Sources/Materials/M_UiNoise.rmaterial --asset-id=c1d7e5a2-4b38-4f6e-9a21-6f3b8d0e4c57
```

글꼴 넷은 명령 하나가 고정 id로 쓴다. 있는 것을 다시 쓰려면 `--replace`를 붙인다.

```sh
$CMD ui-gallery-content --project=.
```

머티리얼 원본은 텍스트 그래프(`rocks.material-source`, MaterialSystem 4장)다. 노드·핀 이름은 그 장과 같다.
