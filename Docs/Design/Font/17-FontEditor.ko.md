# 글꼴 설계 — 17. 글꼴 편집기 세부 설계

[목차](README.ko.md)

## 17. 글꼴 편집기 세부 설계

`Font`와 `FontFace`를 더블클릭하면 열리는 편집기 창 둘이다. UE 5.8 `FontEditor` 모듈에 대응한다. [5.5절](05-ImportCook.ko.md)의 요구를 채운다. 에셋의 칸과 검사는 [4장](04-Assets.ko.md), 미리 구운 글꼴은 [16장](16-Ft5Design.ko.md), 셸 계약은 [Rocks Strata](../RocksStrata/README.ko.md) 33장, 에셋 안 객체의 실행 취소는 [Rocks Strata 63장](../RocksStrata/63-AssetSubobjects.ko.md)이 정한다.

상태: 개정 8(2027-01-01 — UT4f7 구현 반영). 세 검증(독립 설계, 반례, 사실 확인)은 개정 2에서 반영했다.

### 17.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor/FontEditor/Private` 아래다.

| 사실 | 근거 |
|---|---|
| Font 창 배치(`Standalone_FontEditor_Layout_v4`): 왼쪽 65%는 위 85%에 Texture Pages·Composite Font 탭 묶음, 아래 15%에 Preview. 오른쪽 35%는 위에 Details, 아래에 Page Details | `FontEditor.cpp` `InitFontEditor` |
| Offline 글꼴은 Texture Pages·Page Details만, Runtime 글꼴은 Composite Font만 보인다. 맞지 않는 탭은 닫고 Window 메뉴에서도 숨긴다 | 같은 파일 |
| `FontCacheType`을 바꾸면 "Really change the font cache type?"을 묻는다. 거절하면 되돌리고, 받으면 앞의 자료를 버리고 다시 만든다(Offline은 글꼴 고르기, Runtime은 빈 글꼴). 창의 탭도 그때 바꾼다 | `NotifyPostChange`, `RecreateFontObject` |
| 툴바: Update, Update All, Export, Export All / Background, Foreground. 페이지 파일은 TGA이고 이름은 `<글꼴>_Page_<번호>`다. 크기가 다른 그림은 거절한다. Export는 페이지 하나여도 폴더를 고른다. Update All은 페이지마다 따로 하고 하나가 실패해도 계속한다 | `FillToolbar`, `ExportPage`, `ImportPage` |
| Preview: 화면이 위, 그 아래에 글 칸(처음 값 "The quick brown fox jumps over the lazy dog"), 배율 1–10, "Draw Font Metrics"(Runtime 글꼴에만). 검은 바탕에 흰 글. 조합 글꼴은 기본 typeface의 entry마다 한 줄(이름, 글)이고 다른 typeface로 넘어가지 않는다 | `SFontEditorViewport.cpp` |
| metric 표시: 글리프 칸(주황), 글자 묶음 칸(노랑), 기준선(빨강), 줄 칸(초록)과 범례 | 같은 파일 |
| 조합 글꼴 패널: Default Font Family, Fallback Font Family(배율, Add Font Override), Sub-Font Family마다(이름, Cultures, 배율, Add Font Override, 삭제, 문자 구간), Add Sub-Font Family | `SCompositeFontEditor.cpp` |
| entry는 180×120 칸이다: 이름(누르면 고침. 그 entry의 글꼴로 그린다), 에셋 칸, 파일 고르기, 하위 face 콤보(둘 이상일 때), 삭제. 끝에 "Add Font" 칸 | `STypefaceEntryEditor` |
| 구간은 180×160 칸이다: 유니코드 블록 콤보(이름순. 맞는 블록이 없으면 "Custom"), 처음과 끝을 글자·16진·10진 칸 셋으로 | `SCharacterRangeEditor`(목록은 `SSubTypefaceEditor`) |
| 빈 이름과 "None", 같은 typeface 안의 같은 이름은 거절한다 | `STypefaceEditor::OnVerifyFontName` |
| 파일 고르기는 저장할 곳을 물은 뒤 새 `UFontFace`를 만들고 entry에 넣고 그 편집기를 연다 | `OnTypefaceEntryFontPathPicked`(952–976행), `SaveFontFaceAsAsset` |
| FontFace 창(`Standalone_FontFaceEditor_Layout_v1`): 위 85%에 Details, 아래 15%에 Preview | `FontFaceEditor.cpp` |
| FontFace Preview: 행 열(Reference, 근사·SDF·MSDF 각각 Low·Medium·High), 글 칸, 크기 4–256, 보일 행 고르기(근사 셋은 처음에 꺼짐). 거리장이 꺼진 face는 Reference 한 줄 | 같은 파일 |
| FontFace 세부: 원본 파일 줄(이름, 파일 고르기, 내보내기), 거리장 해상도는 "Single-Channel"·"Multi-Channel" 묶음 둘이고 거리장이 꺼지면 숨긴다 | `FontFaceDetailsCustomization.cpp` |
| 썸네일: 조합 글꼴은 글꼴 이름을 entry마다 한 줄씩(28pt), 미리 구운 글꼴은 첫 페이지. `UFontFace`에는 없다 | `UnrealEd` `FontThumbnailRenderer.cpp` |

UE의 결함 셋은 따르지 않는다. Cultures를 확정할 때 실행 취소 기록이 없다. 구간의 글자 칸이 `TCHAR` 하나라 U+FFFF 위의 글자를 넣지 못한다. 구간의 처음이 끝보다 커져도 그대로 저장하고 알리지 않는다.

### 17.2 결정

| ID | 정할 것 | 결정 | 대안과 까닭 |
|---|---|---|---|
| FD38 | 모듈 | 엔진 모듈 `EditorFont`(`Engine/Source/Editor/EditorFont`) | 플러그인: 글꼴은 엔진의 기본 에셋이고 `EditorTexture`·`EditorAudio`와 같은 자리다 |
| FD39 | 미리보기가 읽는 것 | 열린 에셋 객체(저장 전 편집 포함)에서 바로 조합 기술을 만든다 | 셸이 이미 가진 `UiAssetFonts`: 저장 전 편집도 보이지만 편집마다 쿠킹을 기다린다. 새 에셋과 읽기 전용 에셋을 보이지 못하고, 일부가 잘못된 글꼴은 통째로 그리지 못한다 |
| FD40 | 거리장 행을 고정하는 법 | face 설정에 "이 방식으로만" 값을 둔다(17.9절 3) | UE처럼 기기 모드 재정의 표를 채운 사본: 기기 정책이 Bitmap(기본값)이면 재정의 표를 보지 않아 거리장이 그려지지 않는다 |
| FD41 | 잘못된 값 | 막지 않고 그 칸에 알린다. 이름의 빈 값·중복만 거절한다(UE와 같다) | 저장을 막기: FD28이 이미 정했다 |
| FD42 | 페이지 파일 | PNG로 내보내고, 읽을 때는 PNG·TGA 등 `ImageCodec`이 읽는 2D 그림을 받는다 | TGA로 내보내기: 인코더가 없고, 알파를 담는 데는 PNG가 같다 |
| FD43 | 종류 바꾸기 | On Demand → Prebaked는 글꼴 파일을 골라 굽는 임포트다. 반대는 편집이다. 둘 다 앞의 자료를 버리고(UE와 같다) undo 하나로 되돌린다(17.6절) | 빈 Prebaked 글꼴 만들기: 그려지지 않는 글꼴이 남는다. 앞의 자료를 남기기: 쓰지 않는 FontFace가 쿠킹에 들어가고 글꼴을 읽을 때마다 함께 올라온다 |
| FD44 | 구간의 글자 칸 | 글자 하나(결합 문자 없는 code point 하나, U+10FFFF까지) | UE의 BMP 제한 |
| FD45 | 유니코드 블록 이름 | 유니코드의 공식 이름 그대로. 번역하지 않는다 | UE는 번역 문구: 이름이 300개가 넘고 표준의 고유 이름이다 |
| FD46 | 종류가 바뀐 창 | 창의 내용을 다시 만든다. 문서와 undo 기록은 그대로다(17.4절) | 열린 채 탭만 바꾸기: 저장된 배치가 종류마다 달라 옮길 자리가 없다 |
| FD47 | 페이지 그리기 | 원본 화소를 이 창의 UI 텍스처로 직접 올린다(17.7절) | `ShareTexture`: 페이지는 알파만 쓰는 G8이라 붉은 사각형으로 보이고, 저장 전 페이지는 준비되지 않았다고 답한다 |

