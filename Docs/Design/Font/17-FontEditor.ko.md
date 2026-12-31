# 글꼴 설계 — 17. 글꼴 편집기 세부 설계

[목차](README.ko.md)

## 17. 글꼴 편집기 세부 설계

`Font`와 `FontFace`를 더블클릭하면 열리는 편집기 창 둘이다. UE 5.8 `FontEditor` 모듈에 대응한다. [5.5절](05-ImportCook.ko.md)의 요구를 채운다. 에셋의 칸과 검사는 [4장](04-Assets.ko.md), 미리 구운 글꼴은 [16장](16-Ft5Design.ko.md), 셸 계약은 [Rocks Strata](../RocksStrata/README.ko.md) 33장, 에셋 안 객체의 실행 취소는 [Rocks Strata 63장](../RocksStrata/63-AssetSubobjects.ko.md)이 정한다.

상태: 개정 1(2026-12-31 — 첫 판, 교차 검증 전).

### 17.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor/FontEditor/Private` 아래다.

| 사실 | 근거 |
|---|---|
| Font 창 배치(`Standalone_FontEditor_Layout_v4`): 왼쪽 65%는 위 85%에 Texture Pages·Composite Font 탭 묶음, 아래 15%에 Preview. 오른쪽 35%는 위에 Details, 아래에 Page Details | `FontEditor.cpp` `InitFontEditor` |
| Offline 글꼴은 Texture Pages·Page Details만, Runtime 글꼴은 Composite Font만 보인다. 맞지 않는 탭은 닫고 Window 메뉴에서도 숨긴다 | 같은 파일 |
| `FontCacheType`을 바꾸면 "Really change the font cache type?"을 묻는다. 거절하면 되돌리고, 받으면 앞의 자료를 버리고 다시 만든다(Offline은 글꼴 고르기, Runtime은 빈 글꼴) | `NotifyPostChange`, `RecreateFontObject` |
| 툴바: Update, Update All, Export, Export All / Background, Foreground. 페이지 파일은 TGA이고 이름은 `<글꼴>_Page_<번호>`다. 크기가 다른 그림은 거절한다 | `FillToolbar`, `ExportPage`, `ImportPage` |
| Preview: 글 칸(처음 값 "The quick brown fox jumps over the lazy dog"), 배율 1–10, "Draw Font Metrics". 검은 바탕에 흰 글. 조합 글꼴은 기본 typeface의 entry마다 한 줄(이름, 글)이고 다른 typeface로 넘어가지 않는다 | `SFontEditorViewport.cpp` |
| metric 표시: 글리프 칸(주황), 글자 묶음 칸(노랑), 기준선(빨강), 줄 칸(초록)과 범례 | 같은 파일 |
| 조합 글꼴 패널: Default Font Family, Fallback Font Family(배율, Add Font Override), Sub-Font Family마다(이름, Cultures, 배율, Add Font Override, 삭제, 문자 구간), Add Sub-Font Family | `SCompositeFontEditor.cpp` |
| entry는 180×120 칸이다: 이름(누르면 고침), 에셋 칸, 파일 고르기, 하위 face 콤보(둘 이상일 때), 삭제. 끝에 "Add Font" 칸 | `STypefaceEntryEditor` |
| 구간은 180×160 칸이다: 유니코드 블록 콤보(맞는 블록이 없으면 "Custom"), 처음과 끝을 글자·16진·10진 칸 셋으로 | `SSubTypefaceCharacterRangeEditor` |
| 빈 이름과 "None", 같은 typeface 안의 같은 이름은 거절한다 | `OnVerifyTypefaceEntryName…` 668·688행 |
| 파일 고르기는 저장할 곳을 물은 뒤 새 `UFontFace`를 만들고 entry에 넣고 그 편집기를 연다 | `OnFontPathPicked`, 1119행 |
| FontFace 창(`Standalone_FontFaceEditor_Layout_v1`): 위 85%에 Details, 아래 15%에 Preview | `FontFaceEditor.cpp` |
| FontFace Preview: 행 열(Reference, 근사·SDF·MSDF 각각 Low·Medium·High), 글 칸, 크기 4–256, 보일 행 고르기(근사 셋은 처음에 꺼짐). 거리장이 꺼진 face는 Reference 한 줄 | 같은 파일 |
| FontFace 세부: 원본 파일 줄(이름, 파일 고르기, 내보내기), 거리장 해상도는 "Single-Channel"·"Multi-Channel" 묶음 둘이고 거리장이 꺼지면 숨긴다 | `FontFaceDetailsCustomization.cpp` |
| 썸네일: 조합 글꼴은 글꼴 이름을 entry마다 한 줄씩(28pt), 미리 구운 글꼴은 첫 페이지. `UFontFace`에는 없다 | `UnrealEd` `FontThumbnailRenderer.cpp` |

