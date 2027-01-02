# 텍스처 편집기(Texture Editor) 설계

텍스처 에셋을 더블클릭하면 열리는 편집기 창의 기준이다. 텍스처를 실제 쿠킹 결과로 보이고, 채널·mip·층·면을 골라 살펴보며, 설정을 고친다. 셸 계약은 [Rocks Strata](RocksStrata/README.ko.md) 33장(에셋 종류)·48장(미리보기 바탕)이, 텍스처 설정과 빌드는 [AssetSystem](AssetSystem/README.ko.md) 12장이 정한다.

상태: 개정 9(2027-01-03 — 툴바와 배치를 UE 5.8.4에 맞춤). 개정 8(2026-12-26 — 정수 cube). 개정 7(2026-12-26 — render target). 개정 6(2026-12-25 — 텍스처를 UI에 잇기). 개정 5(2026-12-23 — 두 번째 리뷰 반영). 개정 4(2026-12-23 — 구현 리뷰 반영). 개정 3(2026-12-23 — TE1·TE2 구현 결정). 개정 2(2026-12-22 — TE1·TE2 세부 7장). 개정 1(2026-12-22 — 첫 판, 사용자 지시 "매터리얼, 텍스쳐 에디터에서 미리보기가 아직 구현이 안되어 있음").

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
- **TXD4 그리기.** 48.6절 `TexturePreviewLaneRenderer`를 쓴다. 배경색·바둑판은 lane 렌더러가 텍스처보다 먼저 그리고, 테두리·글은 UI가 그린다(개정 3 — 알파로 섞을 때 배경이 같은 그림 안에 있어야 이음매가 없다). 확대했을 때 texel 경계가 화면 픽셀에 맞게, 배율이 1 이상이면 텍스처 왼쪽 위를 물리 픽셀에 맞춘다.
- **TXD5 채널 단추.** R·G·B·A 네 단추는 켜면 그 색, 끄면 회색이다. Alt를 누르고 누르면 그 채널만 켠다. 한 번 더 누르면 창을 열 때의 채널로 돌아간다(알파를 끈 채 연 텍스처는 R·G·B다). UE에는 Alt 조작이 없지만 한 채널만 보는 일이 잦아 더한다.
- **TXD6 픽셀 값.** 포인터 아래 texel의 좌표와 값을 상태 줄에 보인다. 값은 쿠킹 데이터를 CPU로 풀어 읽는다. UE 텍스처 편집기에는 없는 기능이다. TE4로 미룬다.
- **TXD7 볼륨 속 비추기와 cube 3D 보기는 TE3이다.** 처음에는 단면과 펼침, 면 고르기를 제공한다. 그 전에는 메뉴에 항목을 두지 않는다. 눌러도 되지 않는 항목을 보이지 않는다.
- **TXD8 Oodle·Platforms 탭은 두지 않는다.** Rocks에는 Oodle 설정이 없다. 플랫폼별 결과 비교는 필요해지면 따로 정한다.

## 3. 창

