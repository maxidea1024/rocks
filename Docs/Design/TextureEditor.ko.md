# 텍스처 편집기(Texture Editor) 설계

텍스처 에셋을 더블클릭하면 열리는 편집기 창의 기준이다. 텍스처를 실제 쿠킹 결과로 보이고, 채널·mip·층·면을 골라 살펴보며, 설정을 고친다. 셸 계약은 [Rocks Strata](RocksStrata/README.ko.md) 33장(에셋 종류)·48장(미리보기 바탕)이, 텍스처 설정과 빌드는 [AssetSystem](AssetSystem/README.ko.md) 12장이 정한다.

상태: 개정 1(2026-12-22 — 첫 판, 사용자 지시 "매터리얼, 텍스쳐 에디터에서 미리보기가 아직 구현이 안되어 있음").

## 1. 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor/TextureEditor/Private` 아래다.

| 사실 | 근거 |
|---|---|
| 배치는 왼쪽 Viewport(탭 줄 숨김, 몫 0.9), 오른쪽 Details·Oodle·Platforms 탭 묶음(0.33)이다 | `TextureEditorToolkit.cpp` `InitTextureEditor` |
| 툴바 순서: Compress·Reimport / R·G·B·A / Mip·Exposure / Layers / Slices / Faces / 볼륨 불투명도 / Zoom과 View | 같은 파일 `FillToolbar` |
| 처음 채널은 R·G·B 켬이다. 알파는 압축이 알파를 버리지 않으면 켬이고, 노멀 맵·회색조·변위·벡터 변위·거리장 글꼴이면 끔이다 | `InitTextureEditor` |
| 색 채널이 하나만 켜지면 회색조로 보인다 | `GetColourChannelBlendMode` |
| 맞춤 방식: Scale To Fit(큰 것만 줄임), Scale To Fill(화면에 채움), 배율 지정. 배율은 1/64–16이고 휠 한 번은 2^(1/8)배다. 배율은 2의 거듭제곱에 정확히 떨어진다 | `CalculateTextureDimensions`, `SetCustomZoomLevel`, `TextureEditorConstants.h` |
| 배경은 Checkered(텍스처 뒤), Checkered (Fill)(화면 전체), Solid Color다. 테두리와 표본 방식(Default·Nearest-Point)을 고른다 | `TextureEditorCommands.cpp`, `TextureEditorViewOptionsMenu.h` |
| 오른쪽 버튼으로 끌면 화면이 움직인다. 휠은 확대·축소다. 3D 보기에서는 왼쪽 버튼으로 끌면 돌고 가운데 버튼은 방향을 되돌린다 | `Models/TextureEditorViewportClient.cpp` `InputKey`·`InputAxis` |
| cube는 2D 보기(위도·경도 펼침), 3D 보기, 면 하나를 고른다 | 같은 파일 `Draw` |
| 볼륨은 깊이 단면 모음과 속을 비추는 보기를 고르고 불투명도를 바꾼다 | 같은 함수 |
| HDR 형식만 노출 보정(2^n)을 쓴다 | 같은 함수 |
| 빌드 중이면 "Compiling..."을 보인다 | 같은 함수 |
| Details 위쪽 정보: Imported, Displayed, Max In-Game, Resource Size, Method, Format, Number of Mips, Combined LOD Bias 등 | `PopulateQuickInfo` |
| 보기 설정(배경·배경색·바둑판 색과 크기·테두리·맞춤·표본)은 사용자 설정이라 다음에 연 편집기도 쓴다. 채널·mip·노출은 창마다다 | `TextureEditorSettings.h`, `InitTextureEditor` |

## 2. 결정

- **TXD1 모듈.** `EditorTexture`(그룹 Editor)를 새로 둔다. `EditorMaterial`·`EditorMesh`와 같은 모양으로 에셋 편집기를 등록한다. 대상은 `Texture2D`·`Texture2DArray`·`TextureCube`·`TextureCubeArray`·`VolumeTexture`다.
- **TXD2 보이는 것은 쿠킹 결과다.** 원본 그림이 아니라 지금 데스크톱 프로필로 압축한 결과를 GPU 텍스처로 올려 그린다. 압축 흠집과 mip이 게임과 같다.
- **TXD3 저장 전 변경.** 설정을 고치면 48장 AP3b 전에는 저장한 뒤에 화면이 바뀐다. 그동안 viewport 아래쪽에 "Save to update the preview"를 보인다. AP3b 뒤에는 고친 즉시 다시 빌드해 보인다. 이 글이 없으면 고친 값이 안 먹는 것처럼 보인다.
- **TXD4 그리기.** 48.6절 `TexturePreviewLaneRenderer`를 쓴다. 바둑판·테두리·글은 UI가 그린다. 확대했을 때 texel 경계가 화면 픽셀에 맞게, 배율이 1 이상이면 텍스처 왼쪽 위를 물리 픽셀에 맞춘다.
- **TXD5 채널 단추.** R·G·B·A 네 단추는 켜면 그 색, 끄면 회색이다. Alt를 누르고 누르면 그 채널만 켠다. 모두 켠 상태로 돌아가려면 한 번 더 누른다. UE에는 Alt 조작이 없지만 한 채널만 보는 일이 잦아 더한다.
- **TXD6 픽셀 값.** 포인터 아래 texel의 좌표와 값을 상태 줄에 보인다. 값은 쿠킹 데이터를 CPU로 풀어 읽는다. UE 텍스처 편집기에는 없는 기능이다. TE4로 미룬다.
- **TXD7 볼륨 속 비추기와 cube 3D 보기는 TE3이다.** 처음에는 단면과 펼침, 면 고르기를 제공한다. 그 전에는 메뉴에 항목을 두지 않는다. 눌러도 되지 않는 항목을 보이지 않는다.
- **TXD8 Oodle·Platforms 탭은 두지 않는다.** Rocks에는 Oodle 설정이 없다. 플랫폼별 결과 비교는 필요해지면 따로 정한다.