UE의 결함 셋은 따르지 않는다. Cultures를 확정할 때 실행 취소 기록이 없다. 구간의 글자 칸이 `TCHAR` 하나라 U+FFFF 위의 글자를 넣지 못한다. 구간의 처음이 끝보다 커져도 그대로 저장하고 알리지 않는다.

### 17.2 결정

| ID | 정할 것 | 결정 | 대안과 까닭 |
|---|---|---|---|
| FD38 | 모듈 | 엔진 모듈 `EditorFont`(`Engine/Source/Editor/EditorFont`) | 플러그인: 글꼴은 엔진의 기본 에셋이고 `EditorTexture`·`EditorAudio`와 같은 자리다 |
| FD39 | 미리보기가 읽는 것 | 열린 에셋 객체(저장 전 편집 포함)에서 바로 조합 기술을 만든다 | `UiAssetFonts`는 저장된 에셋을 읽어 편집이 저장 뒤에야 보인다 |
| FD40 | 거리장 행을 고정하는 법 | face 설정에 "이 방식으로만" 값을 둔다(17.9절 3) | UE처럼 기기 모드 재정의 표를 채운 사본: 기기 정책이 Bitmap(기본값)이면 재정의 표를 보지 않아 거리장이 그려지지 않는다 |
| FD41 | 잘못된 값 | 막지 않고 그 칸에 알린다. 이름의 빈 값·중복만 거절한다(UE와 같다) | 저장을 막기: FD28이 이미 정했다 |
| FD42 | 페이지 파일 | PNG로 내보내고, 읽을 때는 PNG·TGA 등 `ImageCodec`이 읽는 2D 그림을 받는다 | TGA로 내보내기: 인코더가 없고, 알파를 담는 데는 PNG가 같다 |
| FD43 | 종류 바꾸기 | On Demand → Prebaked는 글꼴 파일을 골라 굽는 임포트다. 반대는 실행 취소할 수 있는 편집이다(17.6절) | 빈 Prebaked 글꼴 만들기: 그려지지 않는 글꼴이 남는다 |
| FD44 | 구간의 글자 칸 | 글자 하나(결합 문자 없는 code point 하나, U+10FFFF까지) | UE의 BMP 제한 |
| FD45 | 유니코드 블록 이름 | 유니코드의 공식 이름 그대로. 번역하지 않는다 | UE는 번역 문구: 이름이 300개가 넘고 표준의 고유 이름이다 |

### 17.3 모듈과 등록

`EditorFont`는 `EditorTexture`와 같은 모양이다. `PostEngineInit`에 올라오고 `Startup`에서 셸 확장에 등록하며, Strata가 `StrataFeatureModules`와 `DynamicModules`로 싣는다. 서버 타깃과 게임에는 없다.

- **종류.** 셸 표(`ShellAssetKinds.cpp`)의 `Font`·`FontFace` 두 줄을 옮긴다. `Loc` 키·아이콘·색·분류는 그대로다. `Font`는 새로 만들 수 있고 `FontFace`는 만들 수 없다(지금과 같다).
- **편집기 둘.** `FontEditor`("Font Editor", `Font`)와 `FontFaceEditor`("Font Face Editor", `FontFace`).
- **명령 셋** 둘, 툴바 동적 묶음 둘, 썸네일 하나(`Font` — 17.8절).
- **설정.** Preview의 배경색·글자색은 사용자 설정이다(`FontEditorSettings`). UE는 창마다 검정·흰색으로 다시 시작하지만, 텍스처 편집기의 배경색과 같은 규칙을 쓴다. 글·배율·metric 표시는 창마다다(UE와 같다).

의존(비공개): `ModuleLoader`·`EditorShellApi`·`EditorFramework`·`EditorBackend`·`AssetDatabase`·`Inspector`·`Config`·`Font`·`Texture`·`TextLayout`·`TextLayoutBackend`·`UiWindowHost`·`UiFramework`·`UiCore`·`ToolElements`·`Input`·`PlatformWindow`·`PlatformBase`·`DesktopDialogs`·`RasterCodec`·`ImageCodec`·`Localization`. `TextLayoutBackend`는 하위 face 이름을 읽는 `InspectFontFile` 때문이다. 이 모듈은 에디터에서만 링크하므로 ClientOnly 모듈에 의존할 수 있는지는 구현 첫 단계에서 plan-only로 확인한다. 막히면 `EditorFramework`가 이미 임포터에 넘기는 함수 포인터를 셸 재료로 받는다.

