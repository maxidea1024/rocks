## 15. FT7 상세 설계 — 게임의 기본 글꼴

지금 게임(Sandbox)은 Windows·macOS의 Debug·Development에서만 글자를 그린다. 글꼴과 ICU 자료를 Developer 모듈 `ToolFontSet`이 저장소의 `ThirdParty` 폴더에서 읽는데, 출시 빌드는 Developer 모듈을 링크하지 않기 때문이다. 그래서 Release와 모바일의 HUD·자막에는 글자가 없다. FT7은 이 자료를 엔진 에셋으로 만들어 쿠킹 결과에 넣고, 모든 클라이언트 빌드가 그것으로 글자를 그리게 한다.

### 15.1 범위

| 단계 | 내용 |
|---|---|
| FT7a | ICU 자료 에셋 타입과 쿠킹, `/Engine/Fonts` 에셋과 그것을 만드는 명령, 필수 에셋 등록 |
| FT7b | ICU 자료의 소유, 엔진 글꼴 설정, 게임 글꼴 서비스 모듈 `GameFonts` |
| FT7c | Sandbox와 Tryout이 서비스와 설정을 씀, `SANDBOX_TOOL_FONTS` 삭제 |
| FT7d | 제품의 서드파티 고지 파일 |

FT7에서 하지 않는 것과 까닭:

| 항목 | 까닭 |
|---|---|
| Android의 글자 | 엔진이 쿠킹 결과를 APK 안에서 읽지 못한다(`EngineAssets`가 `PhysicalFileSystem`만 쓰고, 패키저가 쿠킹 결과를 넣지 않는다). 모든 에셋에 걸린 일이라 Android 문서의 APK 읽기가 먼저다. 그 뒤에는 글꼴 쪽에서 할 일이 없다 |
| 에셋 없이 쓰는 내장 글꼴(7.5절) | 내장 자원 묶음(전체 계획 9.6절)이 아직 없다 |
| Canvas, `TextRenderComponent`, 머티리얼 글꼴 노드 | 각각 FP5, CM5, 머티리얼 단계가 먼저다 |
| 글꼴 편집기 | UT4 |
| UiDemo·Strata 셸의 글꼴 | `ToolFontSet`을 그대로 쓴다. 쿠킹 결과 없이 떠야 하고, UE도 에디터와 게임의 글꼴 구성이 다르다 |

### 15.2 UE 5.8 대조

| UE | Rocks |
|---|---|
| UMG 위젯의 기본 글꼴 `[SlateStyle] DefaultFontName=/Engine/EngineFonts/Roboto`(`BaseEngine.ini` 98행, `Widget.cpp` 1760행) | `EngineFontSettings::defaultFont`. 비면 `/Engine/Fonts/Roboto` |
| Slate의 기본 조합(`LegacySlateFontInfoCache.cpp` 110–149행, typeface 12개) | `/Engine/Fonts/Roboto`가 이 구성을 담는다 |
| `UEngine`의 Tiny·Small·Medium·Large·Subtitle·Monospace와 `AdditionalFonts`. 지정하지 않으면 Slate 기본 조합의 Light 8, Regular 10, Mono 10(`UnrealEngine.cpp` 3727–3796행) | 같은 칸과 같은 기본값. 기본 조합은 `defaultFont`다 |
| ICU 자료를 배포 폴더로 복사(`CopyBuildToStagingDirectory` 1871행) | ICU 자료 에셋 |
| 한국어·일본어·중국어 보조 typeface는 에디터 전용이고, 게임의 한글은 `DroidSansFallback`이 받음 | 같다. 음절 11,172자가 모두 있다 |
| 전용 서버는 글꼴을 만들지 않음(`UnrealEngine.cpp` 3724행) | `GameFonts`가 ClientOnly이고 서버 쿠킹은 글꼴·ICU byte를 비운다 |

UE에는 기본 글꼴이 둘(UMG의 Roboto 에셋과 Slate 조합)이지만 Rocks는 하나로 합친다. UE의 둘은 역사적으로 나뉜 것이고, 합치면 `defaultFont` 하나로 게임의 모든 글자가 바뀐다.

### 15.3 FT7a — 에셋

**ICU 자료** `TextLibraryData : Asset`(Font 모듈). 칸은 `BulkDataRef data` 하나이고 `icudt79l.dat`의 byte 그대로다.