### 17.3 모듈과 등록

`EditorFont`는 `EditorTexture`와 같은 모양이다. `PostEngineInit`에 올라오고 `Startup`에서 셸 확장에 등록하며, Strata가 `StrataFeatureModules`와 `DynamicModules`로 싣는다. 서버 타깃과 게임에는 없다.

- **종류.** 셸 표(`ShellAssetKinds.cpp`)의 `Font`·`FontFace` 두 줄을 옮긴다. `Loc` 키·아이콘·색·분류는 그대로다. `Font`는 새로 만들 수 있고 `FontFace`는 만들 수 없다(지금과 같다).
- **편집기 둘.** `FontEditor`("Font Editor", `Font`)와 `FontFaceEditor`("Font Face Editor", `FontFace`).
- **명령 셋** 둘, 툴바와 Asset 메뉴의 묶음, 썸네일 하나(`Font` — 17.8절).
- **설정.** Preview의 배경색·글자색은 사용자 설정이다(`FontEditorSettings`). UE는 창마다 검정·흰색으로 다시 시작하지만, 텍스처 편집기의 배경색과 같은 규칙을 쓴다. 글·배율·metric 표시는 창마다다(UE와 같다).

UT4f2가 종류 둘과 `FontFaceEditor`를, UT4f5가 `FontEditor`와 사용자 설정을 올린다. 명령 셋과 메뉴도 그때 함께다.

다 만들었을 때의 의존(비공개, 쓰는 단계에서 더한다): `ModuleLoader`·`EditorShellApi`·`EditorFramework`·`EditorBackend`·`AssetDatabase`·`Inspector`·`Config`·`Font`·`Texture`·`TextLayout`·`TextLayoutBackend`·`UiWindowHost`·`UiFramework`·`UiCore`·`ToolElements`·`Input`·`PlatformWindow`·`PlatformBase`·`DesktopDialogs`·`RasterCodec`·`ImageCodec`·`Localization`. `TextLayoutBackend`는 하위 face 이름을 읽는 `InspectFontFile` 때문이다. 에디터 모듈은 ClientOnly 모듈에 의존할 수 있다(`EditorFramework`가 이미 그렇다).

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
- **열려 있는 동안 종류가 바뀌면**(17.6절, 그것의 undo·redo) 창의 내용을 다시 만든다(FD46). `layoutVariant`는 창을 만들 때 정해지므로 창 서비스에 `AssetEditorWindow::RequestContentRebuild()`를 더한다(공장 인자 `AssetEditorArgs::window`로 받는다). 셸은 **다음 프레임 갱신**에 치던 칸을 확정하고, 지금 배치를 옛 variant로 저장하고, 내용의 release를 부르고, 같은 문서로 공장을 다시 불러 새 variant의 배치를 되살린다. 문서, undo 기록, 창의 자리와 크기, 상태 표시줄, 서랍은 그대로다. 다음 프레임인 까닭은 청하는 코드가 버릴 Element의 처리기 안이기 때문이다.
  - 띄운 탭의 창은 먼저 빠지고, 새 variant의 배치에 떠 있는 창이 있으면 그것이 다시 열린다. 열린 그래프 편집과 값 끌기는 취소된다(닫기와 같다).
  - 닫기나 저장을 묻는 동안에는 답을 기다린다. 물음의 주인이 버릴 내용이기 때문이다. 창이 닫히면 요청도 사라진다.
  - 다시 만들기가 실패하면 문서를 닫고 창을 닫으며 오류 창을 보인다. 저장하지 않은 편집은 패키지에 남아 다시 열면 보인다.
- 툴바: 공통 묶음(Save·Browse) 다음에 On Demand는 Reimport 없음, Prebaked는 `Reimport`·`Bake Settings…` | `Update`·`Update All`·`Export`·`Export All`이다. Background·Foreground는 두 종류 모두에 있고 누르면 색 고르기 팝업이 열린다. Asset 메뉴에도 같은 명령이 있다.
- 문서의 revision이 바뀌면(편집, undo, redo) 패널·Preview·검사 결과를 다시 맞춘다. 이 창의 글꼴이 쓰는 FontFace 문서가 바뀌어도 Preview와 검사를 다시 맞춘다(FontFace 창에서 hinting을 고치면 Font 창의 글자가 바로 바뀐다). Prebaked는 페이지 `Texture2D`도 본다. 변경은 공유 기록부의 통지에 든 패키지 목록으로 안다. 패키지가 하나라도 겹치면 통지 하나에 한 번만 다시 맞춘다.
- **저장.** Prebaked의 페이지는 별도 패키지다. 이 창의 Save는 고친 페이지도 함께 저장한다. 페이지만 남겨 두면 글꼴과 페이지가 어긋난 채 디스크에 남는다. 셸 계약(`AssetEditorContent`)에 "딸린 패키지"의 목록을 주는 함수 `companions`를 더한다.
  - host는 목록에서 열려 있고 저장하지 않은 것만 본다. 하나라도 있으면 글꼴 자신을 고치지 않았어도 창 제목에 `*`가 붙는다.
  - Save는 딸린 것을 먼저, 글꼴을 마지막에 저장한다. 딸린 것이 하나라도 실패하면 글꼴은 저장하지 않고, 실패한 파일의 이름을 보인다. 앞서 저장한 것은 저장된 채다. 끊긴 참조로 거부되면 그 참조를 묻고, 답이 오면 글꼴까지 이어서 저장한다.
  - 사용자가 고르지 않은 파일이 저장됐으므로 "Saved Rock and 2 other assets" 알림을 띄운다(재임포트가 함께 저장할 때와 같다).
  - 끝내기 물음은 더할 것이 없다. 창을 닫을 때는 저장을 묻지 않고, 끝낼 때의 Save Content가 열린 패키지를 모두 세므로 페이지도 이미 줄로 나온다. 거기서 페이지만 끄는 것은 사용자의 선택이라 막지 않는다.
- **Details.** `compositeFont`는 숨긴다(`FontDetailsLayout`). 일반 배열 편집은 `FontSubTypeface`를 목록에서 빼기만 하고 객체를 지우지 않아 파일에 끊긴 객체가 남는다(63.1절). Font Type 행은 17.6절이 다룬다.
- **닫기.** 셸의 `CloseDocument`가 내용을 버리기 전에 `EditCommands::CancelDocumentDrags`를 부른다. 배율을 끄는 도중 창이 닫혀도 열린 끌기가 남지 않는다. 모든 에셋 편집기에 듣는다.