### 17.4 Font 창

독 영역 하나에 탭 다섯이다. 이름과 자리는 UE와 같다.

| 탭 | 보이는 때 | 자리 |
|---|---|---|
| Composite Font | On Demand | 왼쪽 위(65% × 85%) |
| Texture Pages | Prebaked | 같은 자리 |
| Preview | 늘 | 왼쪽 아래(65% × 15%) |
| Details | 늘 | 오른쪽(On Demand는 전체, Prebaked는 위 절반) |
| Page Details | Prebaked | 오른쪽 아래 절반 |

- 맞지 않는 탭은 등록하지 않는다. 그래서 Window 메뉴에도 없다. 배치는 종류마다 따로 저장한다(`AssetEditorContent::layoutVariant` — "Prebaked"와 빈 값). UE처럼 한 배치에 담으면 종류가 다른 글꼴을 닫을 때마다 다른 쪽 탭의 자리를 잃는다.
- 열려 있는 동안 종류가 바뀌면(17.6절, 그리고 그것의 undo·redo) 탭을 바꿔 등록한다. Preview와 Details는 그대로 둔다.
- 툴바: 공통 묶음(Save·Browse) 다음에 On Demand는 Reimport 없음, Prebaked는 `Reimport` | `Update`·`Update All`·`Export`·`Export All`이다. Background·Foreground는 두 종류 모두에 있고 누르면 색 고르기 팝업이 열린다. Asset 메뉴에도 같은 명령이 있다.
- 문서의 revision이 바뀌면(편집, undo, redo) 패널·Preview·검사 결과를 다시 맞춘다. 이 창의 글꼴이 쓰는 FontFace 문서가 바뀌어도 Preview와 검사를 다시 맞춘다(FontFace 창에서 hinting을 고치면 Font 창의 글자가 바로 바뀐다). FontFace의 변경은 공유 기록부의 통지에 든 패키지 목록으로 안다.

### 17.5 조합 글꼴 패널

`CompositeFontPanel`은 세로로 스크롤하는 목록이다. 순서와 칸은 UE와 같다.

1. **Default Font Family.** 머리글과 툴팁, 본문은 entry 칸들이다.
2. **Fallback Font Family.** 머리글 오른쪽에 Scaling Factor와 Add Font Override.
3. **보조 typeface마다.** 머리글(누르면 이름을 고침 — 비면 "Sub-Font Family #N"), Cultures, Scaling Factor, Add Font Override, 삭제. 본문은 문자 구간 칸들, 그 아래 entry 칸들.
4. **Add Sub-Font Family** 단추.

**entry 칸**(`TypefaceEntryTile`)

- 이름(`InlineEditableText`): 빈 이름·"None"과 같은 typeface 안의 같은 이름은 까닭을 보이고 거절한다. 이름 비교는 `Name`의 비교(대소문자 무시)다.
- 에셋 칸(`InspectorObjectEntryBox`, `FontFace`만). 바꾸면 하위 face 번호는 0이 된다(UE와 같다). 비울 수 있다.
- 파일 고르기: 글꼴 파일 하나를 고른다 → 새 FontFace를 둘 곳을 묻는다(처음 폴더는 이 Font의 폴더, 이름은 파일 이름) → `EditorAssetSession::Import`로 가져온다(임포터는 `FontFaceImporter`, 옵션은 `createFont = No`) → entry에 넣고 → 그 FontFace 창을 연다. 가져오기는 새 파일이라 실행 취소되지 않고, entry에 넣는 것만 undo 하나다(UE와 같다). 고른 칸이 그동안 사라졌으면 가져오기만 남고 entry는 고치지 않는다.
- 하위 face 콤보: face의 하위 face가 둘 이상일 때만 보인다. 줄은 `N: <family> <style>`이다. 이름은 원본에서 읽어 face의 자료마다 한 번 만든다(4.2절 — 저장하지 않는다). 읽지 못하면 번호만 보인다.
- 삭제 단추. 기본 typeface의 마지막 entry도 지울 수 있다(UE와 같다. 검사가 알린다).
- "Add Font" 칸: 이름 "Font"(쓰고 있으면 `Font_2`부터)로 더하고 바로 이름을 고치게 한다.

**Add Font Override**는 기본 typeface의 이름 가운데 이 typeface에 없는 것의 목록이다. 고르면 그 이름의 빈 entry를 더한다. 고를 것이 없으면 꺼진다.

**Cultures**는 `;`로 나눈 글 한 줄로 고친다(UE와 같다). 확정할 때 앞뒤 빈칸과 빈 항목을 버리고, 겹친 것은 처음 것만 남긴다. 저장은 `Array<Name>`이다. undo 하나다.