- 처리기 `TextLibraryDataCook`(FontTools)이 화면 없는 프로파일에서 `data`를 비운다. 그 밖에는 패키지 안에 둔다. 시작할 때 통째로 읽으므로 sidecar로 나누지 않는다.
- 처리기는 자료의 판을 보지 않는다. 실행이 등록하기 전에 확인한다(15.4절).
- 실행 파일에 담는 방식은 쓰지 않는다. 수명이 단순해지지만 컴파일러와 빌드 캐시마다 확인할 것이 많고, Mac·Android는 지금 확인할 수 없다. 낱개 파일로 배포하는 방식(8.3절의 처음 계획)도 쓰지 않는다. 플랫폼마다 배치를 따로 만들어야 하고 콘텐츠 서명 밖에 놓인다.

**글꼴.** 모두 고정 id이고, face는 모두 LazyLoad다(UE Slate 기본 조합과 같다).

| 경로 | 타입 | 내용 |
|---|---|---|
| `/Engine/Fonts/Faces/Roboto_*` 11개 | FontFace | Roboto 파일 10개와 `Roboto_VeryLight`(Light와 같은 파일, Auto hinting) |
| `/Engine/Fonts/Faces/DroidSansMono` | FontFace | Mono |
| `/Engine/Fonts/Faces/DroidSansFallback` | FontFace | 한자·가나·한글·박스 그리기 |
| `/Engine/Fonts/Faces/NotoNaskhArabic` | FontFace | 아랍 문자 |
| `/Engine/Fonts/Roboto` | Font | 기본 typeface 12개, 대체, 명시 대체, 아랍 보조 |
| `/Engine/Fonts/RobotoDistanceField` | Font | 월드 글자의 기본 글꼴(18.8절). 이 명령이 아니라 글꼴 임포트로 만들었다 |
| `/Engine/Fonts/TextLibraryData` | TextLibraryData | ICU 자료 |

- 이름·순서·hinting·문자 구간은 명령이 `ToolFontSet::Layout()`에서 읽고 한글 보조와 이모지를 뺀다. 같은 테이블을 두 번 적지 않는다. 이모지는 시험용 한 글자짜리 파일이다.
- `DroidSansFallback`(3.9MB)은 Stream으로 두지 않는다. 한글이 많은 첫 화면에서 프레임 안 읽기가 이어지고, `ui.font.async_lazy_load`도 Stream에는 듣지 않는다.
- 쿠킹 결과는 약 13.1MB(글꼴 9.6MB, ICU 3.5MB) 늘고, 저장소도 그만큼 는다.
- 명령 `engine-font-content`가 `SampleContentWriter`로 쓴다. 지금 이 도구는 프로젝트 세션만 연다. `SampleContentCommand`에 `AssetSessionScope` 칸을 더해 엔진 전용 세션으로 연다.
- `EngineContent.json5` 끝에 `Roboto`와 `TextLibraryData`를 더한다(첫 항목을 고정한 시험이 있다). face는 Hard 참조로 따라온다. 필수 목록이 바뀌므로 쿠킹 루트마다 전체 재쿠킹이 필요하다.

### 15.4 FT7b — ICU 자료의 소유

지금 `InitializeTextLibraries`는 넘겨받은 주소를 ICU에 그대로 주고, 다시 부르면 내용이 아니라 주소로 같은 자료인지 본다. 에셋에서 읽은 자료는 부를 때마다 주소가 달라 두 번째 서비스가 실패하고, 부르는 쪽이 프로세스 끝까지 버퍼를 지켜야 한다. 이렇게 바꾼다.

- 처음 부를 때 자료를 LibraryHeap(ICU의 할당과 같은 곳)에 16 byte 정렬로 복사해 프로세스 끝까지 둔다. 부르는 쪽의 자료는 부르는 동안만 있으면 된다.
- 다시 부르면 내용을 비교한다. 같으면 성공, 다르면 `InvalidArgument`다.
- 자료의 판이 링크한 ICU와 맞지 않으면 ICU가 항목을 찾지 못한다. 등록하기 전에 자료의 목록에 적힌 패키지 이름(`icudt79l/`)을 ICU 헤더의 `U_ICUDATA_NAME`과 견주고, 다르거나 목록을 읽을 수 없으면 `InvalidArgument`다. 등록한 뒤에 규칙을 열어 보는 방식은 쓰지 않는다. 틀린 자료가 ICU의 전역 목록에 남고, 이미 등록한 프로세스에서는 시험할 수 없다.
- `ToolFontSet`은 초기화 뒤 자료를 들고 있을 까닭이 없어진다. 관련 수명 주석을 고친다.