### 17.5 조합 글꼴 패널

`CompositeFontPanel`은 세로로 스크롤하는 목록이다. 순서와 칸은 UE와 같다.

1. **Default Font Family.** 머리글과 툴팁, 본문은 entry 칸들이다.
2. **Fallback Font Family.** 머리글 오른쪽에 Scaling Factor와 Add Font Override.
3. **보조 typeface마다.** 머리글(누르면 이름을 고침 — 비면 "Sub-Font Family #N". 그 기본 문구를 그대로 확정하면 이름을 비운 채 둔다), Cultures, Scaling Factor, Add Font Override, 삭제. 본문은 문자 구간 칸들, 그 아래 entry 칸들.
4. **Add Sub-Font Family** 단추. 더하면 바로 이름을 고치게 한다.

**entry 칸**(`TypefaceEntryTile`)

- 이름(`InlineEditableText`)은 셸 글꼴로 그린다(UE도 같다 — `GetPreviewFontStyle`은 어디서도 부르지 않는다). 그 글꼴의 모양은 Preview가 보인다. 빈 이름·"None"과 같은 typeface 안의 같은 이름은 까닭을 보이고 거절한다. 이름 비교는 `Name`의 비교(대소문자 무시)다.
- 에셋 칸(`InspectorObjectEntryBox`, `FontFace`만). 바꾸면 하위 face 번호는 0이 된다(UE와 같다). 비울 수 있다.
- 파일 고르기: 글꼴 파일 하나를 고른다(처음 폴더는 마지막으로 쓴 폴더) → 새 FontFace를 둘 곳을 묻는다(처음 폴더는 이 Font의 폴더. `/Engine` 글꼴이면 `/Game`. 이름은 파일 이름) → `EditorAssetSession::Import`로 가져온다(임포터는 `FontFaceImporter`, 옵션은 `createFont = No`) → entry에 넣고 → 그 FontFace 창을 연다. 가져오기는 새 파일이라 실행 취소되지 않고, entry에 넣는 것만 undo 하나다(UE와 같다).
  - 임포트는 열린 모든 창의 undo 기록을 지웠다. 끝 정리가 스스로 연 패키지를 닫을 때 닫기 guard를 거치는 `CloseOpened`를 불렀기 때문이다. 복제와 새 에셋 만들기도 같았다. UT4f4가 묻지 않고 닫는 `DiscardOpened`로 모두 고친다([RocksStrata 19.5절](../RocksStrata/19-EditDocuments.ko.md)).
- 하위 face 콤보: face의 하위 face가 둘 이상일 때만 보인다. 줄은 `N: <family> <style>`이다. 이름은 원본에서 읽어 face의 자료마다 한 번 만든다(4.2절 — 저장하지 않는다). 읽지 못하면 번호만 보인다.
- 삭제 단추. 기본 typeface의 마지막 entry도 지울 수 있다(UE와 같다. 검사가 알린다).
- "Add Font" 칸: 이름 "Font"(쓰고 있으면 `Font_2`부터)로 더하고 바로 이름을 고치게 한다.

**칸의 정체.** 묻는 창이 떠 있거나 이름을 고치는 동안 목록이 바뀔 수 있다(undo, 다른 창). 칸은 (typeface를 가진 객체, 번호, 시작할 때의 이름과 face)를 기억하고, 확정할 때 다르면 버린다. 가져오기는 끝났는데 칸이 다르면 새 에셋만 남고 entry는 고치지 않는다. 다른 까닭으로 넣지 못하면 그 오류를 보인다. 지운 보조 typeface를 가리키는 편집도 버린다(지운 객체는 실행 취소를 위해 살아 있으므로 지금 목록에서 찾는다). 칸을 다른 항목에 다시 묶을 때는 이름 고치기를 취소한다.

**Add Font Override**는 기본 typeface의 이름 가운데 이 typeface에 없는 것의 목록이다. 고르면 그 이름의 빈 entry를 더한다. 고를 것이 없으면 꺼진다.

**Cultures**는 `;`로 나눈 글 한 줄로 고친다(UE와 같다). 확정할 때 앞뒤 빈칸과 빈 항목을 버리고, 겹친 것은 처음 것만 남긴다. 저장은 `Array<Name>`이다. undo 하나다.

**구간 칸**(`CharacterRangeTile`)

- 블록 콤보: 검색되는 목록이다. 이름순이다. 줄은 블록 이름, 툴팁은 `이름 (0xXXXX - 0xXXXX)`. 지금 구간과 처음·끝이 모두 같은 블록이 없으면 "Custom"이다. 고르면 처음과 끝을 함께 바꾼다. 목록은 펼치거나 초점이 들어올 때 채운다. 닫힌 콤보에서 ↑↓를 누르면 앞뒤 블록을 바로 고른다.
- 처음과 끝: 글자 칸, 16진 칸(`0x%04x`), 10진 칸. 하나를 확정하면 나머지 둘이 따라 바뀐다. 읽을 수 없는 글과 U+10FFFF를 넘는 수는 확정할 때 앞 값으로 되돌린다. 보이지 않는 문자(제어 문자, 짝 없는 surrogate 자리)는 글자 칸이 비고 16진과 10진만 보인다.
- 처음이 끝보다 커지는 값은 받는다. 두 칸을 차례로 고치는 동안 늘 지나가는 상태라 막으면 고칠 수 없다. 대신 칸에 `InvalidCharacterRange`를 보인다.
- "Add Character Range" 칸: {0, 0}을 더한다. UE도 0–0을 넣지만 UE의 `FInt32Range(0, 0)`은 빈 구간이고 우리의 구간은 끝을 포함하므로 U+0000 하나다. 글에 나오지 않는 문자라 결과는 같다.

**배율**은 숫자 칸이다. 처음 범위 0.01–10, 0 이하는 받지 않는다. 끌어서 바꾸는 동안은 undo 하나다(`BeginInteractive`).

**편집은 모두 `EditCommands`를 지난다.** `Font`의 `compositeFont`를 고치는 것은 `EditFields`(필드 하나), `FontSubTypeface`의 칸은 그 객체에 `SetProperty`나 `EditFields`다. 보조 typeface를 더하고 지우는 것은 63장의 진입점과 `EditFields`를 거래 하나로 묶는다. 담는 자리는 (이 Font, `compositeFont`)다. 지울 때는 목록에서 먼저 뺀다. 거래의 제목은 UE의 것을 쓴다(Add Font, Delete Font, Rename Font, Set Font Face Asset, Change Sub-Face, Set Scaling Factor, Add Character Range, Delete Character Range, Update Character Range, Add Sub-Font Family, Delete Sub-Font Family, Set Font Family Display Name, Add Font Override). Cultures는 "Set Cultures"다.

**다시 짓기.** 편집마다 패널 전체를 다시 지으면 스크롤 자리와 키 초점을 잃는다. 문서가 바뀌면 다음 프레임에 한 번 맞춘다. 보조 typeface의 구역은 객체 handle로 짝을 찾아, 어긋난 자리부터 빼고 넣는다. entry와 구간의 칸은 수만 맞춘다: 끝에서 더하거나 빼고, 남은 칸에 값을 다시 묶는다. 같은 값을 다시 묶는 것은 아무 일도 아니다.