**구간 칸**(`CharacterRangeTile`)

- 블록 콤보: 검색되는 목록이다. 줄은 블록 이름, 툴팁은 `이름 (0xXXXX - 0xXXXX)`. 지금 구간과 처음·끝이 모두 같은 블록이 없으면 "Custom"이다. 고르면 처음과 끝을 함께 바꾼다.
- 처음과 끝: 글자 칸, 16진 칸(`0x%04x`), 10진 칸. 하나를 확정하면 나머지 둘이 따라 바뀐다. 읽을 수 없는 글과 U+10FFFF를 넘는 수는 확정할 때 앞 값으로 되돌린다. 보이지 않는 문자(제어 문자, 짝 없는 surrogate 자리)는 글자 칸이 비고 16진과 10진만 보인다.
- 처음이 끝보다 커지는 값은 받는다. 두 칸을 차례로 고치는 동안 늘 지나가는 상태라 막으면 고칠 수 없다. 대신 칸에 `InvalidCharacterRange`를 보인다.
- "Add Character Range" 칸: 0–0을 더한다(UE와 같다).

**배율**은 숫자 칸이다. 처음 범위 0.01–10, 0 이하는 받지 않는다. 끌어서 바꾸는 동안은 undo 하나다(`BeginInteractive`).

**편집은 모두 `EditCommands`를 지난다.** `Font`의 `compositeFont`를 고치는 것은 `EditFields`(필드 하나), `FontSubTypeface`의 칸은 그 객체에 `SetProperty`나 `EditFields`다. 보조 typeface를 더하고 지우는 것은 63장의 진입점과 `EditFields`를 거래 하나로 묶는다. 거래의 제목은 UE의 것을 쓴다(Add Font, Delete Font, Rename Font, Set Font Face Asset, Change Sub-Face, Set Scaling Factor, Add Character Range, Delete Character Range, Update Character Range, Add Sub-Font Family, Delete Sub-Font Family, Set Font Family Display Name, Add Font Override). Cultures는 "Set Cultures"다.

**다시 짓기.** 편집마다 패널 전체를 다시 지으면 스크롤 자리와 키 초점을 잃는다. 패널은 typeface·entry·구간의 수와 차례가 그대로면 칸의 값만 맞추고, 바뀌었을 때만 그 typeface의 칸들을 다시 짓는다. 보조 typeface는 객체 handle로 짝을 찾는다.

**읽기 전용 창**에서는 모든 칸이 꺼지고 더하기·지우기 단추가 없다. 에셋 칸의 찾아가기는 남는다.

**글꼴이 `DefaultStyle`이면**(`runtimeSource`) 조합 글꼴이 쓰이지 않는다. 패널은 그대로 두고 맨 위에 "This font uses the default font of the engine. The fonts below are ignored." 한 줄을 보인다. UE는 알리지 않는다.

### 17.6 종류 바꾸기

Details의 Font Type을 바꾸면 묻는다. 문구는 UE와 같이 앞의 자료를 잃는다고 알린다. 그래서 `cacheType`은 Details에서 보통 필드로 고치지 않고 사용자 정의 행이 다룬다.

- **On Demand → Prebaked.** 물음에 Yes면 글꼴 파일을 고르게 하고 `PrebakedFontImporter`로 이 에셋에 처음 넣는다([AssetSystem 7.1절](../AssetSystem/07-AssetIndex.ko.md) 32 — `fillsExistingAsset`). 고르지 않으면 아무것도 바뀌지 않는다. 열린 객체를 제자리에서 고치고(`ReimportOpen`) 실행 취소 기록 하나다. 굽기 설정은 기본값이고 Reimport로 고친다.
  - 임포터에 `fillsExistingAsset = true`를 준다. 같은 타입(`Font`)을 채우는 임포터는 하나여야 하는데 지금 `Font`를 만드는 것은 이것뿐이다(`FontFaceImporter`가 함께 만드는 Font는 주 출력이 아니다).
  - 이미 다른 임포트 기록을 가진 Font(FontFace와 함께 만든 것은 독립 에셋이라 기록이 없다)는 없다.
- **Prebaked → On Demand.** Yes면 `EditFields`(`cacheType`, `prebaked`, `scalingFactor`) 하나로 종류를 바꾸고 미리 구운 자료를 비운다. `compositeFont`는 그대로다(Prebaked인 동안에도 남아 있던 값이다). 페이지 텍스처 패키지는 지우지 않는다. 실행 취소가 다시 가리켜야 하기 때문이다. 대화상자가 페이지 에셋이 폴더에 남는다고 알린다.
- 읽기 전용이면 행이 꺼진다.

