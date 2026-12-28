# 에디터와 지형

[Render target 텍스처 설계](README.ko.md)의 일부.

## 8. 에디터

- 텍스처 편집기가 이 타입도 연다. 압축 결과 대신 GPU 텍스처를 그대로 보인다. 처음에는 clear 색이다. mip, 층, 면, 노출은 지금 조작 그대로다. 정수 형식은 미리 보기 셰이더가 이미 따로 읽는다.
- 창을 열 때 알파 채널은 끈다. 장면을 담은 대상의 알파는 덮은 정도가 아니라서 그림이 투명하게 보인다(UE `InitTextureEditor`).
- 세부의 정보 행에는 가져온 크기와 원본 형식이 없다(원본이 없다).
- 콘텐츠 브라우저의 미리 보기 그림은 텍스처와 같은 길로 그린다(UE `UTextureThumbnailRenderer`도 같다). 에디터의 GPU 텍스처이므로 보통은 clear 색이다. 크기는 글로 쓰지 않는다.
- **정적 텍스처로 바꾸기.** 8.1절.
- **파일로 내보내기.** 8.2절.

### 8.1 정적 텍스처로 바꾸기

콘텐츠 브라우저에서 render target을 고르고 오른쪽 단추 메뉴의 "Create Static Texture"를 누르면 같은 폴더에 `<이름>_Tex`를 만든다. 이름이 차 있으면 다음 빈 이름을 쓴다. 여럿을 골랐으면 하나씩 만든다. 종류가 다른 render target을 함께 골라도 된다: 종류 넷을 묶는 추상 종류(`RenderTargetTexture`, `AssetKindDesc::isAbstract`)의 메뉴에 항목이 있고 종류 넷의 메뉴가 물려받는다. 되돌리기 한 번에 하나가 없어진다(에셋 만들기의 규칙 그대로다).

- 타입은 2D → `Texture2D`, 배열 → `Texture2DArray`, cube → `TextureCube`, volume → `VolumeTexture`다.
- 내용은 그 순간 GPU에 있는 값이다. 에셋을 고친 뒤 저장하지 않았으면 고친 모양의 것이고, 아무도 그리지 않았으면 clear 색이다.
- 이미지(층, 면, 깊이)는 한 틱에 모두 요청한다. 프레임을 나누면 레벨이 프레임마다 그리는 대상에서 층마다 다른 때의 값이 섞인다. 그래서 읽는 동안 텍스처 하나 크기의 CPU 메모리를 더 쓴다.
- 요청은 몇 프레임 뒤에 끝난다. 그동안 셸이 프레임을 계속 돌리게 하고, 끝나면 에셋을 만든다. 프로젝트를 바꾸거나 에디터를 끝내면 남은 요청은 버린다.
- mip 0만 옮기고 새 텍스처는 mip을 만들지 않는다(`NoMipmaps`). UE의 메뉴도 `CTF_AllowMips` 없이 만들어 mip이 하나다. 필요하면 텍스처 편집기에서 켠다. 필터, 주소, 텍스처 그룹은 옮기지 않고 새 텍스처의 기본값이다(UE `ConstructTexture`도 같다).
- 텍스처 빌드가 받지 않는 크기(268,435,456 texel, 모든 층을 더한 수)를 넘으면 읽기 전에 `CapacityExceeded`로 끝난다. 읽으면 모든 이미지가 메모리에 오르기 때문이다.
- 엔진 콘텐츠의 폴더에는 만들 수 없다. 읽기 전에 알린다.

원본 형식은 값을 잃지 않는 것으로 고른다. 압축 설정은 UE와 같다(`UTextureRenderTarget::UpdateTexture`: R16f와 R32f는 HalfFloat, 그 밖의 float는 HDR, 나머지는 Default).

| render target | 원본 형식 | 압축 | sRGB |
| --- | --- | --- | --- |
| R8 | G8 | Default | 끔 |
| RG8 | RGBA8(B 0, A 255) | Default | 끔 |
| RGBA8 | RGBA8 | Default | 끔 |
| RGBA8Srgb | RGBA8 | Default | 켬 |
| R16Float | R16F | HalfFloat | 끔 |
| RG16Float | RGBA16F(B 0, A 1) | HDR | 끔 |
| RGBA16Float | RGBA16F | HDR | 끔 |
| R32Float | R32F | HalfFloat | 끔 |
| RG32Float | RGBA32F(B 0, A 1) | HDR | 끔 |
| RGBA32Float | RGBA32F | HDR | 끔 |
| RGB10A2 | RGBA16 | Default | 끔 |
| R32Sint, R32Uint | 받지 않는다 | | |