**읽기 전용 창**에서는 모든 칸이 꺼지고 더하기·지우기 단추가 없다. 에셋 칸의 찾아가기는 남는다.

**글꼴이 `DefaultStyle`이면**(`runtimeSource`) 조합 글꼴이 쓰이지 않는다. 패널은 그대로 두고 맨 위에 "This font uses the default font of the engine. The fonts below are ignored." 한 줄을 보인다. UE는 알리지 않는다.

### 17.6 종류 바꾸기

Details의 Font Type을 바꾸면 묻는다. `cacheType`은 보통 필드로 고치지 않고 사용자 정의 행이 다룬다. 읽기 전용이면 행이 꺼진다. 물음은 앞의 자료를 버린다고 알리고, 되돌릴 수 있다는 말도 넣는다.

- 행은 `Font` 분류의 맨 위에 선다. 콤보에서 다른 종류를 고르면 값을 쓰지 않고 바꾸기를 청하고, 콤보는 다시 지어 지금 종류로 돌아온다. 그래서 물음을 취소해도 화면과 자료가 어긋나지 않는다. 행의 되돌리기 단추도 값을 쓰지 않고 On Demand로 바꾸기를 청한다.
- 이미 그 종류면 묻지 않는다. 묻는 동안과 Bake Settings 창이 열린 동안에는 다시 굽는 명령이 모두 꺼진다.
- 임포트할 수 없는 때(다른 임포트가 도는 중 등) Prebaked를 고르면 묻기 전에 그 까닭을 알린다.

**On Demand → Prebaked.** Yes면 "Bake Settings" 창이 뜬다(아래). 굽기를 누르면 `PrebakedFontImporter`가 이 에셋에 넣는다. 취소하면 아무것도 바뀌지 않는다. 한 거래("Change Font Type")의 차례는 이렇다.

1. `cacheType`을 Prebaked로, `compositeFont`를 빈 값으로 고친다.
2. 임포트가 페이지를 만들고 `prebaked`를 채운다.
3. 목록에서 빠진 `FontSubTypeface`를 63장의 진입점으로 지운다.

어느 하나라도 실패하면 거래를 취소해 앞 상태로 돌아간다.

`EditorAssetSession::ReimportOpen`은 자기 거래를 열고 닫으므로 이 셋을 담을 자리가 없다. 전환을 위한 인자를 더한다.

```text
struct AssetImporterSwitch {
    StringView importer;        // 이 임포터로 넣는다
    StringView title;           // 거래의 제목("Reimport <이름>" 대신)
    AssetReimportEdits* edits;  // null이면 없다
};
class AssetReimportEdits {      // 같은 거래 안에서 임포트 앞뒤로 불린다. 실패하면 모두 취소한다
    virtual Result<void> BeforeImport(TransactionHistory&) noexcept = 0;
    virtual Result<void> AfterImport(TransactionHistory&) noexcept = 0;
};
```

- 임포트 기록이 없으면 지정한 임포터의 첫 임포트다([AssetSystem 7.1절 32의 3.1](../AssetSystem/07.32-FirstImport.ko.md)). 같은 임포터의 기록이 있으면(전에 Prebaked였다) 재임포트라 페이지 에셋을 다시 쓴다. 다른 임포터의 기록이 있으면 Unsupported다.
- `PrebakedFontImporter`에 `fillsExistingAsset`을 주지 않는다([16.2절](16-Ft5Design.ko.md) 그대로). 주면 브라우저의 "파일로 채우기"가 On Demand 글꼴에도 떠서 묻지 않고 종류를 바꾼다.
- 임포터는 있던 글꼴이 On Demand면 거부한다. 종류를 되돌린 글꼴은 임포트 기록이 남아 있어 브라우저의 Reimport가 쓰지 않는 자료를 조용히 굽기 때문이다. 까닭("This font is On Demand. Change its Font Type to Prebaked to bake it again.")을 진단으로 준다. 전환은 1이 먼저라 걸리지 않는다.
- 첫 임포트를 undo하면 새로 만든 페이지 에셋은 열린 채 남는다. 저장한 적이 없고 아무도 가리키지 않으므로 "모두 저장"이 고아 파일을 만들지 않게 한다: 임포트 상태 기록(`ImportStateStep`)이 새로 만든 출력을 알고 있으므로, undo된 동안 그 패키지를 저장 목록과 닫기 물음에서 뺀다. redo하면 다시 넣는다. 다른 패키지가 가리키고 있으면 빼지 않는다(같은 절 3.2).

**Prebaked → On Demand.** Yes면 `EditFields`(`cacheType`, `prebaked`) 하나다. 조합 글꼴은 빈 채다(UE와 같다). 페이지 에셋은 지우지 않는다. 실행 취소가 다시 가리켜야 하기 때문이다. 물음이 페이지가 폴더에 남는다고 알린다. 임포트 기록과 `scalingFactor`도 남긴다. 다시 Prebaked로 바꿀 때 그 설정으로 시작한다.

**Bake Settings 창**(`FontBakeDialog`): 글꼴 파일 줄(고르기)과 굽기 설정의 속성 격자, Bake·Cancel이다. 임포트 기록이 있으면 기록된 파일과 옵션으로, 없으면 빈 파일과 기본값으로 시작한다. 파일이 비었거나 설정이 잘못이면 Bake가 꺼지고 까닭을 보인다. 툴바의 `Bake Settings…`도 같은 창이고 그때는 보통 재임포트다(제목 "Reimport …"). 격자는 저장되지 않는 대리 객체를 편집한다(`SettingsDocument`와 같은 방식). `AssetWindowReimport`에 원본·옵션·전환을 함께 받는 `Import`를 더한다. 파일을 묻지 않고 바로 시작하며, 진행 창·알림·실패 창은 `Request`와 같다.

- 대리 문서(`FontBakeDocument`)는 자기 Registry에 `FontBakeSettings` 객체 하나를 둔다. 옵션 struct는 객체가 아니라 격자에 바로 줄 수 없다. 실행 취소도 이 문서의 것이라 글꼴의 기록에 남지 않는다.
- 기록의 옵션은 `ReadImportRecordOptions`(`AssetDatabase`)로 읽는다. 재임포트가 쓰는 길과 같다. 읽지 못하는 기록은 Warning을 남기고 기본값으로 시작한다. 새 파일과 설정으로 구울 수 있기 때문이다.
- 구울 때는 옵션 전부를 대입으로 넘긴다. 기본값으로 되돌린 옵션도 기록의 값을 덮어야 한다. 줄바꿈이 든 문자 목록은 줄 형식에 담을 수 없어 `characters`만 따로 넘긴다.
- 설정의 검사는 `CheckPrebakedFontOptions`(`FontTools`)다. 임포터도 같은 함수를 쓴다. 까닭은 옵션의 화면 이름으로 부른다. 처음 여는 창의 빈 파일 줄은 알림이고, 기록된 파일이 없어진 것은 잘못이다.
- 손질한 페이지가 있으면 다시 구울 때 사라진다고 이 창에서 알린다. 따로 묻지 않는다.
- 파일을 다시 고르지 않으면 원본을 비워 넘긴다. 그래야 기록된 루트 기준의 위치가 그대로 남는다.
- 창 위의 물음은 `EditorQuestion`이다. 애니메이션 편집기들의 것을 `EditorFramework`로 옮겨 함께 쓴다.