1. **배치.** 왼쪽 Viewport(탭 줄 숨김)와 오른쪽 Details의 몫은 UE와 같은 0.9 : 0.33이다.
2. **툴바.** 저장·찾기(셸 공통) | Reimport | R G B A | Mip, Exposure Bias | Slice | Face | Zoom | 오른쪽 끝의 View Settings. 텍스처에 없는 칸은 만들지 않는다(2D 텍스처에 Slice·Face가 없다). 묶음 사이에 세로 구분선을 둔다. 칸의 글과 켜짐은 프레임마다 화면을 따르고, 툴바는 텍스처가 바뀔 때만 다시 짓는다.
   - 채널: 네 단추가 한 칸이다. 켜면 그 채널의 순색 바탕(불투명도 0.8)에 검은 글, 끄면 콤보 색 바탕이다.
   - Mip(폭 212): 체크 칸, "Mip Level N" 콤보, +, −. 체크하면 고른 mip을, 끄면 화면 배율에 맞는 mip을 보인다. 콤보와 단추는 체크했을 때만 켜진다. 콤보에는 GPU에 올린 mip만 넣는다. +는 mip 번호를 올린다. mip이 하나면 칸 전체가 꺼진다. PageUp·PageDown도 앞뒤 mip이다.
   - Exposure Bias(폭 160): HDR 형식에만 보인다. −10–10, 기본 0이다.
   - Zoom(폭 250): 로그 눈금 슬라이더와 지금 배율을 보이는 콤보("N%", "Fit (N%)", "Fill (N%)")다. 콤보에는 25·50·100·200·400%와 Scale To Fit·Scale To Fill을 둔다.
   - Slice: 배열 층과 볼륨 깊이다. 볼륨은 mip 0의 깊이로 세고, 작은 mip에서는 같은 자리의 단면을 보인다. mip이 바뀌어도 고른 수가 바뀌지 않는다. cube 배열은 같은 칸이 cube 번호다. Face(폭 212): 체크하면 숫자(0–5, `CubeFace` 순서)로 고른 면 하나를, 끄면 펼친 cube를 보인다. 마지막에 고른 면을 기억한다.
   - View Settings 메뉴(UE `FTextureEditorViewOptionsMenu`): Desaturation, Background ▸, Draw Border, Sampling Mode ▸, 구분선, Advanced Settings...(Editor Preferences의 Texture Editor 절을 연다).
   - Reimport: 창의 재임포트([MeshEditor](MeshEditor/README.ko.md) 10.13절)로 적힌 원본 파일을 다시 읽는다. 원본이 없는 render target에는 두지 않는다. UE의 Compress 단추는 저장과 쿠킹 방식이 달라 사용자가 정할 때까지 두지 않는다.
   - 단축키: F와 Ctrl+0 맞춤, Ctrl+1 100%, Ctrl+`+`·Ctrl+`-` 확대·축소, PageUp·PageDown 앞뒤 mip. 화면이 키 초점일 때만 듣는다. 수정키 없는 F가 Details의 글 칸에서 화면을 움직이지 않게 하기 위해서다. 창이 열리면 화면이 초점을 한 번 가져온다.
3. **viewport.**
   - 처음에는 지난번 맞춤 방식을 쓴다. 기본은 Scale To Fit이다.
   - 휠은 포인터 자리를 붙잡고 확대·축소한다. UE는 가운데 기준이지만 살펴보던 곳이 밀려나지 않게 한다.
   - 오른쪽이나 가운데 버튼으로 끌면 움직인다. 텍스처가 화면보다 크면 움직이는 범위를 텍스처 경계로 막는다. F는 Scale To Fit이다.
   - 아래쪽 왼편에 "1024 × 1024 · BC7 · Mip 0 · 100%"를 작은 글로 보인다. 배경이 바둑판이어도 읽히게 반투명 바탕을 깐다.
   - 준비 중이면 가운데에 "Compiling texture"와 진행 표시를 보인다. 실패하면 실패 까닭을 보인다. 이미 보이는 그림이 있으면 지우지 않고 그 위에 작은 표시만 한다.
4. **Details.** 위쪽 "Texture Info" 범주에 읽기 전용 정보를 둔다: Imported Size, Displayed Size, Format, Mips, Resource Size, Source Format. 아래는 텍스처 설정 필드다(기존 Inspector 배치). 값을 아직 모르면 "Compiling"이라고 적는다.
5. **설정.** `TextureEditorSettings`(사용자 설정, Editor Preferences > Texture Editor): 배경, 배경색(기본 어두운 회색), 바둑판 색 둘과 크기, 테두리, 테두리 색, 맞춤 방식, 표본 방식. 채널·mip·노출·층은 창마다이고 저장하지 않는다. 맞춤 방식은 맞춤 명령(Fit·Fill·100%)이나 Zoom 콤보의 배율을 고를 때만 저장한다. 휠, 슬라이더, 확대·축소는 그 창만 바꾼다. 잠깐 확대해 본 것이 다음 편집기의 맞춤을 바꾸지 않게 하기 위해서다.

## 4. 그리는 값