R8은 원본이 회색 하나라서 텍스처의 색 채널 셋이 모두 R이고 알파는 1이다. render target은 R에만 값이 있다. UE도 같다.
RGB10A2는 채널을 `round(v * 65535 / 1023)`(알파는 `v * 21845`)으로 넓힌다.

### 8.2 파일로 내보내기

같은 메뉴의 "Export to File..."이다. 하나를 골랐고 앞의 내보내기(읽기부터 저장 창까지)가 끝났을 때 켜진다. 2D render target에만 있다. UE는 cube를 `.hdr`로도 쓰는데, Rocks에는 HDR 인코더가 없다. 배열, cube, volume은 정적 텍스처로 바꾼다.

- R8, RG8, RGBA8, RGBA8Srgb는 8 bit PNG, RGB10A2는 16 bit PNG다. R8은 회색 PNG이고 RG8은 B 0, A 255를 채운다. 값은 그대로 쓴다: sRGB 형식은 이미 인코딩된 byte이고, 선형 형식은 선형 값이 그대로 들어간다(UE의 파일 내보내기도 감마를 바꾸지 않는다).
- float는 EXR이다. 채널은 있는 것만 쓴다(R, RG, RGBA). 16 bit는 half, 32 bit는 float이고 압축은 Zip이다. UE는 RGBA16f와 RGBA32f만 EXR로 쓰고 나머지 float를 8 bit PNG로 줄인다. Rocks는 줄이지 않는다.
- 파일 형식은 render target의 형식이 정하고 사용자는 고르지 않는다. 대화상자의 필터는 그 하나다. 다른 확장자를 써도 확장자를 바꾸지 않고 그 이름에 쓴다.
- 먼저 읽고 나서 대화상자를 연다. 형식을 알아야 필터를 정할 수 있고, 항목을 누른 때의 내용이 파일이 된다. 파일은 다 쓴 뒤에 이름을 바꿔 넣으므로 실패해도 있던 파일이 남는다.
- 대화상자의 부모 창은 메뉴를 연 브라우저의 창이다. 그 창을 알도록 에셋 문맥 메뉴의 문맥(`AssetContextMenuContext`)에 메뉴를 연 요소를 더한다.

### 8.3 막힌 경우와 알림

- 정수 형식은 읽기 전에 받지 않는다고 알린다. 메뉴를 열 때는 에셋을 읽지 않으므로 항목은 켜져 있다.
- 끝나면 만든 에셋 이름이나 파일 이름을 알린다. 실패하면 까닭과 Output Log 링크를 알린다. 실패는 셸이 장면을 그리지 않음(`NotReady`), 렌더 캐시가 만들지 못함(그 오류), 에셋 만들기와 파일 쓰기의 오류다.
- 전용 서버와 명령줄 도구에는 이 메뉴가 없다.

## 9. 지형(TN15의 render target 몫)

5장과 6장이 있으면 지형 쪽은 다음이다. 세부는 지형 문서에 새 장으로 적는다.

| 기능 | 방식 |
| --- | --- |
| 높이와 weight 내보내기(에디터) | 병합된 CPU 값을 대상 형식으로 바꿔 `UploadRenderTarget`으로 올린다. 형식은 UE의 것에 G16 자리의 `R32Float`을 더한다. R16Float은 정수 높이를 2048 위에서 잃으므로 받지 않는다. RGBA16f도 R만 쓰면 똑같이 잃는다. 그래서 RGBA16f의 기본은 R·G에 8 bit씩 나눠 담기이고, R만 쓰기를 고르면 값을 잃는다고 알린다. weight 내보내기는 UE에서 없앤 것이지만 파일 내보내기와 짝이 맞게 한다 |
| 높이와 weight 가져오기(에디터) | 읽어 온 값을 고른 edit layer에 한 Transaction으로 쓴다. 자리는 지형의 최소 좌표부터다(UE의 끝 좌표 문제를 따르지 않는다). 지형보다 작으면 높이는 겹치는 만큼, weight는 거절이다(UE와 같다) |
| 실행 중 그리기(`RenderHeightmap`, `RenderWeightmap(s)`) | GPU에 있는 heightmap과 weightmap을 그래프 pass로 대상에 그린다. 회전한 영역과 여러 weight를 UE처럼 받는다 |
| 텍스처 패치의 render target 소스(15.10절에서 미룬 것) | 병합이 CPU에서 되므로, 내용이 바뀌면 읽어 온 값을 패치 이미지로 쓴다. 내용의 번호는 `FinishRenderTargetWrite`가 올린다 |