### 17.7 Texture Pages와 페이지 파일

- 바둑판 바탕에 페이지를 위에서 아래로 원래 크기(논리 픽셀 하나에 화소 하나)로 놓고 사이를 4로 띄운다. 휠과 스크롤바로 움직인다. 누르면 고르고, 고른 페이지에 테두리와 옅은 강조색을 보인다. 처음에는 첫 페이지가 골라져 있다.
- 페이지는 `ShellTexturePreview`의 `ShareTexture`로 UI 텍스처가 되어 그려진다. 마스크와 거리장은 A 채널이고 RGB는 흰색이므로 그대로 섞으면 흰 글자로 보인다.
- Page Details는 고른 페이지 `Texture2D`의 세부다. 고칠 수 있고, 고치면 그 페이지의 패키지가 dirty가 된다(별도 패키지라 Font 창의 Save는 저장하지 않는다. 저장하지 않은 에셋 목록에 나온다).
- **Export·Export All.** 원본 화소(TextureSource)를 PNG로 쓴다. 하나는 저장 대화상자, 모두는 폴더 대화상자다. 이름은 `<글꼴>_Page_<번호>.png`. 모두 내보낼 때 이미 있는 파일이 있으면 한 번 묻는다.
- **Update·Update All.** 하나는 파일을 고르고, 모두는 폴더를 골라 같은 이름 규칙의 파일을 찾는다(PNG, 없으면 TGA). 페이지의 원본 크기와 다르면 거절하고 크기를 알린다(UE와 같다). 원본의 형식으로 바꿔 넣는다. 모두 읽고 검사한 뒤에 한꺼번에 고치므로 하나라도 잘못이면 아무것도 바뀌지 않는다. undo 하나다.
- 손질한 페이지는 검사가 `PageContentChanged` 알림으로 보인다(16.3절). 다시 구우면(Reimport) 손질은 사라진다. 손질한 페이지가 있으면 Reimport 전에 묻는다.
- 끊긴 페이지는 그 자리에 "Missing page" 한 줄이다. 페이지가 없으면 빈 화면에 안내 글이다.

### 17.8 Preview와 썸네일

**Font Preview**(`FontPreviewPanel`)

- 위에 글 칸·배율·Draw Font Metrics, 아래에 화면. 글 칸은 초점을 받으면 모두 선택한다.
- **On Demand**: 기본 typeface의 entry마다 한 줄이다. 왼쪽 열은 entry 이름(셸 글꼴), 오른쪽은 글이다. 크기는 `defaultSize` × 배율이다. entry마다 그 face 하나만 든 조합 기술을 만들어 그리므로 다른 face로 넘어가지 않는다. 없는 글자는 그 face의 `.notdef`로 보인다. face가 비었거나 읽지 못하는 줄은 그 까닭을 보인다.
- **Prebaked**: 글을 `prebaked`의 문자 표로 한 줄 놓는다. 자리 계산은 16.7·16.8절의 규칙이다. 페이지 텍스처의 칸을 그린다. 거리장 페이지는 UiRender의 거리장 글자 경로로 그린다. 그 경로가 페이지의 spread를 받지 못하면(`distanceFieldRadius`) 이 단계에서 넓힌다.
- **metric 표시**: 색과 뜻은 UE와 같다(글리프 칸 주황, 글자 묶음 칸 노랑, 기준선 빨강, 줄 칸 초록). 오른쪽 아래에 범례. 자리는 그린 레이블의 `ShapedGlyphs`·`ShapedClusters`·`Baseline`·`LineHeight`에서 읽는다. 따로 셰이핑하지 않으므로 표시와 글자가 어긋나지 않는다.
- 폭을 넘는 글은 잘리고, 줄이 많으면 세로로 스크롤한다.

**FontFace Preview**(`FontFacePreviewPanel`)

- 행은 UE와 같은 열 개다: Reference(비트맵), 근사 Low·Medium·High, SDF 셋, MSDF 셋. 왼쪽 열은 이름과 ppem이다. 근사 셋은 처음에 꺼져 있다. 거리장이 꺼진 face는 Reference 한 줄이다.
- 글 칸, 크기 4–256(처음 값 UE와 같음), 보일 행을 고르는 메뉴(눈 단추).
- 하위 face가 여럿이면 UE는 첫 face만 보인다. 여기서는 크기 옆에 하위 face 콤보를 둔다(하나면 없다).
- 거리장 글자는 처음에 자리표시로 그려졌다가 다음 프레임에 바뀐다(6.8절). 미리보기도 같다.