- 표시 색: LDR은 선형 값 그대로, HDR은 노출을 곱한 뒤 필름 곡선, 노멀 맵은 복원한 법선 × 0.5 + 0.5, 정수 형식은 배율을 곱한 값이다. `TextureInspector.rsf`의 기존 네 방식이다. 정수 cube는 HLSL `TextureCube`에 `Load`가 없어 면을 층으로 읽는 2D 배열 view로 그린다(개정 7). view의 차원을 바꾸지 못하는 장치(GLES 일부)에서는 Error를 남기고 그리지 않는다.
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
| 9 | 2027-01-03 | 툴바와 배치를 UE 5.8.4에 맞춤(3장 1·2, 7.3절): Reimport 단추, Zoom 칸, Mip Level 콤보와 +·−, 채널 단추 모양, Face 체크 칸, 오른쪽 끝의 View Settings와 Advanced Settings, 배율 단계 2^(1/16), 세부 탭 몫 0.268 |
| 6 | 2026-12-25 | 셸 서비스에 `ShareTexture`·`UnshareTexture`(7.2절): 올라간 텍스처를 UI 브러시와 UI 머티리얼이 읽는다 |
| 7 | 2026-12-26 | render target 네 타입도 이 편집기와 썸네일을 쓴다([Render target](RenderTargetTexture/README.ko.md) 8장): 원본 행 없음, 2048을 넘는 크기의 메모리 경고 줄, 알파 채널은 끈 채 연다 |
| 5 | 2026-12-23 | 두 번째 리뷰 반영: 건 그리기는 텍스처가 다시 올라올 때까지 남김, 표시 셰이더가 없는 판은 버림, 만들지 못한 타깃을 주기마다 다시 만들고 이유를 보임, self-test가 채널을 꺼서 그림을 확인(7.4절) |
| 4 | 2026-12-23 | 리뷰 반영: 저장한 판은 셸이 알리고 캐시가 handle을 바꿔 보임(Strata 49장 — 화면은 놓았다 다시 얻지 않는다), 셰이더 교체를 따라감, 상태 글 자리와 종류, 맞춤이 경계선 자리를 남김, 건너뛴 mip 수 표시, 채널 단독 켜기에서 돌아갈 값 |
| 3 | 2026-12-23 | TE1·TE2 구현 결정: 배경은 lane 배경 pass(TXD4), 편집기 등록 하나를 종류 다섯이 나눔(7.3절), 볼륨 단면은 mip 0 깊이 기준, 숫자 칸은 mip을 고정했을 때만, 단축키는 화면 초점일 때만, 맞춤은 명령만 저장, Reimport 단추 뺌, 픽셀 비교 시험은 self-test 눈 확인으로(7.4절) |
| 2 | 2026-12-22 | TE1·TE2 세부(7장): 표시 상수 배치, 셸 서비스 `ShellTexturePreview`, lane 렌더러, 모듈 구성, 배율 계산, 저장 뒤 다시 보이기 |
| 1 | 2026-12-22 | 첫 판: 결정 TXD1–TXD8, 단계 TE1–TE4 |

## 7. TE1·TE2 세부

### 7.1 표시 셰이더(TE1)

`TextureInspectorConstants`는 96 byte에서 112 byte가 된다. 그리기별 상수의 한계는 128 byte다. 기본값이면 지금과 같은 그림이므로 Sandbox는 고치지 않는다.

| 칸 | 뜻 | 기본 |
|---|---|---|
| `filmWhite.y` | 켠 채널 비트(R 1, G 2, B 4, A 8) | 7 |
| `filmWhite.z` | 1이면 가장 가까운 texel을 읽는다 | 0 |
| `filmWhite.w` | 1이면 회색으로 보인다(Desaturation) | 0 |
| `integer.w` | 0이면 cube를 십자로 펼친다. 1–6이면 그 면 하나다(+X부터 `CubeFace` 순서) | 0 |
| `mapping` | 대상 uv를 텍스처 uv로 바꾸는 배율(xy)과 더하는 값(zw) | 1, 1, 0, 0 |