## 3. 창

1. **배치.** 왼쪽 Viewport(몫 0.75, 탭 줄 숨김), 오른쪽 Details(0.25)다.
2. **툴바.** 저장·찾기(셸 공통) | Reimport | R G B A | Mip | Exposure | Slice | Face | View. 없는 칸은 만들지 않는다(2D 텍스처에 Slice·Face가 없다). 묶음 사이에 세로 구분선을 둔다.
   - Mip: 체크하면 고른 mip을, 끄면 화면 배율에 맞는 mip을 보인다. 숫자 칸과 앞뒤 단추가 있다. 범위는 쿠킹된 mip 수다.
   - Exposure: HDR 형식에만 보인다. −10–10, 기본 0이다.
   - Slice: 배열 층과 볼륨 깊이다. Face: cube 면 여섯과 "All"(펼침)이다.
   - View 메뉴: 맞춤 셋(Scale To Fit·Scale To Fill·Scale To 100%), Desaturation, Background, Draw Border, Sampling Mode.
3. **viewport.**
   - 처음에는 지난번 맞춤 방식을 쓴다. 기본은 Scale To Fit이다.
   - 휠은 포인터 자리를 붙잡고 확대·축소한다. UE는 가운데 기준이지만 살펴보던 곳이 밀려나지 않게 한다.
   - 오른쪽이나 가운데 버튼으로 끌면 움직인다. 텍스처가 화면보다 크면 움직이는 범위를 텍스처 경계로 막는다. F는 Scale To Fit이다.
   - 아래쪽 왼편에 "1024 × 1024 · BC7 · Mip 0 · 100%"를 작은 글로 보인다. 배경이 바둑판이어도 읽히게 반투명 바탕을 깐다.
   - 준비 중이면 가운데에 "Compiling texture"와 진행 표시를 보인다. 실패하면 실패 까닭을 보인다. 이미 보이는 그림이 있으면 지우지 않고 그 위에 작은 표시만 한다.
4. **Details.** 위쪽 "Texture Info" 범주에 읽기 전용 정보를 둔다: Imported Size, Displayed Size, Format, Mips, Resource Size, Source Format. 아래는 텍스처 설정 필드다(기존 Inspector 배치). 값을 아직 모르면 "Compiling"이라고 적는다.
5. **설정.** `TextureEditorSettings`(사용자 설정, Editor Preferences > Texture Editor): 배경, 배경색(기본 어두운 회색), 바둑판 색 둘과 크기, 테두리, 테두리 색, 맞춤 방식, 표본 방식. 채널·mip·노출·층은 창마다이고 저장하지 않는다.

## 4. 그리는 값

- 표시 색: LDR은 선형 값 그대로, HDR은 노출을 곱한 뒤 필름 곡선, 노멀 맵은 복원한 법선 × 0.5 + 0.5, 정수 형식은 배율을 곱한 값이다. `TextureInspector.rsf`의 기존 네 방식이다.
- 채널: 끈 색 채널은 0이다. 색 채널이 하나만 켜졌거나 Desaturation이면 켠 채널의 평균을 회색으로 보인다. 색 채널이 모두 꺼지고 알파만 켜졌으면 알파를 회색으로 보인다. 알파가 색 채널과 함께 켜졌으면 알파로 배경과 섞는다.
- 회색조·알파 압축은 채널 단추와 무관하게 불투명한 회색으로 보인다. 단추는 흐리게 한다.

## 5. 시험과 단계

| 단계 | 내용 | 확인 |
|---|---|---|
| TE1 | lane 렌더러 `TexturePreviewLaneRenderer`와 셸 요청, 셰이더의 채널 마스크·알파 | 다섯 차원·채널 조합·mip의 픽셀 기준값(CPU로 푼 값과 비교), 크기 바꾸기, 장치 자원 놓기 순서 |
| TE2 | `EditorTexture` 모듈, 창·툴바·viewport·Details 정보·설정 | 배율·맞춤·움직임 계산, 툴바 칸이 종류에 맞게 나타남, 채널 상태, 준비·실패 글, self-test 캡처 `TextureWindow.ppm`을 눈으로 확인 |
| TE3 | cube 3D 보기, 볼륨 속 비추기 | 화면 캡처 |
| TE4 | 포인터 아래 texel 값 | 압축 형식마다 푼 값 비교 |

TE1·TE2가 먼저다. TE3·TE4는 메시·머티리얼 미리보기(48장 AP4·AP5) 뒤에 한다.

## 6. 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-22 | 첫 판: 결정 TXD1–TXD8, 단계 TE1–TE4 |