### 15.5 FT7b — 설정

`EngineFontSettings`(UiWorld 모듈, Game branch의 `EngineFonts` 절). 글꼴은 `InputIconSettings`처럼 패키지 경로 문자열이다. 서버도 같은 설정 파일을 읽으므로 ClientOnly 모듈에 두지 않는다.

- `defaultFont`: 비면 `/Engine/Fonts/Roboto`.
- `tiny`, `small`, `medium`, `large`, `subtitle`, `monospace`: `{ font, typeface, size }`. `font`가 비면 기본 글꼴이다.
- `additional`: 같은 항목의 목록.
- `EngineFontStyle(settings, EngineFontKind, assets)`가 `FontStyle`을, `AdditionalFontStyle(settings, index, assets)`가 추가 목록의 것을 준다. 경로는 `assets`(`AssetManager`)의 목록에서 id로 바꾸고, 없는 경로는 경고를 남기고 기본 글꼴이 된다. `DefaultGameFont(settings, assets)`는 `defaultFont`의 id다. 첫 사용처는 디버그 문자열이다(UE `DrawDebugString`도 Small을 쓴다). `DebugTextLayer`가 크기만 넘기던 자리를 `FontStyle`로 바꾸고, 크기 규칙은 지금 그대로 둔다. 설정에 적은 디버그 글꼴의 `size`는 디버그 문자열에는 쓰이지 않는다. 나머지는 Canvas가 쓴다.
- 바꾼 값은 다음 실행부터 쓴다. 프로젝트가 고른 글꼴은 `alwaysCook`에 넣는다(입력 아이콘과 같다).

### 15.6 FT7b — 게임 글꼴 서비스

새 ClientOnly 모듈 `GameFonts`의 `ui::GameFontService`가 `SandboxFonts`를 대신한다. `Shaper`·`IsLoading`·`BeginFrame`·`Upload`는 그대로다. UI 렌더러를 호스트가 쥐므로 이것도 엔진 Subsystem이 아니라 호스트가 쥔다. 출시 게임이 링크하는 모듈이라 Commandlet도 링크한다(정책 `cooker-module-set`).

`Load(renderer, assets, use)`의 순서. `use`(`GameFontAssets`)는 기본 글꼴, 엔진 글꼴, ICU 자료의 id이고, 비우면 엔진의 고정 id다. 호스트는 `DefaultGameFont`로 기본 글꼴만 채운다. 설정을 직접 받지 않아 시험이 자기 에셋으로 서비스를 만들 수 있다.

1. `TextLibraryData`를 `LoadBlocking`으로 읽어 `InitializeTextLibraries`에 주고 놓는다.
2. `UiAssetFonts`를 만들고 `/Engine/Fonts/Roboto`를 미리 읽어 `Acquire`한다. 셰이핑을 바꾸는 글자 설정과 글꼴 언어를 먼저 맞추고, 그 `ResolvedFontSpec`으로 `FontText::Initialize`를 부른다. 그래야 첫 `BeginFrame`보다 먼저 만든 글자를 다시 셰이핑하지 않는다. `FontAssetProvider`는 AssetManager 하나에 하나이므로 따로 만들지 않는다.
3. 기본 typeface의 Regular를 연다(`FontText`에 typeface 하나를 여는 함수를 더한다). 손상된 쿠킹을 시작할 때 알리기 위해서다. 나머지 face는 처음 쓸 때 연다.
4. `defaultFont`가 엔진 글꼴이 아니면 그것도 미리 읽어 `Acquire`하고, 셰이퍼의 기본 글꼴로 정한다.

**기본 글꼴은 위젯이 고른 글꼴과 같은 길로 푼다.** `FontText`의 바탕 조합은 늘 엔진 글꼴이고 한 번만 정한다. `FontTextShaper`가 기본 글꼴 키를 받아, `FontStyle::font`가 빈 글자에 그 키를 쓴다. 바탕 조합을 프로젝트 글꼴로 만들면 `Initialize`를 다시 부를 수 없어 언어별 판과 다시 저장한 에셋을 반영하지 못한다. 이 길은 `UiAssetFonts`가 이미 처리한다.