### 17.7 Texture Pages와 페이지 파일

- 바둑판 바탕에 페이지를 위에서 아래로 원래 크기(논리 픽셀 하나에 화소 하나)로 놓고 사이를 4로 띄운다. 휠과 스크롤바로 움직인다. 누르면 고르고, 고른 페이지에 테두리와 옅은 강조색을 보인다. 처음에는 고른 페이지가 없다(UE와 같다). 그때 Page Details는 안내 글이고 `Update`·`Export`는 꺼진다.
- 페이지는 열린 `Texture2D`의 원본 화소를 이 창의 UI 텍스처로 올려 그린다(`AssetEditorPreviewArgs::renderer`의 `CreateTexture` — FD47). 저장 전 편집과 새 페이지가 바로 보인다. 마스크는 RGB를 흰색으로 하고 A를 그대로 섞는다. 텍스처는 페이지의 bulk가 바뀐 때만 다시 올리고, 창의 release가 버린다. 화면 밖의 페이지는 올리지 않는다. 같은 화소면 앞에 올린 것을 다시 쓰고(Preview와 함께 쓴다), 올리지 못한 페이지는 화소가 바뀔 때까지 다시 해 보지 않는다.
- 문서가 바뀌면 줄을 다시 만들지 않고 그대로 맞춘다. 그래서 고른 페이지와 스크롤, 키 초점이 남는다. 창보다 넓은 페이지는 가로로 스크롤한다.
- Page Details는 고른 페이지 `Texture2D`의 세부다. 고칠 수 있고, 고치면 그 페이지의 패키지가 dirty가 되고 이 창의 Save가 함께 저장한다(17.4절). 페이지의 문서는 텍스처 편집기와 나눠 쓴다. 그 창이 닫히며 문서를 닫으면 대상을 비우고 다음 프레임에 다시 연다. 이 창이 연 문서도 스스로 닫지 않는다: 그사이 다른 창이 쓰기 시작했을 수 있다.
- **Export·Export All.** 원본 화소(TextureSource)를 PNG로 쓴다. 둘 다 폴더를 고른다. 처음 폴더는 마지막으로 쓴 폴더다. 이름은 `<글꼴>_Page_<번호>.png`. 이미 있는 파일이 있으면 한 번 묻는다. 알파가 0인 화소의 RGB도 그대로 써야 한다(시험 8).
- **Update·Update All.** 하나는 파일을 고르고, 모두는 폴더를 골라 같은 이름 규칙의 파일을 찾는다(PNG, 없으면 TGA). 페이지 하나라도 파일이 없으면 그 이름을 알리고 아무것도 바꾸지 않는다. 페이지의 원본 크기와 다르면 거절하고 크기를 알린다(UE와 같다). 원본의 형식으로 바꿔 넣는다. 페이지는 알파만 쓰므로 알파 채널이 없는 그림은 거절하고 까닭을 알린다. 모두 읽고 검사한 뒤에 한꺼번에 고치므로 하나라도 잘못이면 아무것도 바뀌지 않는다. undo 하나다. 기록은 `EditRecorded`로 하고 새 bulk는 `StageBulk`로 먼저 올린다. 실패하면 편집이 되돌려진 때(`reverted`)만 `UnstageBulk`로 뺀다. 되돌리지 못한 편집은 그 bulk를 아직 가리킨다.
- 손질한 페이지는 검사가 `PageContentChanged` 알림으로 보인다(16.3절). 다시 구우면(Reimport) 손질은 사라진다. 손질한 페이지가 있으면 Reimport 전에 묻는다.
- 끊긴 페이지는 그 자리에 "Missing page" 한 줄이다. 페이지가 없으면 빈 화면에 안내 글이다.

### 17.8 Preview와 썸네일

**Font Preview**(`FontPreviewPanel`)

- 화면이 위, 그 아래에 글 칸·배율·Draw Font Metrics(On Demand만)다. 글 칸은 초점을 받으면 모두 선택한다.
- **On Demand**: 기본 typeface의 entry마다 한 줄이다. 왼쪽 열은 entry 이름(셸 글꼴), 오른쪽은 글이다. 크기는 `defaultSize` × 배율이다. entry마다 그 face 하나만 든 조합 기술을 만들어 그리므로 다른 face로 넘어가지 않는다. 없는 글자는 그 face의 U+FFFD, 그것도 없으면 `.notdef`로 보인다. face가 비었거나 읽지 못하는 줄은 글자 레이블을 만들지 않고 그 까닭을 셸 글꼴로 보인다. 읽지 못하는 글꼴로 레이블을 만들면 `FontText`가 셸 글꼴로 바꿔 그려 멀쩡해 보인다.
- **Prebaked**: 글을 `prebaked`의 문자 표로 한 줄 놓는다. 자리 계산은 16.7·16.8절의 규칙이다. 페이지 텍스처의 칸을 그린다. 거리장 페이지는 알파를 R8로 올려 UiRender의 거리장 글자 경로(`PaintDistanceField`)로 그린다. 그 경로는 페이지의 값을 이미 받는다: `pixelSpread` = 2 × `distanceFieldRadius`, `bias` = 0.5, `emSpread` = `pixelSpread` ÷ 굽기 높이.
- **metric 표시**: 색과 뜻은 UE와 같다(글리프 칸 주황, 글자 묶음 칸 노랑, 기준선 빨강, 줄 칸 초록). 오른쪽 아래에 범례. 자리는 그린 레이블의 배치에서 읽는다(`FontMetricLabel::CollectMetrics`). 따로 셰이핑하지 않으므로 표시와 글자가 어긋나지 않는다. 글자 묶음 칸은 그 묶음의 글리프 칸을 모두 담는 칸이다.
- **배경색과 글자색**: 툴바의 두 명령이 Preview 탭을 보이고 그 위에 색 고르기를 연다. 끌기를 놓을 때마다 바로 바뀌고 사용자 설정에 저장된다. 취소하면 연 때의 색으로 돌아간다(UE와 같다). 열려 있는 Font 창이 모두 함께 바뀐다.
- 폭을 넘는 글은 잘리고, 줄이 많으면 세로로 스크롤한다.

**FontFace Preview**(`FontFacePreviewPanel`)

- 행은 UE와 같은 열 개다: Reference(비트맵), 근사 Low·Medium·High, SDF 셋, MSDF 셋. 왼쪽 열은 이름과 ppem이다. 근사 셋은 처음에 꺼져 있다. 거리장이 꺼진 face는 Reference 한 줄이다.
- 글 칸, 크기 4–256(처음 값 UE와 같음), 보일 행을 고르는 메뉴(눈 단추). face는 거리장을 켰는데 프로젝트가 껐으면(`ui.font.distance_field_enable`) UE처럼 안내 글을 보이고 Reference만 그린다.
- 하위 face가 여럿이면 UE는 첫 face만 보인다. 여기서는 크기 옆에 하위 face 콤보를 둔다(하나면 없다).
- 거리장 글자는 처음에 자리표시로 그려졌다가 다음 프레임에 바뀐다(6.8절). 미리보기도 같다.

**썸네일**(`Font`): 그리는 일은 모두 썸네일 워커가 한다. UI 스레드는 어느 파일의 어느 자리인지만 읽는다.