- 텍스처 uv가 [0, 1] 밖이면 투명(0, 0, 0, 0)이다. 텍스처를 놓을 사각형을 viewport로 자르지 않는다. 16배로 키운 8K 텍스처는 장치 viewport 한계(32,767픽셀)를 넘기 때문이다.
- 출력은 직선 알파다. UI의 `Image` 표본이 직선 알파로 섞는다. 알파 채널이 켜졌으면 텍스처의 알파, 꺼졌으면 1이다. 알파만 켜졌으면 알파를 회색으로 쓰고 불투명하다.
- 가장 가까운 texel은 표본기를 바꾸지 않고 uv를 texel 가운데로 옮겨 읽는다. cube는 면 안 좌표를 같은 방법으로 옮긴다. mip 크기는 `integer.yz`다.

### 7.2 셸 서비스(TE1)

- `ShellTexturePreview`(EditorFramework 공개 `Rendering/ShellTexturePreview.h`)를 `AssetEditorPreviewArgs::textures`로 준다.
  - `Acquire(id)`·`Release(id)`·`Find(id, info)`: 셸 장면 연결의 `TextureRenderCache`를 쓴다. 연결이 없으면 `NotReady`다. 레벨이 쓰는 텍스처와 GPU 자원을 나눠 쓴다.
  - `Draw(target, view)`: 이번 프레임에 그릴 것을 건다. 같은 대상에 다시 걸면 마지막 것만 그린다. 대상은 `ShellSceneRendering::CreateRenderTarget`이 만든 것이다.
  - `Frame()`: 셸 그리기 앞 갱신이 장면 프레임 다음에 부른다. 건 것이 없으면 프레임 slot을 잡지 않는다. 보낸 대상은 `NoteTargetDrawn`으로 알린다. 보내기에 실패하면 Error를 남기고 건 것을 남겨 다음 프레임에 다시 보낸다.
  - `ShareTexture(id)`·`UnshareTexture(ui)`: 올라간 2D 텍스처를 UI 텍스처로 잇는다. 화소를 복사하지 않는다. 머티리얼 노드 그림이 쓴다(MaterialEditor 12.5b절). 새 판이 올라오면 handle이 달라지므로 쓰는 쪽이 앞 id를 놓고 다시 잇는다.
- lane 쪽은 `TexturePreviewLaneRenderer`(비공개)다. `EditorLaneProcessor`가 장면 렌더러 다음에 열고 먼저 닫는다. 파이프라인 캐시와 그래프 풀을 따로 갖는다. 차원·성분마다 파이프라인 요청 하나(열세 가지)다. 감시 재컴파일이 엔진 셰이더 집합을 바꾸면 다음 프레임에 새 집합으로 요청을 다시 만든다. 만들지 못하면 Error를 남기고 앞 집합으로 그린다.
- 그리기는 pass 둘이다. 배경 pass(`TexturePreviewBackground.rsf`)가 대상을 배경색과 바둑판으로 채우고, 텍스처 pass가 그 위에 섞는다.
- 텍스처가 준비되지 않았으면 그리지 않는다. 대체 텍스처를 보이면 그 그림이 결과로 읽힌다. 준비 상태는 viewport가 글로 보인다.

### 7.3 모듈(TE2)