- 프로젝트 글꼴을 읽지 못하면 `UiAssetFonts`가 경고를 남기고 엔진 글꼴로 그린다. 위젯이 고른 글꼴과 같은 규칙이다. `runtimeSource`가 `DefaultStyle`인 글꼴도 엔진 글꼴이 된다.
- 엔진 글꼴이나 ICU 자료가 없으면 `Load`가 실패한다. 로그는 없는 경로와 다시 쿠킹하라는 안내를 적는다.
- 부수는 순서는 셰이퍼, `FontText`, `UiAssetFonts`, AssetManager다. 부순 뒤 다시 만들 수 있다.

**잠깐 읽지 못한 기본 글꼴.** 지금 `FontText`는 새 글자가 다시 해 볼 만한 오류(메모리 부족, 읽기 취소)로 비었을 때 글꼴 에셋을 요청한 글자만 다시 셰이핑한다. 바탕 글꼴이 메모리에 있던 때의 조건이다. 바탕 글꼴도 파일에서 읽게 되므로 보이는 글자가 없는 레이블은 모두 다시 한다.

### 15.7 FT7c — Sandbox와 Tryout

- `SandboxFonts`, `SANDBOX_TOOL_FONTS`, `IsSupported()`를 지운다. 빌드로 가르던 자리는 실행 중에 셰이퍼가 있는지로 가른다. 월드 패널은 글꼴을 읽기 전에 만들어진다. 그래서 글자는 셰이퍼가 온 뒤 화면을 처음 만들 때 더하고, 셰이퍼가 없으면 뺀다.
- HUD 동작 표시줄의 기대값은 "3 entries"로 합치고, 인벤토리·대화 검사의 건너뛰는 분기를 없앤다.
- **쿠킹 결과 없이 띄운 실행에는 글자가 없다.** 지금은 도구 글꼴 덕분에 디버그 문자열이 보인다. 개발 빌드만 다른 글꼴 길을 타면 출시 빌드의 결함이 가려지므로 도구 글꼴로 대신하지 않는다. 쿠킹 명령을 적은 경고를 한 번 남긴다.
- 한글이 나눔고딕에서 `DroidSansFallback`으로 바뀐다. HUD 스냅샷을 눈으로 확인한다.
- Strata의 Tryout은 셸의 셰이퍼를 게임에 준다. 그래서 게임 글자가 도구 글꼴로 보이고 `defaultFont`도 무시된다. Tryout에는 `defaultFont`(비면 `/Engine/Fonts/Roboto`)를 기본 글꼴 키로 가진 셰이퍼를 따로 만들어 준다. 출시 게임과 글자 폭이 같아진다. 설정은 셸이 아니라 게임의 것을 읽어야 하므로, `TryoutGameUi`가 게임 엔진에 붙을 때 `ShellSceneConnection::MakeGameTextShaper`로 만든다. 디버그 글자의 글꼴도 이때 정한다. 셸은 에셋을 기다리지 않고 읽으므로, 세션이 도는 동안 기본 글꼴을 쥐어 첫 글자를 쓰기 전에 읽기 시작한다. 그래도 세션 첫머리의 글자는 글꼴이 준비될 때까지 비어 있을 수 있다. 에셋을 읽는 연결이 서지 못했으면 지금처럼 셸의 셰이퍼를 쓴다.
- 창 없이 도는 셸 명령은 화면 글자를 그리지 않는다. 장면 연결(`ShellSceneConnection`)에 글꼴로 null을 주고, 그러면 게임 글꼴 에셋을 읽지 않는다.

### 15.8 FT7d — 제품의 고지 파일

FT7d 전에는 `binaryNoticeRequired`를 읽기만 하고 쓰는 곳이 없었고, 라이선스 원문은 설치 SDK에만 복사됐다. 글꼴(OFL·Apache)과 ICU(Unicode)를 제품에 넣으면 원문을 함께 주어야 하고, 이미 링크하는 다른 라이브러리도 같다.