- On Demand는 에셋 이름을 기본 typeface의 entry마다 한 줄씩 28pt로 256×256에 그린다. 검은 바탕에 흰 글자다. 왼쪽 위에서 시작하고, 이름이 오른쪽부터 읽는 글이면 오른쪽에 맞춘다. 넘치는 글자와 줄은 잘린다(UE와 같다). 그림의 최대 크기가 256이 아니면 글자도 그 비율로 바뀐다.
- 글자는 CPU 비트맵 래스터로 그린다. 워커가 자기 `TextBackend`와 `FontFaceCache`를 만들고, 줄마다 그 face 하나만 든 조합 글꼴로 셰이핑해 글리프 비트맵을 화소에 섞는다. UI 렌더러의 글리프 atlas를 쓰지 않으므로 썸네일이 atlas를 밀어내지 않는다.
- 비었거나 내용이 잘못된 face의 줄은 건너뛴다. 다른 글꼴로 바꿔 그리지 않는다. 손상된 글리프는 셰이핑이 준 폭이 0이라 빠지고, 줄의 나머지는 그린다. 파일을 읽지 못한 때(다른 프로그램이 잡은 파일 등)는 건너뛰지 않고 그림 전체를 실패로 한다. 줄이 빠진 그림이 정상 키로 파일에 남지 않게 하려는 것이다. 한 줄도 그리지 못하면 그림이 없고 까닭을 Warning으로 남긴다.
- Prebaked는 첫 페이지다. 알파가 글자이므로 검은 바탕에 알파만큼 흰색을 놓는다. 거리장 페이지는 원래 크기에서 글자의 경계를 먼저 구한다: 진하기 = (알파 − 0.5) × 2 × `distanceFieldRadius` + 0.5를 0과 1 사이로 자른 값. 그림의 최대 크기보다 크면 비율을 지켜 줄이고(`raster::ShrinkRgba8`), 작으면 그대로다. 그림의 비율은 페이지와 같다.
- `DefaultStyle`이거나, entry가 없거나, 첫 페이지가 끊긴 글꼴은 그림이 없다(Unsupported — 종류 아이콘).
- 그림에 이름이 들어가므로 이름을 바꾸면 새로 만든다(`AssetThumbnailExtension::showsName` — [Strata 52.4절](../RocksStrata/52-AssetThumbnails.ko.md) 2).

### 17.9 저장 전 글꼴로 글자를 그리는 길

`UiFontSource`의 새 구현 `EditedFontSource`(EditorFont 비공개)가 열린 객체를 읽어 조합 기술을 준다. **모든 글꼴 창이 하나를 함께 쓴다.** `AddFontSource`의 번호는 다시 쓰이지 않으므로 창마다 붙이면 열고 닫을 때마다 쌓인다.

1. **조합 기술 만들기.** 미리보기의 줄은 face 하나씩이다. face의 설정과 자료로 기술을 만드는 부분만 `FontSpecBuilder`에서 떼어 `Font/FontConversions.h`에 둔다. 게임과 편집기가 같은 함수를 쓰므로 글자가 같다.

```text
text::FontFaceDesc MakeFontFaceDesc(const FontFace& face, SharedPtr<const text::FontFaceData> data,
                                    int32 subFaceIndex, bool useLineOverrides) noexcept;
```

   잘못된 face(`ValidateFontFace`)는 편집기가 먼저 거른다. 고치는 동안 편집마다 로그가 쌓이지 않는다. 까닭은 검사 결과로 보인다.

2. **face의 자료.** 열린 패키지의 bulk 저장소(`EditorPackageInfo::store->ReadTransientBulk`)에서 원본을 읽어 `FontFaceData::TryCreate`(메모리)로 만든다. 로딩 방식(LazyLoad·Stream)은 쓰지 않는다. (에셋, `BulkDataRef`)마다 하나를 두고 약한 참조로 기억하므로 hinting만 바꾸면 원본을 다시 읽지 않는다.

3. **방식을 고정한 face**(FD40). `text::FontDistanceFieldSettings`에 칸 둘을 더한다.

```text
    // 참이면 기기 정책과 위의 설정을 보지 않고 fixedRaster로만 그린다(글꼴 편집기의 비교 줄).
    bool isFixed = false;
    FontFaceRaster fixedRaster{};
```

   `ResolveFontFaceRaster`가 맨 앞에서 본다. `operator==`에도 넣는다. face를 가르는 키에는 근사와 SDF의 구분이 없어, 빠지면 두 줄이 같은 글리프를 나눠 쓴다. `IsValidFontDistanceFieldSettings`는 고정한 ppem도 8–256인지 본다(Bitmap이면 0). 에셋의 `FontDistanceFieldSettings`에는 두지 않는다. 저장되는 값이 아니다.

4. **키와 갱신.** 줄마다 키가 다르다. 키는 창이 만드는 `Guid`이고 에셋 id가 아니다. 줄이 같은 동안 키도 같다. 화면은 `FontStyle::font`에 그 키를 넣은 보통 `TextLabel`이다.
   - 편집 통지에서는 "다시 볼 것"만 적는다. 새 조합 기술은 셸의 프레임 앞 갱신에서 만든다. `UiFontSource`의 상태는 프레임 갱신에서만 바뀌고, 준 기술의 포인터는 다음 갱신까지 유효해야 한다.
   - 그 줄의 `FontFaceDesc`가 **실제로 달라진 때만** `version`과 `Revision`을 올린다. 조합 글꼴을 바꾸면 셸 전체의 글리프 cache가 비므로, 이름이나 구간만 고친 편집이 셸을 느리게 하지 않게 한다. `version`은 늘 새 수다(undo로 앞 값이 돌아와도 앞 번호를 다시 쓰지 않는다).

5. **FontText에 붙이기.** 첫 글꼴 창이 셸의 `ui::FontText`에 `AddFontSource`로 붙이고 마지막 창의 release가 뗀다. 모듈의 `Shutdown`에서 떼지 않는 까닭은 `FontText`가 먼저 사라졌을 수 있기 때문이다. 창마다 그 번호로 `FontTextShaper`를 만든다. 셸이 편집기에 주는 재료(`AssetEditorPreviewArgs`)에 `ui::FontText* text`를 더한다(셸 밖 시험이면 null — 안내 글). 창의 release는 레이블을 먼저 없애고 자기 키를 뺀다.

6. **비용.** 크기나 글만 바꾸면 조합 기술을 다시 만들지 않는다. 배율을 끄는 동안의 큰 글자는 atlas를 넘칠 수 있고, 그때는 atlas 밖 텍스처나 다음 프레임 비움이 받는다(6.7절). 창이 가려져 있으면 줄을 만들지 않는다.

### 17.10 검사 결과를 칸에 보이기

`ValidateFont`와 `ValidateFontFace`를 문서가 바뀔 때마다 다시 부른다. 결과는 칸마다 하나의 표시(경고 아이콘과 붉은 테두리, 툴팁에 까닭)다. 잘못은 붉은색, 알림(`SubFaceCountUnknown`·`PageContentChanged`)은 노란색이다.