- `EditorTexture`(Editor 그룹, `PostEngineInit`). `StrataFeatureModules`와 호스트 `DynamicModules`에서 `EditorMesh` 다음이다. 셸 테이블의 텍스처 종류 다섯을 옮겨 온다. Loc 키·아이콘·색·분류는 그대로다.
- 편집기는 하나다. `ShellExtensions::RegisterAssetEditor(Span<const TypeId>, …)`(개정 3에서 더함)로 종류 다섯을 등록 하나에 건다. render target 종류 넷도 같은 등록을 쓴다(개정 6 — 종류와 만들기는 `RenderTargetKinds`). 이름·메뉴·툴바·배치 파일이 하나라, 2D 텍스처에서 바꾼 배치를 cube 텍스처도 쓴다(UE도 `TextureEditor` 하나다). 등록이 빠질 때 알림도 하나다.
- `TextureEditorRegistration`(종류·편집기·명령 셋 `Strata.TextureEditor`), `TextureEditorWindow`(독 영역), `TexturePreviewPanel`(viewport), `TextureEditorSettings`, `TextureViewLayout`(배율·자리 계산 — 요소를 모르는 값 타입)으로 나눈다.
- 배율은 물리 픽셀 기준이다. 100%면 texel 하나가 화면 픽셀 하나다. 범위는 1/64–16, 한 단계는 2^(1/16)배(슬라이더의 눈금), 휠 한 칸은 두 단계인 2^(1/8)배다. 휠 값은 정수 단계로 쌓아 2의 거듭제곱에 정확히 떨어진다. Scale To Fit·Fill에서 휠을 굴리면 지금 배율에서 가장 가까운 단계로 옮겨 간다.
- 휠은 포인터 아래 texel을 붙잡는다. 배율이 1 이상이면 텍스처 왼쪽 위를 물리 픽셀에 맞춘다.
- mip: 고르지 않았으면 `max(0, −log2(배율))`을 GPU 텍스처의 mip 범위로 자른 값이다. 고르면 그 mip을 mip 0 크기로 늘려 보인다. GPU에 올리지 않은 위쪽 mip이 있으면(`baseMip`) 그 수를 정보 글에 적는다.
- 배경 바둑판은 화면에 고정이다. 칸 크기와 색은 사용자 설정이다. `Checkered`는 텍스처 자리에만, `Checkered (Fill)`은 전체에 그린다.
- 끌기: 오른쪽·가운데 버튼이다. 텍스처가 화면보다 작은 축은 움직이지 않고 가운데에 둔다.
- 저장하면 셸이 AssetManager에 알리고, 텍스처 캐시가 새 판을 다 올린 뒤 handle을 바꾼다(Strata 49장). viewport는 바뀐 handle을 보고 다시 그린다. 그동안은 앞 그림이다. 텍스처를 놓았다가 다시 얻는 방법은 쓰지 않는다. 레벨이 같은 텍스처를 쥐고 있으면 옛 판이 그대로 오고, 아무도 쥐지 않으면 화면이 빈다.
- 상태 글은 넷이다. 컴파일 중, 실패(원인), CPU에만 두는 텍스처, 그리지 못함(원인). 그림이 없으면 가운데에, 앞 그림이 남아 있으면 아래 알림 자리에 바탕과 함께 보인다. 다시 걸어도 같은 그리기 오류는 보기나 텍스처가 바뀔 때까지 다시 하지 않는다.
- 경계선은 그림 바로 바깥 한 픽셀이다. 경계선을 켜면 맞춤 둘은 둘레에 한 픽셀을 남긴다(UE `CalculateTextureDimensions`).

### 7.4 시험

- lane: 그리기별 상수를 짓는 식(채널 비트, 회색 보기, 최근접, 배율·자리, cube 면, 바둑판 칸)을 값으로 비교한다. EditorTests에는 GPU 장치가 없어 픽셀은 self-test 캡처를 눈으로 본다. 픽셀 기준값 비교는 TE4가 CPU로 텍스처를 푸는 길을 만들 때 더한다.
- 셸 서비스: 연결 없음 `NotReady`, 같은 대상 두 번 걸기, 준비 전에는 걸지 않음, 건 뒤 텍스처를 다시 올리는 중이면 남겨 둠, 놓은 대상은 버림.
- `TextureViewLayout`: 맞춤 셋, 단계 배율의 정확함, 포인터 고정, 끌기 한계, 픽셀 맞춤, mip 고르기.
- 등록: 종류 다섯이 편집기 하나를 나눔, 실패하면 모두 되감음, 다시 등록. 명령: 기본 단축키, 맞춤·채널·배경 명령과 체크 표시, 준비 전 mip 명령 끔, 화면을 놓으면 모두 끔.
- 상태: 채널 토글과 Alt 단독 켜기, 단면 수와 mip마다의 단면, 창을 열 때의 채널.
- self-test: `/Engine/Editor/Preview/T_PreviewGrid`와 `T_PreviewStudio`를 열어 `TextureWindow.ppm`·`TextureCubeWindow.ppm`을 찍고 눈으로 본다. 빨강 채널을 껐을 때 창 그림이 5% 넘게 바뀌는지로 텍스처가 정말 그려졌는지도 본다(바탕만 그려지면 바뀌지 않는다).