**썸네일**(`Font`): On Demand는 에셋 이름을 entry마다 한 줄씩 28pt로 256×256에 그린다. Prebaked는 첫 페이지다. 이 글자는 CPU 비트맵 래스터로 그린다(`AssetThumbnailPixelJob`): `ResolvedCompositeFont`와 `ShapeText`, 글리프 비트맵을 바로 화소에 섞는다. UI 렌더러의 글리프 atlas를 쓰지 않으므로 썸네일이 atlas를 밀어내지 않는다. `DefaultStyle`이거나 entry가 없는 글꼴은 그림이 없다(Unsupported — 아이콘).

### 17.9 저장 전 글꼴로 글자를 그리는 길

`UiFontSource`의 새 구현 `EditedFontSource`(EditorFont 비공개)가 열린 객체를 읽어 조합 기술을 준다. 창마다 하나다.

1. **조합 기술 만들기.** `Font` 모듈의 `FontSpecBuilder`는 지금 `AssetLease`와 `AssetManager`에 묶여 있다. face의 자료를 주는 쪽을 인터페이스로 떼어 낸다.

```text
class FontFaceDataSource {                 // Font 모듈, 공개
    virtual Result<SharedPtr<const text::FontFaceData>>
    AcquireFace(ObjectHandle face, const FontFace& settings) noexcept = 0;
};
Result<UniquePtr<ResolvedFontSpec>> ResolveOpenFont(Allocator&, ObjectRegistry&,
                                                    ObjectHandle font, FontFaceDataSource&);
Result<text::FontFaceDesc> DescribeFontFace(ObjectRegistry&, ObjectHandle face,
                                            int32 subFaceIndex, bool useLineOverrides,
                                            FontFaceDataSource&);
```

   `FontAssetProvider::Resolve`는 lease를 아는 구현으로 같은 코드를 쓴다. 로그와 오류는 그대로다. `ResolveOpenFont`는 잘못된 글꼴을 로그 없이 InvalidArgument로 준다. 고치는 동안 편집마다 오류가 로그에 쌓이지 않게 한다. 까닭은 편집기가 검사 결과로 보인다.

2. **face의 자료.** 열린 패키지의 bulk 저장소(`EditorPackageInfo::store->ReadBulk`)에서 원본을 읽어 `FontFaceData::TryCreate`(메모리)로 만든다. 로딩 방식(LazyLoad·Stream)은 쓰지 않는다. (에셋, `BulkDataRef`)마다 하나를 두고 약한 참조로 기억하므로 hinting만 바꾸면 원본을 다시 읽지 않는다. 모든 글꼴 창이 함께 쓴다(모듈에 하나).

3. **방식을 고정한 face**(FD40). `text::FontDistanceFieldSettings`에 칸 둘을 더한다.

```text
    // 참이면 기기 정책과 위의 설정을 보지 않고 fixedRaster로만 그린다(글꼴 편집기의 비교 줄).
    bool isFixed = false;
    FontFaceRaster fixedRaster{};
```

   `ResolveFontFaceRaster`가 맨 앞에서 본다. `IsValidFontDistanceFieldSettings`는 고정한 ppem도 8–256인지 본다(Bitmap이면 0). 에셋의 `FontDistanceFieldSettings`에는 두지 않는다. 저장되는 값이 아니다. `ui.font.distance_field_enable`이 거짓이면(거리장 끔) UE처럼 안내 글을 보이고 Reference만 그린다.

4. **키.** 줄마다 키가 다르다. 키는 창이 만드는 `Guid`이고 에셋 id가 아니다. 줄이 같은 동안 키도 같다. 편집이 있으면 그 키의 `version`을 올리고 `Revision`을 올린다. 화면은 `FontStyle::font`에 그 키를 넣은 보통 `TextLabel`이다.

5. **FontText에 붙이기.** 셸의 `ui::FontText`에 `AddFontSource`로 붙이고, 그 번호로 `FontTextShaper`를 만든다. 셸이 편집기에 주는 재료(`AssetEditorPreviewArgs`)에 `ui::FontText* text`를 더한다(셸 밖 시험이면 null — 안내 글). 창의 release는 레이블을 먼저 없애고 `RemoveFontSource`를 부른다. `FontText`를 닫는 때(셸 끝)보다 창의 release가 먼저다.

6. **비용.** 크기나 글만 바꾸면 조합 기술을 다시 만들지 않는다. 배율을 끄는 동안의 큰 글자는 atlas를 넘칠 수 있고, 그때는 atlas 밖 텍스처나 다음 프레임 비움이 받는다(6.7절). 창이 가려져 있으면 줄을 만들지 않는다.