| 잘못(`FontIssue::Kind`) | 보이는 칸 |
|---|---|
| `EmptyDefaultTypeface`·`EmptySubTypeface` | 그 typeface의 머리글. 목록에 null 객체가 있어도 `EmptySubTypeface`이므로 그 자리에 삭제 단추만 있는 줄을 보인다 |
| `RepeatedEntryName`·`UnreadableFace`·`SubFaceOutOfRange`·`SubFaceCountUnknown` | 그 entry 칸 |
| `ScalingNotPositive` | 그 typeface의 배율 칸. Prebaked의 `scalingFactor`면 Details의 그 행 |
| `InvalidCharacterRange` | 그 구간 칸 |
| `EmptyCulture`·`RepeatedCulture` | Cultures 칸 |
| `DefaultSizeOutOfRange` | Details의 그 행 |
| `UnreadablePage`·`PageInfoMismatch`·`PageSizeChanged`·`PageContentChanged` | Texture Pages의 그 페이지 |
| `CharacterOutsidePage`·`NegativeCharacterBox`·`CharacterMetricNotFinite` | 그 문자가 있는 페이지. `item`은 문자의 색인이라 `characters[item].pageIndex`로 찾는다 |
| `CharacterPageOutOfRange`·`InvalidCodePointMapping`·`MetricNotFinite`·`InvalidDistanceFieldRadius`, 그 밖에 페이지를 모르는 것 | Texture Pages 맨 위 한 줄 |

종류가 늘면 표에서 빠지지 않게 `switch`에 `default`를 두지 않는다.

문구는 `Loc`이다. `DescribeFontIssue`의 영어 문장은 로그용이고, 화면 문구는 `EditorFont`가 종류마다 둔다. 같은 종류가 수천 개일 수 있으므로(문자 표) 페이지마다 종류별로 묶어 수를 보인다.

face가 entry 안에서는 멀쩡해도 face 자신이 잘못일 수 있다(`ValidateFontFace`). 그때 entry 칸에 "This font face has errors. Open it to fix them."을 보인다.

### 17.11 FontFace 창

- 배치는 위 85% Details, 아래 15% Preview다. 툴바는 Save·Browse 다음에 Reimport, Export다. Asset 메뉴에는 둘과 함께 Reimport With New File이 있다. 셋 다 창의 명령이라 단축키를 붙일 수 있다.
- Details의 맨 위에 원본 파일 줄: 파일 이름, 툴팁은 전체 경로, 파일 고르기, 내보내기. 파일 고르기는 임포트 기록이 있으면 새 파일로 재임포트(`AssetWindowReimport`의 `NewFile`)다. 기록이 없는 FontFace(복제해서 기록이 끊긴 것 등)는 처음 넣기다([AssetSystem 7.32절](../AssetSystem/07.32-FirstImport.ko.md)): `FontFaceImporter`에 `fillsExistingAsset`을 준다. 지금 `AssetWindowReimport`는 자기 기록이 있어야 시작하므로, 채울 임포터가 있으면 새 파일로 시작하게 넓힌다. 재임포트는 `sourceData`와 하위 face 수만 바꾼다(14.4절).
- 내보내기는 원본 byte를 그대로 쓴다. 확장자는 원본 파일의 것이고, 모르면 내용으로 정한다(ttf·otf·ttc·otc). UE는 늘 `.ttf`다.
- 하위 face 목록: "Faces" 묶음 아래 face마다 한 행이고, 값은 family·style·글리프 수다. 읽기 전용이다. 수를 보이는 `subFaceCount` 행은 숨긴다. 원본 줄과 이 묶음은 글꼴 파일이나 임포트 기록이 달라졌을 때만 다시 짓는다. 편집마다 다시 지으면 끌던 슬라이더가 끊긴다. 비트맵 전용 글꼴이면 거리장을 켤 수 없다고 알린다(5.1절).
- 거리장: "Distance Field" 범주에서 켬·끔이 먼저이고, 해상도는 "Single-Channel Distance Field Resolution (px/em)"·"Multi-Channel Distance Field Resolution (px/em)" 묶음 둘이다(UE와 같다). 꺼져 있으면 두 묶음과 재정의 표를 숨긴다. `FontDistanceFieldSettings.h`의 `EnableIf`를 `ShowIf`로 바꾼다.
- Preview는 17.8절이다.

### 17.12 함께 바뀌는 다른 모듈

| 모듈 | 바뀌는 것 | 맡은 세션 |
|---|---|---|
| `EditorBackend` | [63장](../RocksStrata/63-AssetSubobjects.ko.md), `ReimportOpen`의 전환 인자(17.6절), undo된 첫 임포트의 새 패키지를 저장 목록에서 빼기 | UI(63장은 Strata가 맡김, 2026-12-31) |
| `AssetDatabase` | 임포터를 지정한 첫 임포트, 임포트가 스스로 연 패키지를 undo 기록을 지우지 않고 닫기(17.5절), 끊긴 참조의 자리(63.3절) | UI |
| `Core` | `Core/Text/UnicodeBlocks.h` | UI |
| `TextLayout` | 고정 래스터(17.9절 3) | UI |
| `Font` | `MakeFontFaceDesc`, 거리장 묶음의 `ShowIf` | UI |
| `FontTools` | `FontFaceImporter`의 `fillsExistingAsset`, `PrebakedFontImporter`가 On Demand를 거부 | UI |
| `EditorFramework` | `AssetEditorPreviewArgs::text`, 창 내용 다시 만들기, 딸린 패키지의 저장, 닫을 때 끌기 취소, `AssetWindowReimport`의 첫 임포트와 옵션, 종류 두 줄 옮기기 | UI. Strata에 알림 |
| `RocksStrata`·`FoundationTests` | 모듈 목록 | UI |

**유니코드 블록 표**는 `Core/Text/UnicodeBlocks.h`다([CoreDataFoundations](../CoreDataFoundations.ko.md) 1.7절). 유니코드 18.0.0의 `Blocks.txt`에서 만들었다. 코드 점 차례이고, 이름순은 콤보가 정렬한다.

### 17.13 단계

| 단계 | 내용 | 끝난 것으로 보는 조건 |
|---|---|---|
| UT4f1 | 글꼴 쪽 준비: 블록 표, 고정 래스터, `MakeFontFaceDesc`, `preview.text` | 17.14절 1–3 |
| UT4f2 | `EditorFont` 모듈, 종류 옮기기, FontFace 창, FontFace의 첫 임포트 | 17.14절 4·5, 스냅샷 |
| UT4f3 | 63장 AS1a | 63.5절 시험 |
| UT4f4 | 셸과 에셋 쪽 준비: 창 내용 다시 만들기, 딸린 패키지, 끌기 취소, 임포트·복제·만들기 뒤에도 남는 undo 기록, `ReimportOpen`의 전환 인자, 재임포트 옵션 | 17.14절 6 |
| UT4f5 | Font 창(On Demand), 조합 글꼴 패널, Preview, 검사 표시 | 17.14절 7·8, 스냅샷 |
| UT4f6 | Prebaked: Texture Pages, 페이지 파일, 종류 바꾸기, Bake Settings, Prebaked Preview | 17.14절 9, 스냅샷 |
| UT4f7 | 썸네일, self-test 검사, 문서 | 17.14절 10 |

단계마다 커밋하고, 빌드와 시험은 묶음으로 한다.

### 17.14 시험