- 타깃 종류가 Game·Client·Server인 빌드가 성공하면 실행 파일 옆(`bin/`)에 `ThirdPartyNotices.txt`를 만든다. 링크한 서드파티 모듈 가운데 `binaryNoticeRequired`인 것의 이름, 버전, 라이선스 원문을 고지 파일에 적는 이름의 순서로 담는다. 원문은 byte 그대로 넣고, 한 라이브러리 안에서 내용이 같은 원문은 한 번만 넣는다. 고지할 것이 없으면 앞 빌드가 남긴 파일을 지운다.
- iOS 패키저는 앱 번들의 루트에(서명하기 전에), Android 패키저는 APK의 `assets/`에 같은 파일을 넣는다.
- **감사 문구.** FreeType(FTL)과 libjpeg-turbo(IJG)는 원문 말고도 제품 문서에 정해진 문장을 적으라고 한다. manifest의 라이선스 항목에 선택 필드 `credit`을 더하고, 원문 앞에 그 문장을 적는다. `binaryNoticeRequired`가 거짓인 항목에 `credit`이 있으면 manifest 오류다.
- **설치 SDK로 만든 게임.** SDK에는 라이선스 원문만 있어 무엇을 고지해야 하는지 알 수 없다. SDK 내보내기가 `Licenses/<Lib>/`에 그 라이브러리의 `ThirdParty.json`도 싣고, 게임 빌드가 그것을 읽어 같은 파일을 만든다. 이전 SDK에는 이 파일이 없으므로 SDK manifest 버전을 올린다.
- 고지 파일은 소스로 빌드해 링크한 코드와 배포하는 데이터만 다룬다. 미리 빌드한 바이너리(manifest의 `kind`가 `binary`)는 링크하는 라이브러리(NGX의 `nvsdk_ngx_*.lib`)든 실행 파일 옆에 복사하는 재배포 파일(`nvngx_dlss.dll` 등)이든 원문이 저장소에 없고 배포 조건도 저마다 달라 담지 않는다. 이런 파일이 있는 제품을 내보낼 때는 사람이 그 조건을 확인한다.
- 데이터 라이브러리는 `embeddedIn`으로 고른다. 배포하는 글꼴 넷(Roboto, DroidSansMono, DroidSansFallback, NotoNaskhArabic)과 `IcuData`에 `["GameFonts"]`를 적는다.
- Roboto와 NotoNaskhArabic의 `binaryNoticeRequired`를 참으로 바꾼다. 배포하는 글꼴 넷의 "Not shipped in any product" 문구와 `IcuData`의 옛 배치 계획 문구, 8.3–8.5절을 고친다. 폴더 이름 `TestFont*`는 바꾸지 않는다. 시험도 계속 쓴다.
- FT7d가 끝나기 전에는 새 글꼴이 든 제품을 밖에 내보내지 않는다.

### 15.9 시험

| 시험 | 확인 |
|---|---|
| 엔진 글꼴 에셋 | 커밋된 `.rasset`의 byte 해시가 `ThirdParty` 원본과 같음. 조합이 한글·이모지를 뺀 `ToolFontSet::Layout()`과 같음(UiToolkit 49장이 미룬 게임 글꼴의 파일 구성 대조) |
| 필수 에셋 | `EngineContent.json5`의 두 항목과 코드 상수가 같음 |
| ICU 자료 쿠킹 | 화면 있는 프로파일은 byte가 같음, 화면 없는 시험용 프로파일은 비어 있음, 손상된 bulk는 `CorruptData` |
| ICU 자료의 소유 | 원본 버퍼를 덮어쓴 뒤에도 태국어 줄바꿈이 됨, 내용이 같은 다른 버퍼는 성공, 다른 내용은 거부, 판이 다른 자료는 실패 |
| 설정 | 여섯 종류의 기본값, 빈 `font`, 추가 목록의 범위 밖 |
| 서비스 | 쿠킹한 에셋으로 라틴·한글·아랍 글자를 셰이핑함, 엔진 글꼴·ICU 자료 없음은 실패, 부순 뒤 다시 만들기 |
| 프로젝트 기본 글꼴 | 빈 `font`에만 쓰임, 언어 전환·재저장을 따라감, 읽기 실패는 엔진 글꼴이 되고, 읽지 못한 까닭과 엔진 글꼴로 그린다는 것을 글꼴마다 한 번씩 경고 |
| 다시 하기 | 바탕 글꼴의 첫 읽기가 취소된 레이블이 다음 프레임에 글자를 가짐 |
| Sandbox | `--hud` self-test를 Debug와 Release에서. 전용 서버가 `GameFonts`를 링크하지 않음 |
| 고지 파일 | 필요한 라이브러리가 모두 있고 없는 것은 빠짐, 원문이 byte 그대로임, 감사 문구가 원문 앞에 있음, 다시 만들어도 같음, 고지할 것이 없으면 옛 파일이 없어짐, SDK에 실은 자료로 만든 것이 저장소에서 만든 것과 같음, 제품이 아닌 타깃에는 만들지 않음, APK에 들어 있음. iOS 번들은 Windows에서 만들 수 없어 Mac 빌드 때 확인한다 |