### 17.10 검사 결과를 칸에 보이기

`ValidateFont`와 `ValidateFontFace`를 문서가 바뀔 때마다 다시 부른다. 결과는 칸마다 하나의 표시(경고 아이콘과 붉은 테두리, 툴팁에 까닭)다. 잘못은 붉은색, 알림(`SubFaceCountUnknown`·`PageContentChanged`)은 노란색이다.

| 잘못 | 보이는 칸 |
|---|---|
| `EmptyDefaultTypeface`·`EmptySubTypeface` | 그 typeface의 머리글 |
| `RepeatedEntryName`·`UnreadableFace`·`SubFaceOutOfRange`·`SubFaceCountUnknown` | 그 entry 칸 |
| `ScalingNotPositive` | 그 배율 칸 |
| `InvalidCharacterRange` | 그 구간 칸 |
| `EmptyCulture`·`RepeatedCulture` | Cultures 칸 |
| `DefaultSizeOutOfRange` | Details의 그 행 |
| 페이지의 잘못(`UnreadablePage`·`PageInfoMismatch`·`CharacterOutsidePage`·`PageSizeChanged`·`PageContentChanged` 등) | Texture Pages의 그 페이지, 페이지를 모르는 것은 패널 맨 위 한 줄 |

문구는 `Loc`이다. `DescribeFontIssue`의 영어 문장은 로그용이고, 화면 문구는 `EditorFont`가 종류마다 둔다. 같은 종류가 수천 개일 수 있으므로(문자 표) 페이지마다 종류별로 묶어 수를 보인다.

face가 entry 안에서는 멀쩡해도 face 자신이 잘못일 수 있다(`ValidateFontFace`). 그때 entry 칸에 "This font face has errors. Open it to fix them."을 보인다.

### 17.11 FontFace 창

- 배치는 위 85% Details, 아래 15% Preview다. 툴바는 Save·Browse 다음에 Reimport, Export다.
- Details의 맨 위에 원본 파일 줄: 파일 이름, 툴팁은 전체 경로, 파일 고르기, 내보내기. 파일 고르기는 임포트 기록이 있으면 새 파일로 재임포트(`AssetWindowReimport`의 `NewFile`)다. 기록이 없는 FontFace(복제해서 기록이 끊긴 것 등)는 `FontFaceImporter`에 `fillsExistingAsset`을 주어 처음 넣는다. 재임포트는 `sourceData`와 하위 face 수만 바꾼다(14.4절).
- 내보내기는 원본 byte를 그대로 쓴다. 확장자는 원본 파일의 것이고, 모르면 내용으로 정한다(ttf·otf·ttc·otc). UE는 늘 `.ttf`다.
- 하위 face 목록: "Faces" 행에 번호·family·style·글리프 수. 읽기 전용이다. 비트맵 전용 글꼴이면 거리장을 켤 수 없다고 알린다(5.1절).
- 거리장: "Distance Field" 범주에서 켬·끔이 먼저이고, 해상도는 "Single-Channel Resolution"·"Multi-Channel Resolution" 묶음 둘이다. 꺼져 있으면 두 묶음과 재정의 표를 숨긴다.
- Preview는 17.8절이다.

### 17.12 함께 바뀌는 다른 모듈

| 모듈 | 바뀌는 것 | 맡은 세션 |
|---|---|---|
| `EditorBackend` | [63장](../RocksStrata/63-AssetSubobjects.ko.md) | Strata가 UI에 맡김(2026-12-31) |
| `TextLayout` | 고정 래스터(17.9절 3), `UnicodeBlocks.h`(블록 표) | UI |
| `Font` | `FontFaceDataSource`·`ResolveOpenFont`·`DescribeFontFace` | UI |
| `FontTools` | 두 임포터의 `fillsExistingAsset` | UI |
| `EditorFramework` | `AssetEditorPreviewArgs::text`, 종류 두 줄 옮기기 | Strata에 알림 |
| `RocksStrata`·`FoundationTests` | 모듈 목록 | UI |

**유니코드 블록 표**(`TextLayout/UnicodeBlocks.h`): `struct UnicodeBlock { StringView name; uint32 first; uint32 last; }`, `Span<const UnicodeBlock> UnicodeBlocks()`(처음 값 차례), `const UnicodeBlock* FindUnicodeBlock(first, last)`(두 끝이 모두 같은 것). 유니코드 문자 자료(UCD)의 `Blocks.txt`에서 만든 표다. 저장소의 UCD 판(18.0.0)과 같은 판을 받아 `Core/Source/ThirdParty/UnicodeData`에 두고, 이미 있는 유니코드 표 생성 방식을 따른다. 데이터를 시작할 때 읽지 않는다.