1. **블록 표**: 겹치지 않고 차례가 맞다, 수가 `Blocks.txt`와 같다, 두 끝이 모두 같은 구간만 찾는다.
2. **고정 래스터**: 정책이 Bitmap·끔이어도 고정한 방식과 ppem이 나온다. 설정이 꺼진 face도 같다. ppem 7·257은 잘못이다. 고정 값이 다르면 다른 face다. ppem이 같은 근사와 SDF도 다르다.
3. **`MakeFontFaceDesc`**: 모든 설정이 기술에 나온다. 줄 재정의는 `useLineOverrides`와 face의 스위치가 모두 참일 때만 나오고, 아니면 값도 비어 있다.
4. **FontFace 처음 넣기**: 기록 없는 FontFace에 넣기와 undo, Font에는 듣지 않음.
5. **FontFace 창**: 행 열 개의 방식과 ppem, 거리장 끔이면 한 줄, 프로젝트가 끔이면 안내 글, 근사는 처음에 꺼짐, 설정을 고치면 줄이 따라 바뀜, 내보낸 파일이 원본과 byte까지 같음, 읽기 전용.
6. **셸과 에셋**
   - 창 내용 다시 만들기: 배치가 variant마다 남음, 문서와 undo 기록이 그대로임, 처리기 안에서 청해도 안전함, 공장이 실패하면 창이 닫힘.
   - 딸린 패키지: Save가 함께 저장, 제목의 `*`, 딸린 것의 실패가 글꼴 저장을 멈춤, 끝내기 물음의 줄, 놓은 내용의 목록을 부르지 않음.
   - 끌기 도중 창을 닫으면 앞 값으로 돌아가고 열린 끌기가 없음.
   - 임포트·복제·만들기 뒤에도 다른 창의 undo 기록 수가 그대로임. 임포트가 열린 에셋을 고쳤으면 기록이 비워짐.
   - 전환 인자: 첫 임포트, 같은 임포터의 기록, 다른 임포터의 기록 거부, 앞뒤 편집의 실패가 모두 취소, undo 하나.
   - 첫 임포트를 undo한 뒤 "모두 저장"이 페이지 파일을 만들지 않고, redo한 뒤에는 만듦.
7. **조합 패널**: 17.5절의 편집마다 값, undo·redo, 거래 제목, 한 번에 undo 하나. 이름 거절 셋. "Sub-Font Family #1"을 그대로 확정하면 빈 이름. 칸의 수가 그대로인 편집 뒤 키 초점과 스크롤이 남음. 이름을 고치는 동안 undo로 목록이 바뀌면 버림. 구간의 글자 칸에 U+1F600, 결합 문자 둘이 든 글, 빈 글, `0x110000`. Cultures의 빈 항목과 중복. 보조 typeface를 지우고 저장한 파일에 그 객체가 없음. 다른 창이 고친 것이 패널에 나옴.
8. **Preview**: entry 하나에 없는 글자가 다른 face로 넘어가지 않음, 읽지 못하는 face의 줄이 까닭을 보임, 편집이 저장 없이 보임, 이름만 고친 편집은 `Revision`을 올리지 않음, 창을 열 번 여닫아도 소스가 하나, FontFace 문서의 편집이 Font 창에 보임.
9. **페이지와 종류**: 내보내고 그대로 읽으면 화소가 같음(마스크와 거리장, 알파 0인 화소의 RGB), 크기가 다른 파일과 알파 없는 파일 거절, 여럿 가운데 하나가 잘못이면 아무것도 안 바뀜, undo, `PageContentChanged` 표시, 종류 바꾸기 양쪽과 취소·undo·redo(보조 typeface가 둘인 글꼴로), 종류를 되돌린 글꼴의 브라우저 Reimport 거부, 다시 Prebaked로 바꾸면 같은 페이지 에셋을 씀.
10. **화면**: Strata self-test에서 두 창을 열고 글자가 그려졌는지 본다. 여는 에셋은 엔진 글꼴 Roboto와 그 Regular face의 사본이다(`AssetEditorDesc::makeSample` — 셸의 `ShellSelfTestEditorSamples` 순서: 열기 → 창 검사 → Save → 패키지를 닫고 다시 열기). 창 검사는 self-test 프로젝트에서만 편집도 한다. Font 창은 entry를 하나 더해 미리보기의 줄이 느는지 보고, FontFace 창은 거리장을 켜서 미리보기가 줄 고르기나 프로젝트 설정 안내를 보이는지 본다. 스냅샷을 직접 확인한다: On Demand(보조 typeface 둘, 잘못 하나), Prebaked(마스크와 거리장), Bake Settings, FontFace(거리장 켬), 좁은 폭, 읽기 전용. 창을 여는 시험은 숨은 데스크톱에서 돌린다.

### 17.15 UE와 다른 점

- 미리보기는 저장 전 편집을 바로 보인다(UE도 같다). 다른 창에서 고친 FontFace도 따라온다(UE는 face 변경 통지로 같다).
- 검사 결과를 칸에 보인다. UE는 보이지 않는다.
- 구간의 글자 칸이 U+FFFF 위를 받는다. Cultures 편집이 실행 취소된다.
- 페이지 파일은 PNG다. TGA도 읽는다. Update All은 모두 검사한 뒤 한 번에 고친다(UE는 되는 것만 고친다).
- 종류를 바꾼 것을 실행 취소할 수 있다. 굽기 설정을 창에서 고쳐 다시 굽는다.
- Font 창의 Save가 페이지도 저장한다.
- "Upgrade Data"(옛 형식의 글꼴 옮기기)는 옛 형식이 없어 두지 않는다.
- Prebaked로 바꿀 때 시스템 글꼴 이름이 아니라 글꼴 파일을 고른다(FD11).
- 배경색과 글자색을 사용자 설정으로 기억한다.
- 원본 파일의 확장자를 지켜 내보낸다. 하위 face를 골라 미리 본다.

### 17.16 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-31 | 첫 판 |
| 2 | 2026-12-31 | 세 검증 반영: 종류 바꾸기가 앞의 자료를 버리고 전환 임포트로 바뀜, Bake Settings, 창 내용 다시 만들기, 페이지를 직접 올려 그림, 글꼴 소스는 모듈에 하나, 딸린 페이지 저장, 임포트가 undo 기록을 지우는 결함, 검사 표의 빠진 종류, UE 배치와 이름 |
| 3 | 2026-12-31 | UT4f2 구현 반영: Asset 메뉴의 명령 셋, 하위 face 목록은 묶음 행, 원본 줄과 목록을 다시 짓는 때, 단계마다 올리는 것 |
| 4 | 2026-12-31 | UT4f5 구현 반영: entry 이름은 셸 글꼴, 칸을 맞추는 방식, metric 자리, 색 고르기 |
| 5 | 2026-12-31 | UT4f5 리뷰 반영: 닫힌 블록 콤보의 키, 지운 보조 typeface의 편집, 가져온 face를 넣지 못한 까닭 |
| 6 | 2027-01-01 | UT4f6 구현 반영: Font Type 행과 되돌리기, Bake Settings의 대리 문서와 옵션 읽기·검사의 공개 함수, 페이지 텍스처와 줄의 재사용, 가로 스크롤, Page Details 문서의 수명, 파일이 모자란 Update All, `EditorQuestion`의 자리 |
| 7 | 2027-01-01 | 썸네일의 세부(17.8절): 워커가 읽고 그림, 바탕과 정렬, 거리장 페이지, 건너뛰는 줄, 이름과 키 |
| 8 | 2027-01-01 | self-test가 두 창을 엔진 글꼴의 사본으로 열고 고쳐 저장한 뒤 다시 연다(17.14절 10) |