### 17.13 단계

| 단계 | 내용 | 끝난 것으로 보는 조건 |
|---|---|---|
| UT4f1 | 63장 AS1a | 63.5절 시험 |
| UT4f2 | 17.12절의 `TextLayout`·`Font`·`FontTools`·`AssetEditorPreviewArgs::text` | 17.14절 1–4 |
| UT4f3 | `EditorFont` 모듈, 종류 옮기기, FontFace 창 | 17.14절 5, 스냅샷 |
| UT4f4 | Font 창(On Demand), 조합 글꼴 패널, Preview, 검사 표시 | 17.14절 6·7, 스냅샷 |
| UT4f5 | Prebaked: Texture Pages, 페이지 파일, 종류 바꾸기, Prebaked Preview | 17.14절 8, 스냅샷 |
| UT4f6 | 썸네일, self-test 검사, 문서 | 17.14절 9 |

단계마다 커밋하고, 빌드와 시험은 묶음으로 한다.

### 17.14 시험

1. **블록 표**: 겹치지 않고 차례가 맞다, 처음은 16의 배수이고 끝은 15로 끝난다, 0x0000–0x007F가 "Basic Latin", 한 끝만 같은 구간은 찾지 못한다, 수가 `Blocks.txt`와 같다.
2. **고정 래스터**: 정책이 Bitmap·끔이어도 고정한 방식과 ppem이 나온다. 설정이 꺼진 face도 같다. ppem 7·257은 잘못이다. 고정 값이 다르면 다른 face다.
3. **`ResolveOpenFont`**: 저장하지 않은 편집(이름, 구간, 배율, 언어, hinting, 새 보조 typeface)이 기술에 나온다. 같은 에셋을 `FontAssetProvider`로 푼 결과와 값이 같다. 잘못된 글꼴은 InvalidArgument이고 로그가 없다.
4. **`fillsExistingAsset`**: 기록 없는 Font와 FontFace에 처음 넣기, undo로 앞 값, 다른 타입에는 듣지 않음.
5. **FontFace 창**: 행 열 개의 방식과 ppem, 거리장 끔이면 한 줄, 근사는 처음에 꺼짐, 설정을 고치면 줄이 따라 바뀜, 내보낸 파일이 원본과 byte까지 같음, 읽기 전용.
6. **조합 패널**: 17.5절의 편집마다 값, undo·redo, 거래 제목, 한 번에 undo 하나. 이름 거절 셋. 칸의 수가 그대로인 편집 뒤 키 초점과 스크롤이 남음. 구간의 글자 칸에 U+1F600, 결합 문자 둘이 든 글, 빈 글, `0x110000`. Cultures의 빈 항목과 중복. 보조 typeface를 지우고 저장한 파일에 그 객체가 없음. 다른 창이 고친 것이 패널에 나옴.
7. **Preview**: entry 하나에 없는 글자가 다른 face로 넘어가지 않음, 편집이 저장 없이 보임, 창을 닫은 뒤 `AttachedTextCount`가 0, FontFace 문서의 편집이 Font 창에 보임.
8. **페이지**: 내보내고 그대로 읽으면 화소가 같음(마스크와 거리장), 크기가 다른 파일 거절, 여럿 가운데 하나가 잘못이면 아무것도 안 바뀜, undo, `PageContentChanged` 표시, 종류 바꾸기 양쪽과 취소·undo.
9. **화면**: Strata self-test에서 두 창을 열고 글자가 그려졌는지 본다(빈 창과 다름). 스냅샷을 직접 확인한다: On Demand(보조 typeface 둘, 잘못 하나), Prebaked(마스크와 거리장), FontFace(거리장 켬), 좁은 폭, 읽기 전용. 창을 여는 시험은 숨은 데스크톱에서 돌린다.

### 17.15 UE와 다른 점

- 미리보기는 저장 전 편집을 바로 보인다(UE도 같다). 다른 창에서 고친 FontFace도 따라온다(UE는 face 변경 통지로 같다).
- 검사 결과를 칸에 보인다. UE는 보이지 않는다.
- 구간의 글자 칸이 U+FFFF 위를 받는다. Cultures 편집이 실행 취소된다.
- 페이지 파일은 PNG다. TGA도 읽는다.
- Prebaked로 바꿀 때 시스템 글꼴 이름이 아니라 글꼴 파일을 고른다(FD11).
- 배경색과 글자색을 사용자 설정으로 기억한다.
- 원본 파일의 확장자를 지켜 내보낸다. 하위 face를 골라 미리 본다.

### 17.16 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-31 | 첫 판 |
