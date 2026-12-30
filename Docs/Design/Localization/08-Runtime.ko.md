## 8. 실행 중 언어

### 8.1 모듈

| 모듈 | 층 | 내용 |
|---|---|---|
| `Localization` | Core Runtime(지금 있음) | `Text`·`TextLiteral`·`Loc`·`Invariant`, intern 표, 문구 allocator, catalog snapshot·store, 해석, 서식 문법 파서, CLDR 생성 표(`CultureRules`·태그 정규화·부모 사슬), `josa`, pseudo 변환 |
| `TextCatalog` | Engine Runtime(새) | 언어 고르기, catalog 파일(이진·개발 중 JSON5) 읽기와 감시, `TextService`, 변경 알림, 언어별 에셋 판 경로 해석 연결 |
| `LocalizationTools` | Developer(새) | text-sync·check·export·import·accept·status·fix-ids, C++ 소스 lexer, PO·XLIFF·CSV, 이진 catalog 쓰기. `RocksCommandlet`이 명령을 등록한다 |

Localization은 Core만 의존한다(지금과 같다). 파일·설정·명령줄은 TextCatalog가 다룬다. ICU에 의존하지 않는다(5.5절). TextCatalog는 Localization이 공개하는 `TextAllocator()`(문구 allocator — 시험 override를 따른다)를 쓰므로 공개 API에 allocator 인자가 없다(LD15).

### 8.2 언어 고르기와 사슬

1. 명령줄 `--culture=<태그>`(엔진 호스트 인자 꼴 — `--set=`·`--graphics=`와 같다. [명령줄 파서](../AppInfoCommandLine/README.ko.md)가 들어오면 그 선언으로 옮긴다)
2. 사용자 설정 `internationalization.culture`(실행 중 바꿀 수 있는 CVar, `UserSetting()` — LZ3f2 전에는 부팅 CVar였다. 실행 중 바뀌면 아래 "설정 따르기"로 언어를 바꾼다(UE 에디터 언어 설정도 바로 적용된다). CVar 이름 규칙대로 소문자. [설정 시스템](../ConfigSystem.ko.md)의 사용자 층 → 프로젝트 층 → 엔진 층. 기본은 빈 값 = 없음. TextCatalog 모듈이 `RegisterSettings`로 등록한다). 게임 호스트의 설정이다 — Strata 에디터 UI는 같은 자리에서 에디터 설정 `internationalization.editor_culture`를 읽는다(8.4절 "LZ5e5a 구현 규칙" — UE도 에디터는 에디터 설정 파일만 읽는다)
3. OS의 UI 언어 목록(PlatformBase `platform::GetPreferredUiLanguages` — `Platform/UiLanguages.h`)
4. 원문 언어 `en`

- 순서는 UE와 같다(TLMC 225–300행).
- **명령줄 값은 명시 요청이다.** 그 언어의 catalog가 없거나 태그가 잘못되면 Error를 남기고 시작이 실패한다(개발·QA가 쓰는 자리라 조용히 다른 언어로 뜨면 안 된다 — LR10).
- 설정·OS 값은 플레이어 환경이다. catalog가 없는 언어면 로그를 남기고 다음 순서로 간다(업데이트로 언어가 빠진 경우에도 게임이 뜨게). 설정 값은 누군가 고른 값이라 Warning이고, OS 목록의 언어는 게임이 그 언어를 내지 않은 것이 정상이라 Info다(LZ3d4 — 한국어 OS에서 번역 없는 엔진 호스트를 띄울 때마다 Warning이 나지 않게).
- **고르기 함수**(`ApplyStartupCulture` — `TextCatalog/StartupCulture.h`, LZ3d2): 입력(`StartupCultureRequest`)은 호스트 명령줄 인자 전체(함수 안에서 `FindCultureArgument`로 `--culture=`를 찾는다), 설정 값(`ReadCultureSetting` — 설정 시작을 마친 뒤 게임 스레드에서 읽는다), OS 목록(`ReadOsUiLanguages`)이다. 설정 이름 영역 `internationalization`은 기본 콘솔 영역 표에 없어 TextCatalog 모듈이 `RegisterSettings`에서 더한다(EngineAssets `asset`과 같은 방식). 순서대로 `TextService::SetCulture`를 부르고 처음 성공한 출처(`StartupCultureSource` — CommandLine·Setting·Os·Source)를 돌려주며 Info 로그를 남긴다.
  - 명령줄: 빈 값(`--culture=`)·태그 문법은 InvalidArgument, `SetCulture`의 모든 실패는 Error 로그와 그 오류다(시작 실패). 명령줄이 두 번이면 InvalidArgument다(어느 쪽인지 고르지 않는다).
  - 설정·OS 값: 먼저 태그를 읽고 확장형을 구한다. 문법이 틀리거나 너무 길거나(확장형이 `MaxCultureTagBytes`를 넘음 포함) Warning 뒤 다음이다. CLDR 표에 없는 언어(Unsupported)이거나 `SetCulture`가 NotFound(catalog 폴더 없음)면 다음으로 가며, 설정 값은 Warning, OS 값은 Info다(같은 템플릿 "is not available"). 그 밖의 실패(같은 키 다른 원문 AlreadyExists, 대소문자만 다른 폴더 InvalidArgument, IO 오류, 한도, 할당 실패)는 언어가 아니라 catalog의 문제라 다음 언어에서도 되풀이되므로 Error 로그와 그 오류다(조용히 원문으로 뜨지 않는다).
  - 원문: 앞에서 고르지 못하면 `SetCulture("en")`이다. 그 실패도 그 오류다.
  - OS 목록을 읽지 못하면(아래 오류) Warning 뒤 원문 단계로 간다.
- **OS 언어 목록**(`platform::GetPreferredUiLanguages`): 사용자 선호 순의 UI 언어 태그다(최대 `MaxPreferredUiLanguages` 16개).
  - Windows: `GetUserPreferredUILanguages(MUI_LANGUAGE_NAME)`. macOS·iOS: `CFLocaleCopyPreferredLanguages`. Android: Launch가 시작할 때 JNI로 `LocaleList.getDefault().toLanguageTags()`를 읽어 `platform::RegisterPreferredUiLanguages`로 등록한 값이다(등록 전 NotFound — 경로를 등록하는 `RegisterApplicationDirectories`와 같은 꼴).
  - OS 층이 확장을 뗀다: `.`·`@` 뒤(POSIX 꼴 `ko_KR.UTF-8@euro`), 첫 한 글자 subtag(`-u-`·`-t-`·`-x-`) 앞까지. 뗀 결과가 비거나 `MaxUiLanguageTagBytes`(64 — `MaxCultureTagBytes`와 같다)를 넘으면 그 항목을 빼고 `skipped`로 센다(PlatformBase는 로그를 남기지 못하므로 `ReadOsUiLanguages`가 Warning으로 남긴다). 16개를 넘는 뒤 항목도 `skipped`다.
  - 오류: 등록 전(Android) NotFound, OS 호출 실패 SystemError(Windows `GetLastError`), Windows 목록이 4096 UTF-16 글자를 넘음 Overflow. 빈 목록은 성공이다. `RegisterPreferredUiLanguages`는 Android만 받고(빈 값은 빈 목록으로 등록, null·`MaxUiLanguageListBytes` 4096 초과는 InvalidArgument) 나머지는 Unsupported다.
- **표기 정규화**(`CultureTag::Parse` — `Localization/CultureTag.h`, LZ3b): 입력(`ko_KR`, `zh-hans-cn`, OS 값)을 BCP 47 표기로 바꾼다. `_`는 `-`, 언어는 소문자, 문자 체계는 첫 글자만 대문자, 지역은 대문자, 변이형은 소문자이고 변이형은 글자 순으로 정렬한다(UTS #35 — `ko-KR`, `zh-Hans-CN`). 폴더 이름(7.1절)은 프로젝트가 `CookSettings.cultures`(6.5절 LZ5d2b)에 적은 태그를 같은 방식으로 정규화한 것이다(`ko`, `ko-KR`, `pt-BR`, `zh-Hant`).
  - 받는 문법은 language(2–3 또는 5–8 글자)·script(4 글자)·region(2 글자 또는 3 숫자)·variant(5–8 영숫자 또는 숫자로 시작하는 4자)다. CLDR 별칭 표에 있는 문법 밖 꼴(아래)도 받는다. 그 밖의 extlang(`ar-arz`)·확장(`-u-…`)·사용 범위(`-x-…`)·같은 변이형 두 번은 InvalidArgument다. OS 값의 확장은 OS 층이 떼어 넘긴다(LZ3d). 정규화한 길이가 `MaxCultureTagBytes`(64)를 넘으면 CapacityExceeded다.
  - **별칭**(CLDR `aliases.json`, UTS #35 부록 C — LZ15에서 전부): 순서대로 바꾼다.
    1. 문법 밖 앞부분: extlang 꼴(`zh-yue-HK` → `yue-HK`, `zh-cmn-Hans-CN` → `zh-Hans-CN`, `zh-min-nan` → `nan`)과 irregular grandfathered(`i-klingon` → `tlh`, `sgn-BE-FR` → `sfb`, `en-GB-oed` → `en-GB-oxendict`). `i-…`는 태그 전체일 때만이고 나머지는 뒤에 subtag가 더 있어도 된다. 대체에 사용 범위가 든 것(`zh-min`·`i-default`·`i-mingo`·`i-enochian`)은 담을 수 없어 InvalidArgument다.
    2. 여러 subtag 언어 별칭: 규칙이 보는 언어·지역·변이형이 태그에 모두 있으면 바꾼다(`zh-Latn-hakka` → `hak-Latn`, `no-bokmal` → `nb`, `sgn-US` → `ase`, `sv-aaland` → `sv-AX`). 필드를 많이 보는 규칙이 먼저이고, 맞는 것이 없을 때까지 되풀이한다. 언어를 적지 않은 규칙(`und-aaland`)은 3 뒤에 본다.
    3. 한 subtag 언어 별칭(`iw` → `he`, `sh` → `sr-Latn`). 대체에 든 문자 체계·지역은 입력에 없을 때만 채운다. 바뀐 언어로 2를 다시 본다(`cmn-hakka` → `hak`).
    4. 문자 체계(`Qaai` → `Zinh`), 지역(`840` → `US`), 변이형(`polytoni` → `polyton`, `heploc` → `alalc97` — 같은 변이형이 되면 하나만 남긴다). 대체가 여럿인 지역(`YU` → `RS`·`ME`)은 언어(와 문자 체계)의 대표 지역이 목록에 있으면 그것, 없으면 첫 값이다(`sr-YU` → `sr-RS`, `uk-SU` → `uk-UA`, `en-SU` → `en-RU`). 바뀐 지역으로 2를 다시 본다(`sgn-DD` → `gsg`).
  - 생성기는 대체가 다시 별칭인 것이 없는지 확인한다(있으면 멈춘다). 그래서 정규화한 태그를 다시 읽어도 같다.
- **확장형과 비교형**: 확장형(`ExpandCultureTag`)은 CLDR likely subtags로 language-Script-Region을 다 채운 꼴이다(CLDR 49판 UTS #35 Add Likely Subtags, ICU 79 `LikelySubtags::maximize`와 같다 — `Zzzz`·`ZZ`는 없는 것으로 보고, und가 아닌 언어에 문자 체계·지역이 다 있으면 찾지 않고 그대로, 아니면 언어-문자-지역, 언어-문자, 언어-지역, 언어 순으로 찾아 빈 칸만 채운다. und-문자 fallback은 없다. `ko` → `ko-Kore-KR`, `zh-TW` → `zh-Hant-TW`, `zh` → `zh-Hans-CN`, `und-Hant-JP` → `zh-Hant-JP`, `en-Zzzz` → `en-Latn-US`). 비교형(`CultureMatchForm`)은 문자 체계만 채우고 지역은 적은 대로 둔다(`ko` → `ko-Kore`, `ko-KR` → `ko-Kore-KR`, `zh` → `zh-Hans`, `sr-ME` → `sr-Latn-ME`, `ZZ`는 지역이 없는 것으로 본다). 어느 쪽이든 표에서 찾지 못하면 Unsupported, 채운 결과가 `MaxCultureTagBytes`를 넘으면 CapacityExceeded다(64 byte 태그는 읽히지만 확장하면 넘칠 수 있다 — 폴더 고르기에서도 같은 오류). 두 꼴은 비교에만 쓰고 폴더 이름·표시에는 쓰지 않는다.
  - 폴더는 비교형으로 비교한다(적은 정밀도 그대로). 폴더를 확장형으로 비교하면 `es`가 `es-Latn-ES`가 되어 `es-AR` 사용자(사슬 `es-AR` → `es-419` → `es`)가 `es` 폴더를 못 쓴다. UE도 `es-AR`의 사슬에 `es`를 둔다(`FCulture::GetPrioritizedParentCultureNames`).
- **부모 사슬**(`BuildCultureChain`): 요청의 확장형에서 시작한다. 다음 단계는 CLDR parentLocales(`parentLocale` 표)에 있으면 그 값의 비교형이고(값이 `und`면 끝 — 원문), 없으면 마지막 subtag(변이형, 그다음 지역)를 뗀다. 언어-문자에서 더 뗄 것이 없으면 끝이다.
  - parentLocales 표의 키는 `pt-AO`·`nb`처럼 짧은 꼴이다. 그래서 단계 그대로 찾고, 단계의 문자 체계가 그 언어(+지역)의 비교형 문자 체계와 같으면 문자 체계를 뺀 꼴로도 찾는다. 변이형이 있는 단계는 찾지 않는다(표에 변이형 키가 없다).
  - 예: `zh-TW` → `zh-Hant-TW` → `zh-Hant` → 원문(`zh-Hant`의 parent가 und — `zh-Hans`로 가지 않는다), `pt-AO` → `pt-Latn-AO` → `pt-Latn-PT` → `pt-Latn` → 원문, `ko-KR` → `ko-Kore-KR` → `ko-Kore` → 원문, `es-AR` → `es-Latn-AR` → `es-Latn-419` → `es-Latn`, `nb-NO` → `nb-Latn-NO` → `nb-Latn` → `no-Latn`, `zh-MO` → `zh-Hant-MO` → `zh-Hant-HK` → `zh-Hant`.
  - 단계 수는 `MaxCultureChainSteps`(16)까지다. 넘으면 CapacityExceeded다. 생성기가 parentLocales에 고리가 없는지 보고 가장 깊은 이동 수(`MaxParentDepth`, CLDR 49에서 2)를 내보낸다. C++가 처음 1 + 확장형에 들어가는 변이형 수(10) + 이동마다 두 단계 + 마지막 지역 떼기 1이 16 이하인지 static_assert한다(지금 가장 긴 사슬은 `hi-Latn-IN`에 변이형 열 개를 단 15단계).
- **폴더 고르기**(`SelectCultureFolders`): 폴더 태그마다 비교형을 구하고, 사슬 단계마다 비교형이 같은 폴더를 단계 순서로 고른다. 한 단계에 여럿 맞으면(`ko-KR`·`ko-Kore-KR`) 원래 태그의 subtag가 많은 쪽 먼저, 같으면 정규화 표기의 byte 순이다. 고른 폴더가 `MaxTextCultureChain`(8)보다 많으면 CapacityExceeded, 정규화 표기가 같은 폴더가 둘이면 AlreadyExists다. 예: 폴더 `ko`·`ko-KR`에 요청 `ko-KR` → `ko-KR`, `ko`. 요청 `ko`도 확장형 `ko-Kore-KR`에서 시작하므로 `ko-KR`, `ko`다(OS가 지역 없이 준 언어는 그 언어의 대표 지역을 먼저 본다).
- **출처 병합과 사슬은 다르다**: 한 언어 안에서는 엔진·프로젝트·플러그인의 catalog를 하나로 합친다(출처 병합 — 같은 TextId가 다른 원문으로 두 출처에서 오면 4.3절 오류). 언어 사슬의 단계들(`ko-KR`·`ko`)은 합치지 않는다. 문구마다 사슬 앞에서부터 보며 **revision이 맞는 첫 번역**을 쓴다. 그래서 `ko-KR`의 낡은 번역이 `ko`의 맞는 번역을 가리지 않는다. 사슬 끝까지 맞는 번역이 없으면 원문이고 진단(missing 또는 stale)을 센다.
- 언어(번역)와 서식 언어(숫자·날짜 표기)는 따로 고를 수 있다(8.8절 — UE `SetCurrentLocale`, I18N 80행). 고르지 않으면 같은 태그다.

### 8.3 TextService

```cpp
// TextCatalog 모듈(TextCatalog/TextService.h, LZ3d1)
struct TextServiceDesc {
    // Localization 폴더 목록(엔진·프로젝트·플러그인 순으로 앞이 먼저). Create가 복사한다.
    Span<const StringView> roots;
    // 쿠킹한 이진 catalog 폴더(7.6절 "LZ5b1c 구현 규칙"). 비어 있지 않으면 쿠킹 방식이다(roots는
    // 비어야 하고 mode는 보지 않으며 감시하지 않는다). Create가 복사한다.
    StringView cookedFolder;
    // 매니페스트가 묶은 이진 catalog 목록(7.6절 "LZ5b2c3 구현 규칙"). 읽은 byte의 크기와 해시를
    // 대조한다. roots·cookedFolder와 함께 줄 수 없다. Create가 복사한다.
    Span<const CookedTextFile> cookedTexts;
    // nullptr이면 platform::PhysicalFileSystem(). 서비스보다 오래 살아야 한다.
    platform::FileSystem* files = nullptr;
    TextCatalogReadMode mode = TextCatalogReadMode::Preview;
};

class TextService final : public TextContextProvider {
public:
    // 원문 언어(en)로 시작하는 서비스를 만든다(문구 allocator — 쓰는 쪽이 allocator를 넘기지
    // 않는다). 오류: 빈 root, roots·cookedFolder·cookedTexts 가운데 둘 이상을 줌
    // InvalidArgument, root가 MaxTextCatalogRoots보다 많음
    // CapacityExceeded, 할당 실패(기본 문구 allocator면 Fatal).
    static Result<UniquePtr<TextService>> Create(const TextServiceDesc& desc) noexcept;
    // 언어를 바꾼다. 사슬의 catalog를 읽어 게시하고 알린다. 같은 언어로 다시 불러도 다시 읽어 새
    // revision으로 게시한다. 실패하면 지금 언어와 문맥이 그대로다.
    Result<void> SetCulture(StringView culture) noexcept;
    // 지금 언어의 정규화 표기다(요청한 태그 — 고른 폴더가 아니다). 게임 스레드에서 부른다.
    StringView Culture() const noexcept;
    // 해석에 쓸 현재 상태다. 여러 스레드에서 불러도 된다.
    TextContextSnapshot Acquire() const noexcept override;
    // 언어가 바뀌었거나 같은 언어의 catalog를 다시 게시했을 때(개발 빌드의 파일 감시 — 7.8절)
    // 게임 스레드에서 불린다. 인자는 새 revision이다.
    MulticastDelegate<void(uint64 revision)>& OnTextRevisionChanged() noexcept override;
};
```

- **SetCulture 순서**:
  1. 태그를 읽고(`CultureTag::Parse`) 확장형을 구한다(`ExpandCultureTag` — CLDR 표에 없는 언어는 폴더를 찾기 전에 Unsupported).
  2. 루트마다 바로 아래 폴더(`ListDirectoryFolders` — Core `FileRead.h`)에서 언어 폴더를 찾는다. 루트 하나의 바로 아래 폴더가 `MaxTextCatalogRootFolders`(256 — 원문 언어 폴더와 그 밖의 폴더 포함)를 넘으면 Error 로그와 CapacityExceeded다. 원문 언어 폴더(`en`)는 뺀다. 이름이 언어 태그가 아니거나 정규화 표기가 아니거나(`ko_KR` — 읽기는 정규화 표기 폴더만 연다) CLDR 표에 없는 언어이거나 비교형이 `MaxCultureTagBytes`를 넘으면 Warning을 남기고 뺀다(조용히 무시하지 않는다). 정규화 표기와 ASCII 대소문자만 다른 폴더(`KO`·`Ko-kr`·`EN`)는 빼지 않고 Error 로그와 InvalidArgument다 — 대소문자를 가리지 않는 파일 시스템(Windows·macOS)에서는 읽기가 그 폴더를 정규화 표기 이름으로 열기 때문에, 건너뛴다고 알리면 실제와 달라지고 Linux와 결과가 달라진다. 여러 루트의 같은 이름은 한 언어다. 폴더는 부를 때마다 다시 찾는다(개발 중 새 언어 폴더).
  3. `SelectCultureFolders`로 사슬 순서의 폴더를 고르고 폴더마다 `ReadCultureCatalog`로 읽는다. 읽기 진단은 그 무게(Warning·Error)로 `파일:행:열: 메시지` 꼴의 로그를 남기고, 담지 못한 진단 수는 Warning 하나로 남긴다.
  4. 고른 폴더가 없으면 확장형의 언어가 원문 언어(`en`)일 때만 원문 문맥이다(`en-GB`에 폴더가 없으면 원문 그대로가 맞는 표시다. `und`도 확장형이 `en-Latn-US`라 원문이다). 다른 언어는 NotFound다.
  5. 사슬 순서의 catalog로 `TextContextSnapshot::Create`(새 revision)를 만들어 게시하고 `OnTextRevisionChanged`를 부른다.
- **SetCulture 오류**: 빈 값·태그 문법·대소문자만 다른 폴더 InvalidArgument, 태그가 `MaxCultureTagBytes`를 넘음 CapacityExceeded, CLDR 표에 없는 언어 Unsupported, 그 언어의 catalog 폴더가 없음 NotFound, 루트 하나의 폴더가 `MaxTextCatalogRootFolders`를 넘음 CapacityExceeded, 출처가 다른 같은 키(4.3절) AlreadyExists, 폴더 열거·파일 읽기 IO 오류는 그 오류, catalog 한도 CapacityExceeded. JSON5 파일·항목 거부는 오류가 아니라 진단이다(7.2절). 쿠킹 방식(7.6절 "LZ5b1c 구현 규칙")은 `.textcat` 파일 수가 `MaxCookedTextCatalogFiles`를 넘음 CapacityExceeded, 파일 손상·파일 culture가 이름과 다름 CorruptData, 판 Unsupported, 목록 뒤 사라진 파일 IoError다.
- **한도**: `TextServiceDesc::roots`는 `MaxTextCatalogRoots`(64)까지다(넘으면 `Create`가 CapacityExceeded).
- **APK 파일 시스템**: Android APK 안 파일 시스템(`ApkFile.h`)은 열거가 하위 폴더를 돌려주지 않는다. JSON5 읽기는 개발 빌드의 실제 파일 시스템용이고, APK 안의 언어는 이진 catalog(7.6절)를 읽는 쿠킹 방식이 맡는다(`TextServiceDesc::cookedFolder` — 폴더 하나 바로 아래 `<언어>.textcat` 파일이라 파일 열거로 찾는다, 7.6절 "LZ5b1c 구현 규칙").

- **revision 하나**: 게시할 때마다 **프로세스 전역** 원자 계수에서 새 값을 받는다(언어 전환과 같은 언어 재게시 모두, TextService가 여럿이어도 겹치지 않음). 그래서 레이블이 다른 TextService를 쓰는 창으로 옮겨 가도 값이 우연히 같아 다시 풀지 않는 일이 없다. UI는 이 값만 기준으로 다시 풀지 정한다(9.2절).
- `SetCulture`와 재게시는 게임 스레드에서 한다. 게시는 gate(mutex) 아래에서 현재 `TextContextSnapshot`을 바꾸는 것이고, 이전 문맥은 gate 밖에서 놓는다(마지막 참조의 반환이 gate를 잡지 않게). `Acquire`는 gate 아래에서 참조 계수만 올려 복사한다. 해석 중인 다른 스레드는 이전 snapshot을 끝까지 쓴다.
- **부트**: TextService는 엔진 부트의 이른 단계에서 만든다. 시작 화면(SplashScreen)보다 먼저다. 처음 언어의 catalog는 이때 동기로 연다. 이진 catalog는 정렬 배열과 묶음 그대로의 형식이라 파일을 매핑해 쓰므로 크기와 무관하게 여는 비용이 작다(개발 중 JSON5는 읽어서 만든다). 시작 화면·진행 표시는 이 TextService로 문구를 푼다(9.1절). TextService를 만들 수 없는 오류는 시작 실패다.
- **호스트 연결**(LZ3d4 — `TextCatalog/HostTextService.h`):

  ```cpp
  // 엔진·프로젝트 디렉터리 아래 catalog 폴더다.
  inline constexpr StringView LocalizationContentPath = "Content/Localization";

  struct HostTextServiceDesc {
      HostTextServiceRole role = HostTextServiceRole::Ui;  // GamePreview는 8.4절 — 고르기·따르기 없음
      StringView engineDir;              // 엔진 디렉터리(Projects FindEngineDirectory) — 비면 Warning, 엔진 번역 없음
      StringView projectDir;             // 프로젝트 디렉터리(비면 엔진만)
      Span<const CookedTextFile> cookedTexts;  // 매니페스트가 묶은 문구(EngineAssets HostCookedTexts) — 고르는 규칙은 7.6절 "LZ5b2c3 구현 규칙"
      bool cookedRootConfigured = false; // cookedTexts의 쿠킹 루트가 asset.cooked_root로 정한 값인지
      bool release = IsReleaseBuild;     // 출시 규칙(번역 파일을 읽지 않음) — 시험만 바꾼다
      Span<const StringView> arguments;  // 호스트 명령줄(--culture=)
      StringView setting;                // 설정 문맥이 없는 호스트만(config가 있는 Ui 역할은 비움 — 따르는 설정에서 읽음, LZ5e5a1)
      StringView cultureSettingName;     // 따를 설정의 콘솔 이름(LZ5e5a1 — 게임 CultureSettingName, Strata EditorCultureSettingName)
      bool useOsLanguages = true;        // 사람 없는 실행(self-test·snapshot)은 거짓
  };

  // 루트(엔진, 그다음 프로젝트의 LocalizationContentPath)로 TextService를 만들고 Ui 역할이면
  // ApplyStartupCulture로 처음 언어를 고른다(GamePreview는 원문 그대로). 오류는 Create·ApplyStartupCulture의 것이고 Error
  // 로그를 남긴다(호스트는 시작 실패로 끝낸다).
  Result<UniquePtr<TextService>> StartHostTextService(const HostTextServiceDesc& desc) noexcept;
  ```

  - 폴더가 아직 없어도 된다(번역이 없는 엔진 — 원문으로 뜬다).
  - **사람 없는 실행은 OS 목록을 쓰지 않는다.** self-test·snapshot의 화면과 로그가 기계의 OS 언어에 따라 달라지면 안 되기 때문이다. 명령줄·설정은 그대로 쓴다(시험이 언어를 고정할 때).
  - Sandbox(`--engine` 실행): 설정·LogHost 뒤, 시작 화면 전에 만들어 `TextContextProviderScope`로 설치하고(Run 맨 앞의 원문 공급자를 안쪽에서 덮는다) 시작 화면 진행 원천(`StartupProgress::MakeSplashSource`)에 그 문맥을 넘긴다. 설정은 따르는 `internationalization.culture`의 값이다(`cultureSettingName = CultureSettingName` — Sandbox가 TextCatalog 모듈을 링크해 `RegisterSettings`가 돈다). 사람 없는 실행(창 없음, `--frames`·`--capture`가 있는 창 실행, `--ignore-input`)은 OS를 쓰지 않는다. 엔진 폴더를 찾지 못하면(코드 기본값으로 도는 Sandbox 경로) Warning과 함께 엔진 번역 없이 시작한다. 만들 수 없으면 종료 코드 1이다. 도구 실행(자체 검사)은 원문 공급자 그대로다.
  - UiDemo: 설정 문맥이 없으므로 명령줄·OS만 쓴다(`--self-test`·`--snapshot`이면 OS도 쓰지 않는다). 엔진 디렉터리를 찾지 못하거나 서비스를 만들 수 없으면 Error와 종료 코드 17(TextServiceFailed — UiToolkit 16.8절)이다.
  - 실패 원인은 `StartHostTextService`가 Error로 남기므로 호스트는 다시 남기지 않는다.
  - **코드 문구 등록부**(LZ3h4 — 7.3절 "코드 문구 등록부 채우기"): `fillsCodeTextRegistry`(기본 참)면 감시를 연 뒤 처음 언어 고르기 전에 `TextService::FillCodeTextRegistry`로 원문 언어 파일을 등록부에 넣는다(저장된 CodeLiteral이 지금 원문을 보인다). 소유 서비스는 프로세스에 하나이고 Strata는 게임 미리보기 서비스가 맡는다(에디터 UI 서비스는 거짓 — 엔진 루트만 있어 게임 문구가 없다).
  - Strata: 에디터 UI용 서비스다(8.4절 — 루트는 엔진만, 프로젝트 언어는 게임용 서비스 LZ3f3). 호스트가 `BootStrataSettings` 뒤(시작 화면 전) 만들어 설치하고, 설정 값은 에디터 설정 `internationalization.editor_culture`다(LZ5e5a3 — `cultureSettingName = EditorCultureSettingName`, `--self-test`·`--snapshot`이면 OS를 쓰지 않는다). 만들 수 없으면 종료 코드 27이다. 셸에 `EditorShellArgs::textService`로 넘겨 번역 파일 거부를 알림 toast로 보인다(아래 "설정 따르기"·"화면 알림").
- **설정 따르기**(LZ3f2, 이름으로 따르기는 LZ5e5a1): `TextService::FollowCultureSettings(config, names)`(서식 언어 설정도 받는다 — LZ10, 8.8절. 아래 `settingName`은 `names.culture`)가 설정 문맥의 `OnSynced`를 구독한다. 따르는 설정은 콘솔 이름 `settingName`이다(게임 호스트 `internationalization.culture`, Strata 에디터 UI `internationalization.editor_culture`). Sync 뒤 그 문맥의 `ConsoleValue`로 이름의 값을 읽어(뷰는 그 문맥의 다음 Sync까지 산다 — 한 스레드의 여러 문맥에서도 구독한 문맥 값) 마지막으로 본 값과 다르면 Info "The culture setting changed to '{Culture}'"(빈 값이면 "The culture setting was cleared") 뒤 처음 언어 고르기와 같은 규칙으로 다시 고른다(`ApplyStartupCulture` — 명령줄 없이 설정 → OS(`useOsLanguages`일 때) → 원문, 로그 규칙도 같다). 시작 때 명령줄로 고른 언어도 설정을 바꾸면 따른다(사용자가 바로 고른 값이다). 고르기 실패(catalog 문제)는 그 함수가 Error를 남기고 지금 언어가 그대로다. 출시 빌드에서도 켠다(게임 설정 화면·콘솔 `internationalization.culture ko`). 두 번 걸면 AlreadyExists, 서비스 파괴 때 구독을 뗀다(Remove는 Sync 리스너 안에서도 성공하고 다른 스레드면 `OnSynced()`가 먼저 Fatal이라, 떼지 못함은 구독이 이미 없다는 불변식 위반이고 Fatal이다). 주의: 한 Sync에서 sync hook(파일 재게시)과 이 구독(언어 변경)이 모두 돌면 revision이 두 번 오른다(둘 다 맞는 게시다). `HostTextServiceDesc::config`가 있으면 `StartHostTextService`가 처음 언어 고르기 전에 걸고 처음 값도 그 설정에서 읽는다(실패는 Error 뒤 시작 실패 — 이름 오류 InvalidArgument·NotFound·TypeMismatch·WrongThread, 복사 실패). Sandbox·Strata가 쓴다.
- **원문 문맥으로 푸는 에디터 자리**(LZ3f2): `ShellProjectSwitch`의 파일 대화상자 제목·필터 이름은 OS에 보이는 글이라 설치된 기본 공급자(`DefaultTextContextProvider`)의 문맥으로 푼다(공급자가 없으면 Fatal — 공급자 없는 호스트는 없다). `EditorNotifications`가 버린 알림의 Warning 로그는 원문 문맥 그대로다(로그는 영어 — 실행 메시지 규칙).
- **파일 감시와 재게시**(LZ3e — 7.8절, 개발 빌드):

  ```cpp
  // TextCatalog/CatalogFiles.h — 번역 파일마다 마지막으로 받은 내용(byte)이다.
  class TextCatalogFileMemory {
  public:
      usize Size() const noexcept;           // 기억한 파일 수
      bool Contains(StringView path) const noexcept;
      const Array<uint8>* Find(StringView path) const noexcept;               // 읽기가 쓴다
      Result<void> Remember(StringView path, Span<const uint8> bytes) noexcept; // 읽기가 쓴다
  };
  // memory가 있으면 파일 거부 때 그 파일의 이전 내용을 읽는다(아래).
  Result<TextCatalogReadResult> ReadCultureCatalog(platform::FileSystem& files,
                                                   Span<const StringView> roots,
                                                   const CultureTag& culture,
                                                   TextCatalogReadMode mode,
                                                   TextCatalogFileMemory* memory = nullptr) noexcept;

  // TextService(게임 스레드)
  Result<void> StartWatching() noexcept;          // 루트마다 platform::DirectoryWatcher
  void NoteFileChange(const platform::DirectoryChange& change) noexcept;  // 경로는 루트 기준
  Result<bool> ReloadChangedFiles() noexcept;     // 감시 이벤트를 모으고 관련 변경이면 재게시
  Result<void> ReloadAtConfigSync(config::ConfigContext& config) noexcept;
  MulticastDelegate<void(const TextCatalogDiagnostic&)>& OnFileRejected() noexcept;
  Span<const TextCatalogDiagnostic> FileRejections() const noexcept;  // 지금 게시의 파일 거부
  ```

  - **파일 거부와 이전 내용.** 파일 거부는 크기 초과, JSON5 문법 오류, 파일 머리 거부(형식·언어·영역·`texts`)다. 그 진단은 `TextCatalogDiagnostic::fileRejected`가 참이다. 기억(`TextCatalogFileMemory`)에 그 경로의 이전 내용이 있으면 그 내용으로 항목을 읽고 Warning 진단 "the previous content of the file is used until it is fixed"를 더한다. 처음부터 거부된 파일(기억 없음)은 항목이 없다(원문이 보인다). 항목 거부(7.9절 항목 검사·필드 검사)는 그 항목만 원문이고 파일 기억은 새 내용으로 바뀐다. 파일 머리를 통과한 내용만 기억한다. 기억은 경로별이고 서비스가 사는 동안 쥔다(지운 파일의 기억도 남는다 — 같은 경로에 거부되는 파일이 다시 생기면 이전 내용이 보이고 Error·Warning 진단이 남는다).
  - **기억은 TextService가 쥔다.** `SetCulture`와 재게시 모두 서비스의 기억으로 읽는다(언어를 오가도 같은 기억). `ReadCultureCatalog`를 직접 부르는 도구는 기억 없이 부른다(쿠킹·`text-check`는 이전 내용을 쓰지 않는다).
  - **관련 변경.** `NoteFileChange`는 루트 기준 상대 경로의 첫 마디(언어 폴더)를 본다. 폴더 이름이 원문 언어 폴더(`en`)이거나, 지금 언어 사슬(`BuildCultureChain`)의 언어 부분 태그(`ko-KR`이면 `ko`, `nb`면 `nb`·`no` — CLDR parentLocales는 다른 언어로 갈 수 있다)와 같거나 `<언어>-`로 시작하면(ASCII 대소문자 무시 — 대소문자만 다른 폴더도 다시 읽어 Error로 알린다) 관련이다. 폴더 안은 바로 아래의 `.json5` 파일만 관련이다(하위 폴더·다른 확장자는 읽지 않으므로 무시). 루트 바로 아래 항목은 폴더 이름만 본다(새 언어 폴더가 사슬을 바꿀 수 있다). `Renamed`는 새 경로와 이전 경로 둘 다 본다. `Overflow`·`RootRemoved`는 늘 관련이다. 관련 변경은 재게시 대기 표시만 세운다.
  - **재게시.** `ReloadChangedFiles`는 열린 감시를 모두 Poll해 `NoteFileChange`로 넘기고, 대기 표시가 있으면 지우고 `SetCulture(Culture())`와 같은 순서로 다시 읽어 새 revision으로 게시한다(재게시했으면 참). 실패하면 지금 문맥이 그대로이고 Error "The culture '{Culture}' could not be reloaded ({Error}); the previous text stays"를 남기고 그 오류다(대기 표시는 지웠으므로 다음 관련 변경 때 다시 읽는다). Poll 오류는 Warning이고 그 감시는 계속 연다(플랫폼 감시가 Overflow로 복구한다). `RootRemoved`는 그 루트의 감시를 닫고 Warning "Localization root '{Root}' was removed; it is no longer watched"를 남긴다. 주의(시간 기반 debounce를 쓰지 않는 한계): 편집기가 아직 쓰는 중이라 파일이 잠겨 읽기가 IO 오류면 Error 뒤 다음 변경 때 다시 읽고, 반쯤 쓴 파일은 잠깐 파일 거부(Error·알림)가 된다 — 저장을 마치면 오는 다음 Modified 이벤트가 바로잡는다.
  - **감시 열기.** `StartWatching`은 루트마다 하위 폴더까지 감시한다. 출시 빌드는 Unsupported(기록하지 않는다), 이미 감시 중이면 AlreadyExists다. 루트 폴더가 없으면 Info "Localization root '{Root}' does not exist; it is not watched" 뒤 그 루트를 빼고, 그 밖의 열기 오류는 Warning 뒤 그 루트를 뺀다(감시는 개발 편의라 시작을 막지 않는다). 할당 실패는 그 오류다.
  - **sync 지점.** `ReloadAtConfigSync`는 설정 문맥의 sync hook(`ConfigContext::AddSyncHook`)에 `ReloadChangedFiles`를 건다(엔진 프레임 sync 지점 — 설정 hot reload와 같은 자리). hook 안의 실패는 위 로그로 끝난다. 서비스 파괴 때 hook을 뺀다(설정 문맥이 서비스보다 오래 살아야 하고, 파괴는 설정 문맥의 소유 스레드에서 sync hook·리스너 밖에서 한다 — 뺄 수 없으면 Fatal). 이미 걸었으면 AlreadyExists, 그 밖은 `AddSyncHook`의 오류다.
  - **화면 알림.** `OnFileRejected`는 게시한 읽기의 파일 거부 진단마다(처음 읽기·재게시 모두, 읽기 진단 한도 안의 것) 게시와 `OnTextRevisionChanged` 뒤 게임 스레드에서 부른다. 실패한 읽기는 알리지 않는다. 원문 언어 파일은 사슬 단계마다 다시 읽히므로 SetCulture 하나 안의 같은 진단(무게·파일·행·열·메시지)은 로그·알림 모두 한 번이다. 진단은 호출 동안만 유효하다. 리스너 안에서 `SetCulture`·`ReloadChangedFiles`를 부르거나 서비스를 파괴하지 않는다. 리스너를 달기 전의 거부(처음 언어 고르기)는 `FileRejections()`(지금 게시의 거부 목록)로 본다. Strata는 셸이 `ShellTranslationNotices`로 단다(LZ3f2): 셸 알림 목록을 붙인 뒤 `FileRejections()`를 알리고 `OnFileRejected`를 구독한다. 알림은 Fail 상태이고 문구(코드 문구)는 진단의 `usedPreviousContent`로 고른다: 기억한 이전 내용을 읽었으면 "A translation file could not be read; its previous content is used", 기억이 없어 그 파일 항목 없이 원문이 보이면(처음 읽기·감시 뒤 새로 생긴 깨진 파일) "A translation file could not be read; the source text is shown". 부제는 `<파일>:<행>:<열>`(행·열이 0인 파일 전체 거부 — 크기 초과·사라짐 — 는 파일만), Show Log 링크, 6초다(`UserFileFailureExpire`와 같다). 알림을 만들거나 붙이지 못하면 Warning만 남기고 셸은 계속한다(거부 원인 Error는 서비스가 이미 남겼다). 셸 실행이 끝나면 구독을 뗀다.
  - **호스트.** `HostTextServiceDesc::config`(설정 문맥)가 있고 출시 빌드가 아니면 `StartHostTextService`가 처음 언어를 고르기 전에 `ReloadAtConfigSync`, 그다음 `StartWatching`을 부른다(그 사이 저장도 첫 sync에서 다시 읽고, 열린 감시가 Poll되지 않는 일이 없다). 실패는 Warning "Translation files are not watched ({Error})"이고 시작은 계속한다. Sandbox·Strata는 설정 문맥을 넘긴다. UiDemo는 프레임마다 설정을 sync하지 않으므로 감시하지 않는다.
- **UI는 TextService를 직접 알지 않는다.** Localization에 문맥 공급 interface `TextContextProvider`(`Acquire() -> TextContextSnapshot`, revision 알림 등록)를 두고, TextService가 이것을 구현한다. `ui::Application`과 창은 이 interface만 받는다. 그래서 UiFramework와 그 시험은 Engine 모듈(TextCatalog)에 의존하지 않는다. Localization은 시험·도구용 원문 언어 공급자 `SourceTextContextProvider`도 준다.
- **문맥 공급 interface**(LZ1e, `Localization/TextContext.h`):

  ```cpp
  class TextContextProvider {
  public:
      virtual ~TextContextProvider() noexcept;
      // 해석에 쓸 현재 상태다. 늘 유효한 snapshot이다. 여러 스레드에서 불러도 된다.
      virtual TextContextSnapshot Acquire() const noexcept = 0;
      // revision이 바뀌면 게임 스레드에서 새 revision으로 부른다.
      virtual MulticastDelegate<void(uint64 revision)>& OnTextRevisionChanged() noexcept = 0;
  };

  // 원문 언어 공급자다(시험·도구). Acquire는 TextContextSnapshot::Source()이고 알림은 오지 않는다.
  class SourceTextContextProvider final : public TextContextProvider { ... };
  ```

  - 등록 delegate는 기본 문구 allocator를 쓴다(쓰는 쪽이 allocator를 넘기지 않는다).
  - 다른 공급자(언어를 바꾸는 시험용 등)는 쓰는 쪽이 interface를 구현한다. TextService(LZ3)가 첫 구현이다.
- **공급자가 없는 호스트는 없다.** `ui::Application`이 공급자 없이 텍스트를 풀려고 하면 계약 위반(Fatal)이다 — "조용히 원문"이 되지 않는다(LR10).
- **언어별 에셋 판**(6.5절): 언어가 바뀌면 TextService가 에셋 쪽 경로 해석기에 새 사슬을 넘긴다. 이미 로드한 에셋은 다시 로드하지 않는다.
- **글꼴**: UI가 revision 변경 때 `CompositeFont::SetCulture`를 부른다(9.3절).

### 8.4 에디터 언어와 게임 미리보기 언어

- 에디터는 TextService를 둘 가진다: 에디터 UI용과 게임(Tryout·뷰포트 안 게임 UI)용. 영어 에디터에서 한국어 게임을 확인할 수 있어야 하기 때문이다(UE `EnableGameLocalizationPreview` — TLM 292–298행).
- 게임용 서비스의 언어는 에디터 설정 `internationalization.preview_culture`(기본: 원문)다. Tryout을 시작할 때 이 값을 쓴다.
- 어느 서비스로 풀지는 **창 단위**로 정한다(9.3절): 각 창(`UiWindow`)이 자기 TextService를 가리키고, 기본은 Application의 것(에디터 UI용)이다. Tryout 창과 게임 뷰포트의 게임 UI 하위 트리는 게임용을 가리킨다. 같은 창 안에 두 언어가 섞여야 하는 경우(에디터 창 안의 게임 뷰포트)는 하위 트리 단위로 덮어쓴다.
- 미리보기 언어가 원문 언어가 아니어도 인스펙터의 Text 편집은 원문이다(6.4절 원문 편집 잠금).
- 출시 게임은 게임용 하나만 있다.
- **구현(LZ3f3)**:
  - 설정: `internationalization.preview_culture`는 EditorFramework가 `RegisterSettings`로 등록하는 사용자 설정이다(에디터 전용이라 TextCatalog가 아니라 셸 모듈이 등록한다. 기본 빈 값 = 원문. 처음엔 CVar였고 LZ5e2에서 설정 struct 필드의 `ConsoleName`으로 옮겼다 — 아래). 콘솔 이름 영역 `internationalization`은 두 모듈 중 먼저 등록한 쪽이 더한다.
  - 서비스: 호스트(Strata)가 `StartHostTextService`에 `role = HostTextServiceRole::GamePreview`로 만든다. 루트는 엔진과 프로젝트 Localization 폴더(에디터 UI용은 엔진만 — 위 "호스트 연결"), 원문 언어로 시작하고 처음 언어 고르기(명령줄·설정·OS)와 `internationalization.culture` 따르기는 하지 않는다. 개발 빌드는 에디터 UI용과 같이 번역 파일을 감시해 설정 sync 지점에서 다시 게시한다. 만들 수 없으면 에디터 UI용과 같은 종료 코드다. 셸에는 `EditorShellArgs::previewTextService`로 넘긴다(그 값을 주면 `settings`도 있어야 한다 — 아니면 RunShell이 InvalidArguments).
  - Tryout 시작: 셸이 세션을 시작하기 전에 설정 값을 읽어 게임용 서비스 언어를 고른다(`ApplyPreviewCulture`). 빈 값이면 원문 언어다. 값이 있으면 `SetCulture` 하고, 쓸 수 없으면(태그 문법·표에 없음·폴더 없음·catalog 문제) Warning "The preview culture '{Culture}' could not be used ({Error}); the source language is used" 뒤 원문 언어다(원문 언어는 catalog를 읽지 않고 원문 문맥을 써서 catalog 문제로는 실패하지 않는다. 그래도 실패하면 — 할당 실패 — Error와 그 오류로 시작 실패 알림). 고른 언어는 Info "Tryout previews the culture '{Culture}'"다. 세션 중 설정을 바꾸면 다음 Tryout부터 따른다(UE도 PIE 시작 때 미리보기 언어를 정한다).
  - 게임 문맥: 세션 시작(BeginPlay)과 세션 프레임(Step) 동안 셸이 게임용 서비스를 기본 공급자로 설치한다(`TextContextProviderScope` — 끝나면 에디터 UI용으로 돌아간다). 게임 코드가 `DefaultTextContextProvider`로 푸는 글은 미리보기 언어이고, 셸 UI는 그 범위 밖에서 그리므로 에디터 UI 언어다. 게임용 서비스가 없으면(시험 호스트) 지금 기본 공급자로 걸어 바뀌는 것이 없다. 범위는 시작 요청이나 세션이 있는 셸 프레임에만 열고(세션 없는 프레임의 pending 결과 적용은 범위 밖), 셸 종료 때 세션을 끝내는 Step(EndPlay)도 범위 안이다. 엔진 묶음 내리기(`ShutdownEngineGroup` — 모듈 Shutdown)는 세션 뒤라 범위 밖이다.
  - 셸 쪽 글: 셸 창 집합(`UiWindowSet::SetTextContextProvider`)과 프로젝트 Browse 대화상자(`ShellProjectSwitch::SetTextContextProvider`)는 `EditorShellArgs::textService`를 직접 가리킨다 — Tryout 프레임 안에서 중첩 셸 프레임이 그려도 에디터 UI 언어다. 번역 파일 거부 알림(8.3절 "화면 알림")은 두 서비스 모두에 붙는다(프로젝트 번역 파일은 게임용 서비스만 읽는다). 두 서비스가 같은 언어로 같은 엔진 파일을 거부하면 알림이 둘이다.
  - 게임 UI(Strata ST10e3에서 구현 — RocksStrata 53.5a절): 하위 트리에 공급자를 따로 달지 않는다. 게임 화면 UI(`GameViewportUi`)는 셸 창과 다른 자기 `Application`이라 언어 문맥도 자기 것이고, 공급자를 정하지 않아 기본 공급자를 따른다. 배치와 그리기가 언제나 게임 안(`TryoutPlayer::RunInSession`, 게임 프레임)에서 돌므로 그 기본 공급자는 게임용 서비스다. 셸 창은 `EditorShellArgs::textService`를 직접 가리켜 섞이지 않는다. 셰이퍼는 둘이 나눠 쓰지만 문맥은 셰이퍼가 아니라 `Application`이 쥔다. 플레이어가 여럿이어도 게임용 서비스는 하나다.
  - 미리보기 언어를 고르는 에디터 UI는 LZ5e다(아래).
- **LZ5e 구현 규칙**(2026-12-19 — Strata와 맞춤: 언어 목록·값 편집기·설정 화면 연결을 Localization이 맡는다):
  - **UE 확인**(5.8.4 `f45729c0b`): 미리보기 게임 언어는 Editor Preferences의 Region & Language 절(`UInternationalizationSettingsModel` — 편집기 설정 객체, CVar가 아니다)에서 고른다. 그 절의 detail customization(`InternationalizationSettingsModelDetails.cpp`)이 `SCulturePickerCombo`로 번역이 있는 언어만 후보로 보인다(`GetLocalizedCultureNames(ELocalizationLoadFlags::Game)` 64–69행). UMG 디자이너 툴바에도 같은 후보의 메뉴가 있다(`SDesignerToolBar.cpp` 208–236행 — UI 디자이너가 생기면 그때). 범용 문자열 후보는 `meta=(GetOptions="Function")`이고 콤보가 열릴 때마다 함수를 다시 부른다(`SPropertyComboBox` 열기 → `OnGetComboBoxStrings`).
  - **설정 화면이 보이는 것**: Rocks 설정 화면(RocksStrata 31장)은 리플렉션 설정 struct를 대리 객체로 보인다. CVar는 보이지 않는다. 그래서 미리보기 언어를 설정 struct 필드로 옮긴다. 콘솔 이름은 필드 `ConsoleName`으로 그대로 둔다(Config 5절 — 값 저장소 공유).
  - **LZ5e1 언어 목록**: `TextService::LocalizedCultures(Array<CultureTag>& out)`(UE `GetLocalizedCultureNames`). 개발 방식은 루트들의 언어 폴더, 쿠킹 방식은 `<태그>.textcat`이다(지금 private `FindCultureFolders`). 원문 언어 폴더는 넣지 않는다. 바이트 순 정렬이고 같은 언어는 한 번이다(쿠킹 방식도 태그로 정렬한다 — 파일 이름 순은 `fr-CA.textcat`이 `fr.textcat` 앞이라 태그 순과 다르다). out을 먼저 비운다. 게임 스레드에서 부른다(`SetCulture`와 같다 — 서비스에 스레드 검사는 없다). 오류는 목록 읽기 오류다(실패하면 out은 비어 있다). 이름이 아닌 폴더의 Warning은 지금처럼 남는다.
  - **LZ5e2 설정 struct**: EditorBackend `EditorBackend/Localization/RegionAndLanguageSettings.h`의 `RegionAndLanguageSettings`(`Settings(Branch="Editor", Section="RegionAndLanguage")`, 표시 이름 "Region & Language" — UE 절 이름).
    - 필드 `previewGameLanguage`(String, `Edit`·`UserConfig`·`Category="Internationalization"`·`DisplayName="Preview Game Language"`·`ConsoleName="internationalization.preview_culture"`·`Options="rocks::editor::PreviewCultureOptions::PreviewGameLanguages"`). 기본값은 빈 값(원문 언어 — 지금과 같다).
    - 후보 함수는 `PreviewCultureOptions::PreviewGameLanguages()`(`ROCKS_FUNCTION(Pure)` static — ROCKS_STRUCT는 함수 스키마가 없어 숨긴 ROCKS_CLASS `PreviewCultureOptions`에 둔다)다. 이 함수는 원문 언어 태그(`SourceTextCulture`)를 먼저 두고 그 뒤 후보 출처의 언어들이다. 출처가 없거나 읽기에 실패하면 원문 언어 하나다(실패는 출처가 Warning을 남긴다). 반환 배열은 후보 전용 프로세스 allocator(`SystemAllocator` — 프로세스 끝까지 산다)다.
    - 후보 출처는 EditorBackend의 등록 지점이다: `PreviewCultureOptions::SetSource(CultureOptionsSource)`(LZ5e5a2에서 `PreviewCultureSource`를 이름만 바꿈)·`ClearSource()`(함수 포인터 + state — 셸 스레드 전용, 빈 함수 포인터는 InvalidArgument). EditorFramework 셸이 RunShell 동안 `EditorShellArgs::previewTextService`의 `LocalizedCultures`로 건다(서비스가 없으면 걸지 않는다). RunShell이 끝나기 전에 푼다. 출처를 거는 동안 다른 출처가 이미 있으면 AlreadyExists다(셸은 하나다).
    - EditorFramework: CVar `PreviewCultureSettingVar`를 지우고 `RegisterSettings<RegionAndLanguageSettings>`다(콘솔 영역 `internationalization`을 먼저 더한다 — 지금과 같다). `ReadPreviewCultureSetting(const config::ConfigContext&)`는 그 문맥의 설정 값이다(등록이 없으면 빈 값). ShellTryout은 셸 설정 문맥으로 읽는다. Tryout self-test(셸 전용 값이 Tryout 문맥에 보이지 않는지)는 두 문맥을 각각 읽는다.
  - **LZ5e3 Inspector 후보 콤보**(EditorMetadata 2.5절 `Options` 소비 — UE `GetOptions`): String·Name 값 행(배열 원소 포함)의 필드에 후보 함수가 있으면 값 칸이 검색 콤보(`SearchableComboBox`)다.
    - 후보는 `CallEditOptions`로 얻는다(대상 전부 — 교집합). 칸을 만들 때와 펼치기 직전(`onOpening`)마다 다시 부른다(UE와 같다).
    - 지금 값이 후보에 없으면 그 값을 맨 앞에 더해 보인다(값을 조용히 바꾸지 않는다 — UE도 머리에 지금 값을 보인다). 빈 값은 더하지 않고 고름이 없다(머리가 빈 칸). Name 행의 None도 빈 값이다(표시 글자 "None"을 더하지 않는다). 대상마다 값이 다르면(undetermined) 고름이 없다.
    - 다시 보이기(값 revision)는 후보 함수를 부르지 않고 마지막 후보로 항목을 다시 짓는다. 항목이나 고름이 바뀐 때만 콤보에 둔다(그대로면 열린 목록을 닫지 않는다).
    - 고르면 그 문자열을 handle로 쓴다(Name 행은 Name으로). 글자는 콤보가 보이는 항목에서 읽는다(항목 바꾸기가 할당 실패로 이전 항목에 남아도 보이는 글자를 쓴다). 코드 고름(다시 보이기)은 쓰지 않는다.
    - 후보 함수가 실패하면 Warning 한 번(필드 도구 이름·오류) 뒤 지금 값 하나만 있는 콤보다(편집은 그대로 막지 않는다 — 값 쓰기 검사가 있다).
    - 읽기 전용 행은 꺼진 콤보다(클래스·에셋·Instanced 콤보 칸과 같다 — UE도 편집 불가 행의 콤보를 끈다). 쓸 층이 없는 설정 화면(사람 없는 실행)에서도 후보 칸 모양이 보인다.
  - **LZ5e4 설정 화면 확인**: 설정 패널 selfCheck가 Editor Preferences의 Region & Language 절을 열고 `previewGameLanguage` 행이 콤보이고(쓸 층이 없으면 꺼짐) 행 handle의 `ValueOptions` 첫 항목이 원문 언어인지 본다(완전한 이름의 static 후보 함수가 struct 주인 행에서 불리는지). 캡처 `RegionAndLanguage.ppm`을 push 전에 직접 본다.
  - **처음 계획과 다른 점**: 툴바 메뉴(처음 "UE 툴바의 미리보기 언어 메뉴")가 아니다. UE 5.8 에디터의 미리보기 게임 언어는 Editor Preferences 절과 UMG 디자이너 툴바에만 있다.
  - **후속**: 에디터 UI 언어는 아래 "LZ5e5a 구현 규칙", 언어 표시 이름(UE `ActiveAndNativeCultureDisplayName`)은 "LZ5e5b 구현 규칙"이다. 전용 언어 고르기 칸(UE `SCulturePickerCombo`는 빈 값을 "None"으로 보이고 고를 수 있다 — 지금은 일반 후보 콤보라 빈 값이면 머리가 빈 칸이다), Standalone 실행의 `--culture=`(LZ5d5), `Optional<String>`·`Optional<Name>` 필드의 `Options`(MetaCompiler는 받지만 Inspector Optional 행은 지금 글자 칸이다 — Optional 값 행을 콤보로 하거나 MetaCompiler에서 막는 것은 따로 정한다).
  - **시험**: 10장 "미리보기 언어 고르기(LZ5e)" 행.
- **LZ5e5a 구현 규칙**(2026-12-19 — 에디터 UI 언어 "Editor Language"):
  - **UE 확인**(5.8.4): Region & Language 절의 "Editor Language"다(`InternationalizationSettingsModelDetails.cpp` `SEditorLanguageComboButton` — 후보는 `GetLocalizedCultureNames(ELocalizationLoadFlags::Editor)` 64행, 고르면 `SetEditorLanguage`가 에디터 설정 파일 `GEditorSettingsIni`의 `[Internationalization] Language`에 쓰고(`InternationalizationSettingsModel.cpp` 57행) 바로 `SetCurrentLanguage`다(Details 111–115행)). 시작할 때 에디터(`GIsEditor`)는 명령줄 → 에디터 설정 파일 → 엔진 설정 순이고 게임 사용자·게임 설정 파일은 읽지 않는다(TLMC 283–297행). 그래서 게임 언어 설정과 에디터 언어는 서로를 바꾸지 않는다.
  - **지금 Rocks와 다른 점**: Strata 에디터 UI 서비스가 `internationalization.culture`를 읽고 따른다. 이 CVar는 독립 콘솔 설정이라 사용자 층 Engine branch 파일(`<UserData>/<Project>/Config/Engine.json`)에 저장되고, 같은 프로젝트의 게임(Sandbox)도 그 값을 쓴다 — 한쪽을 바꾸면 다른 쪽도 바뀐다. 설정 화면에도 없다(CVar).
  - **결정(권장안)**: 에디터 UI 언어를 Region & Language 절의 필드로 따로 둔다. `internationalization.culture`는 게임 호스트의 설정으로 남는다(Strata에도 등록은 되지만 에디터 UI는 읽지 않는다. Tryout 게임 글은 `preview_culture`다).
  - **LZ5e5a1 이름으로 따르기**(TextCatalog):
    - `HostTextServiceDesc::cultureSettingName`(StringView): Ui 역할이 따르는 사용자 설정의 콘솔 이름이다. Sandbox는 `CultureSettingName`, Strata는 `EditorCultureSettingName`이다. `config`가 있는 Ui 역할에서 비면 Error 로그 뒤 InvalidArgument다(조용히 게임 설정을 따르지 않는다). `config`가 없거나 GamePreview 역할이면 보지 않는다.
    - 따르는 Ui 역할은 처음 언어 고르기 값도 그 설정의 지금 값(`ReadCultureSetting(config, cultureSettingName)`)이다. 호스트가 넘기는 `HostTextServiceDesc::setting`은 설정 문맥이 없는 호스트만 쓴다 — 따르는 역할에 값이 있으면 Error 로그 뒤 InvalidArgument다(처음 값과 따르는 값이 어긋나지 않게).
    - `TextService::FollowCultureSettings(config, names)`(LZ10에서 이름을 바꿈 — 8.8절): 이름 둘을 복사해 쥐고 지금 값을 마지막 값으로 기억한다. 오류: 빈 이름 InvalidArgument, 등록되지 않은 이름 NotFound, 문자열이 아닌 설정 TypeMismatch, 다른 스레드 WrongThread, 두 번 걸기 AlreadyExists, 이름·값 복사의 String 오류(할당 실패 등 — 그대로 돌려준다). 읽기는 `ConfigContext::FindConsoleSetting`·`ConsoleValue`다(CVar와 설정 struct 필드의 `ConsoleName`이 한 이름 공간 — Config 5절).
    - Sync 뒤(변경 목록의 변수·설정 struct가 둘 다 비면 보지 않는다) 그 이름의 값을 읽어 마지막 값과 다를 때만 Info와 다시 고르기다. 설정 struct 필드는 변경 목록에 struct 단위로만 들어와서다 — 같은 절의 다른 필드(`previewGameLanguage`)가 바뀌어도 에디터 UI 언어를 다시 고르지 않는다. 마지막 값을 기억하지 못하면(복사 실패) Error 뒤 다시 고르기는 하고, 기억이 없는 동안 다음 값 변경 Sync는 비교 없이 다시 고른다(이전 값으로 돌아가는 변경도 놓치지 않는다).
    - `ReadCultureSetting(const config::ConfigContext&, StringView name) -> Result<StringView>`: 호스트가 처음 고르기 값을 이름으로 읽는다(값은 그 문맥의 다음 Sync까지 산다 — 문맥 소유 스레드). 오류는 위 이름 오류와 같다. 인자 없는 `ReadCultureSetting()`(이 스레드에 묶인 snapshot의 CVar)은 그대로다.
    - private `IsCultureSettingChange`는 지운다.
  - **LZ5e5a2 설정 필드**(EditorBackend): `RegionAndLanguageSettings::editorLanguage`(String — `previewGameLanguage` 앞, UE 행 순서). `Edit`·`UserConfig`·`Category="Internationalization"`·`DisplayName="Editor Language"`·`ConsoleName="internationalization.editor_culture"`·`Options="rocks::editor::EditorCultureOptions::EditorLanguages"`. 기본값은 빈 값(OS 언어 → 원문 — 게임 설정과 같은 고르기). 사용자 층 Editor branch 파일에 저장된다.
    - 후보 클래스 `EditorCultureOptions`(공개 헤더 하나, `PreviewCultureOptions`와 같은 꼴 — `EditorLanguages()`·`SetSource`·`ClearSource`). 출처 struct는 `PreviewCultureSource`를 `CultureOptionsSource`로 이름을 바꿔 두 클래스가 같이 쓴다. 후보 칸(원문 언어 먼저, 출처 언어, 실패면 원문 하나)은 private 구현 하나를 나눈다(Error 로그의 목록 이름만 다르다).
    - 콘솔 이름 상수 `EditorCultureSettingName`은 EditorShellApi `EditorShell.h`에 둔다(호스트 Main은 EditorBackend를 링크하지 않는다). 필드 `ConsoleName`과 같은지는 시험이 본다.
  - **LZ5e5a3 호스트·셸**: Strata Main은 에디터 UI 서비스에 `cultureSettingName = EditorCultureSettingName`이다(처음 값도 `StartHostTextService`가 그 설정에서 읽는다 — 읽지 못하면 Error 뒤 텍스트 서비스 실패 종료 코드, 설정 등록은 모든 모듈의 `RegisterSettings`가 설정 시작 때 끝나 있다). Sandbox는 `setting`을 넘기지 않고 `CultureSettingName`으로 같은 규칙이다. 셸은 RunShell 동안 `EditorShellArgs::textService`의 `LocalizedCultures`를 `EditorCultureOptions` 출처로 건다(엔진 번역만 — UE `ELocalizationLoadFlags::Editor`). 미리보기 출처와 함께 거는 RAII 하나(`ShellCultureOptionSources`)다. 값을 바꾸면 셸 설정 sync 지점에서 바로 따른다(UE도 바로 적용한다).
  - **LZ5e5a4 확인**: 설정 패널 selfCheck가 같은 절에서 `editorLanguage` 행도 콤보이고(쓸 층이 없으면 꺼짐) 첫 후보가 원문 언어인지 본다. `RegionAndLanguage.ppm`을 다시 본다(두 행).
  - **시험**: 10장 "에디터 UI 언어(LZ5e5a)" 행.
- **LZ5e5b 구현 규칙**(2026-12-19 — 언어 표시 이름):
  - **UE 확인**(5.8):
    - `SCulturePicker.cpp` 31–60행 `GetCultureDisplayName`: `ActiveAndNativeCultureDisplayName`이면 지금 언어로 쓴 이름과 그 언어 자신의 이름이 다를 때 "{지금 언어 이름} [{자기 이름}]", 같으면 하나다. 에디터 언어·미리보기 게임 언어 칸이 모두 이 꼴이다(`InternationalizationSettingsModelDetails.cpp` 92·162·219행).
    - 이름은 ICU `Locale::getDisplayName`이다(`ICUCulture.cpp` 242–284행 — `GetDisplayName`은 지금 언어, `GetNativeName`은 자기 언어). ICU 표준 이름은 언어 이름 뒤에 "(문자 체계, 지역, 변형)"을 CLDR `localePattern`·`localeSeparator`로 붙인다. 방언 이름("British English")은 쓰지 않는다 → "English (United Kingdom)", "Chinese (Simplified)".
  - **LZ5e5b1 데이터·생성기**:
    - 표시 로캘 D는 생성기의 modern 로캘(coverageLevels가 modern인 언어의 `availableLocales` full — LZ4a와 같다) 가운데 지역 subtag가 없는 것이다(CLDR 49에서 119개, 비교형 키가 같은 것을 합쳐 표 109개). 지역 변형 로캘(`en-GB`·`pt-PT` 등)의 이름 차이는 넣지 않고 부모 사슬의 D를 쓴다(크기 — 아래).
    - vendoring: D와 그 상속 사슬의 로캘(`hi-Latn` → `en-IN` → `en-001`), root(`und` — 패턴만)의 `cldr-localenames-full/main/<로캘>/` `languages.json`·`scripts.json`·`territories.json`·`variants.json`·`localeDisplayNames.json`(있는 것만)과 `cldr-localenames-full/LICENSE`를 CldrData에 더한다(byte 그대로, 566개 약 7.5 MB, manifest 해시·라이선스 항목, `embeddedIn`에 TextCatalog). 생성기는 manifest의 로캘 목록이 고른 로캘과 정확히 같은지 본다.
    - 이름 집합(게임 언어 태그에 나올 코드):
      - 언어는 `availableLocales` full의 언어 253개와 und(254개)다.
      - 문자 체계는 `availableLocales` full에 나온 것과 그 언어들의 likely 문자 체계(39개)다.
      - 지역은 en `territories`의 모든 코드(295개 — UE ICU처럼 `en-AQ`도 "English (Antarctica)")다.
      - 변형은 `availableLocales` full에 나온 3개(polyton·tarask·valencia)다.
      - 집합 밖 코드(라틴어 `la`, 문자 체계 `Zsye`)는 코드 그대로다 — UE(ICU 전체 데이터)는 이름을 쓴다. 차이는 받아들인다(전체 en 언어 약 700개는 테이블이 몇 MB 늘어난다).
      - `-alt-…` 이름은 쓰지 않는다. 문자 체계는 `-alt-stand-alone`이 아닌 이름이다(ICU `uloc_getDisplayName`이 문맥 이름 `Scripts`를 쓴다 — en Hans는 "Simplified").
    - 패턴 계약: `localePattern`은 {0} 하나가 {1} 하나보다 앞이다. `localeSeparator`는 "{0}…{1}" 꼴이고 가운데 조각만 싣는다(ICU도 {0} 앞·{1} 뒤를 버린다). 어기면 생성 실패다.
    - D의 파일에 이름이 없으면 생성기가 CLDR 상속(parentLocales, subtag 떼기, root)으로 풀어 넣는다. root까지 없으면 코드 그대로다(UTS #35 — 이름이 없는 부분은 코드).
    - 생성기 `CldrTables`가 `Engine/Source/Runtime/TextCatalog/Private/CldrNames.generated.h`도 만든다. 명령(`cldr-tables --write`)과 정책 검사(`cldr-tables`)는 같다. 로캘마다 이름 글자 blob 하나와 코드 순 offset이다.
    - 두는 곳은 TextCatalog(엔진 runtime)이다. Core Localization에는 두지 않는다(Core는 가볍게, 표가 크다). 크기(LZ5e5b1 측정): 로캘 110개(root 포함) × 칸 593개 = 65,230칸(칸마다 4 byte, 약 261 KB)과 이름 글자 약 1.03 MB(로캘 안 같은 이름은 한 번 — 가장 큰 로캘 16.4 KB, uint16 offset 상한 64 KB를 넘으면 생성 실패)로 모두 약 1.29 MB다. 생성 헤더는 약 4.0 MB(UTF-8 8진 escape)다. 원본 판·생성기 판·원본 해시 묶음(이름 순 "경로 해시" 줄의 SHA-256)을 머리에 적는다.
  - **LZ5e5b2 API**(TextCatalog 공개 헤더 `TextCatalog/CultureNames.h`):
    - `Result<String> CultureDisplayName(const CultureTag& culture, const CultureTag& displayCulture)`: culture의 이름을 displayCulture의 언어로 쓴다.
      - 표시 로캘: displayCulture에 변형이 있으면 먼저 그 비교형(`el-polyton` → `el-Grek-polyton`)을 찾는다(사슬은 변형을 지역보다 먼저 떼어 변형 로캘 키에 닿지 않는다). 그다음 부모 사슬(`BuildCultureChain`)에서 테이블에 있는 첫 D다. 없으면 root(코드)다. ICU는 root 전에 기본 로캘(UE는 지금 언어)을 거친다 — 우리는 거치지 않는다(결과가 호출 맥락에 따라 달라지지 않게).
      - 조합(ICU `uloc_getDisplayName`과 같다): 언어 이름(언어 subtag만) 뒤에 나머지 subtag 이름(문자 체계·지역·변형 순, 구분자 가운데 조각으로 이음)을 `localePattern`의 {1}로 붙인다. subtag가 언어뿐이면 언어 이름만이다.
      - 나머지 이름 속 괄호는 대괄호다: 패턴에 U+FF08(전각 여는 괄호)이 있으면 전각 `（）`→`［］`, 없으면 ASCII `()`→`[]`. 언어 이름은 그대로다. 예: en-MM → "English (Myanmar [Burma])", zh로 fr-CD → "法语（刚果［金］）".
      - 변형이 여럿이면 하나씩 이름을 찾아 잇는다(`ca-ES-polyton-valencia` → "Catalan (Spain, Polytonic, Valencian)"). ICU는 여러 변형을 한 키(`POLYTON_VALENCIA`)로 찾아 없으면 코드를 쓴다 — 차이는 받아들인다(게임 언어 태그에 변형 둘은 드물고 우리 쪽이 읽기 좋다).
    - `Result<String> CultureNativeName(const CultureTag& culture)`: `CultureDisplayName(culture, culture)`다.
    - 반환 문자열은 문구 allocator(`TextAllocator`)다. 오류: 빈 태그·pseudo 언어(8.5절 — CLDR 언어가 아니다) InvalidArgument, `CultureMatchForm`·`BuildCultureChain`의 Unsupported 밖 오류(CapacityExceeded), 생성 테이블의 패턴이 깨짐 CorruptData, 할당·복사 실패(String 오류 그대로).
  - **LZ5e5b3 필드 값 칸 customization**(Inspector — UE `InternationalizationSettingsModelDetails`가 두 언어 칸을 `SCulturePicker`로 그리는 details customization):
    - 범용 `Options` 표시 글자(후보 함수가 값과 글자 쌍을 돌려주기)는 하지 않는다: 리플렉션 결과 형식(`Array<struct>`)·MetaCompiler·ObjectRuntime `CallEditOptions`를 함께 바꿔야 하고, UE도 culture 칸만 customization으로 그린다.
    - `InspectorValueEditors::RegisterField(필드 ID, 주인 이름, 공장)`: 필드 하나의 값 칸 공장이다(UE IDetailCustomization의 그 속성 몫). 열쇠는 필드의 안정 ID(`FieldSchema::id` — 전역에서 유일하고 상속 필드도 같은 ID라 UE가 파생 클래스에도 customization을 쓰는 것과 같다)다. 찾기 순서는 필드 공장 → struct TypeId 공장 → 값 종류 공장이다. 필드 공장은 그 필드 자신의 행(값·struct·Optional — Optional은 안쪽 칸 공장)에만 쓰고 컨테이너 원소 행에는 쓰지 않는다. 후보 함수(Options) 콤보보다 앞이다. 같은 필드 두 번은 AlreadyRegistered, 빈 ID는 InvalidArgument, `UnregisterOwner`가 함께 지운다. `FindField(필드 ID)`가 그 공장(없으면 null)이다.
    - Inspector 공개 도우미 `MakeLabeledOptionsCell(args, labeler)`(지금 서명은 아래 LZ19b): LZ5e3 후보 콤보와 같은 칸(검색 콤보·후보는 펼칠 때마다 다시 읽음·지금 값이 후보 밖이면 맨 앞·읽기 전용은 꺼짐·여러 값은 고름 없음)에 항목 글자만 labeler(`Delegate<Result<void>(StringView 값, String& 글자)>`)가 준 글자로 보인다. 저장 값은 값이다. 글자는 항목을 지을 때마다(칸 만들기·펼침·다시 보이기) 다시 짓는다. 에디터 UI 언어가 바뀌면 InspectorView가 다음 프레임에 다시 읽어(호스트 문맥 언어가 지난번과 다를 때 — `ApplyTextContext`) 새 글자다(UE `SCulturePickerCombo`는 글자가 속성이라 매 프레임 다시 계산한다). 검색은 보이는 글자만 본다 — UE `SCulturePicker`는 태그·표시 이름·자기 이름 셋을 모두 거르고 행 툴팁에 태그를 보인다. 우리 글자에는 두 이름이 다 있어 태그("pt-BR")로 찾는 것만 빠진다. `SearchableComboBox`에 항목별 검색 보조 키·툴팁이 생기면 값을 넣는다(후속 — UI 툴킷 몫). labeler 실패는 칸마다 Warning 한 번 뒤 그 값 그대로(OutOfMemory는 칸 실패), 빈 labeler는 InvalidArgument, String·Name 행이 아니면 TypeMismatch다. 고른 항목은 번호로 값을 찾고, 콤보가 보이는 글자와 지금 항목 글자가 다르면(항목 바꾸기 실패로 남은 이전 항목) 쓰지 않고 Warning이다.
  - **LZ5e5b4 언어 칸**:
    - SettingsEditor 모듈이 `RegionAndLanguageSettings::editorLanguage`·`previewGameLanguage`에 필드 공장을 등록한다(주인 이름 "SettingsEditor.LanguageCells" — Startup에서 등록, Shutdown에서 패널을 놓은 뒤 지운다). UE도 설정 화면 모듈(InternationalizationSettings)이 customization을 등록한다. EditorFramework는 Inspector에 의존하지 않고 SettingsEditor는 Inspector·EditorBackend에 이미 의존한다(이름 짓기에 TextCatalog를 더한다). 필드 ID는 `GeneratedType<RegionAndLanguageSettings>`의 필드에서 실효 이름(`EffectiveToolName`)으로 찾는다. 필드마다 따로 등록하고, 찾지 못하거나 등록하지 못한 필드는 Warning 뒤 그 칸만 기본 후보 콤보다. 주인 이름은 "SettingsEditor.LanguageCells"다(모듈의 다른 등록과 섞이지 않는다). 수명: 공장과 칸의 labeler는 SettingsEditor 코드다. 두 필드는 설정 패널(모듈 lease로 등록 — 셸은 등록을 놓을 때 패널 내용을 먼저 닫는다)의 Inspector 보기에만 보이고, Shutdown은 패널 등록을 놓은 뒤 공장을 지우므로 칸이 모듈 코드보다 먼저 사라진다. 다른 보기에 이 필드를 보이면 그 보기도 모듈 lease를 쥐어야 한다.
    - 후보는 지금처럼 각 후보 함수(`EditorLanguages`·`PreviewGameLanguages`)이고 글자는 UE `ActiveAndNativeCultureDisplayName` 꼴이다: 지금 에디터 UI 언어로 쓴 이름과 자기 이름이 다르면 "{이름} [{자기 이름}]", 같으면 하나다. 지금 UI 언어는 기본 텍스트 공급자(`DefaultTextContextProvider` — Strata는 UI TextService를 설치한다, Application도 이것으로 Loc를 푼다)의 문맥 언어이고 공급자가 없으면 원문 언어(en)다. 글자는 칸을 짓거나 다시 보일 때마다 다시 짓는다. 목록은 평평해서 모든 항목이 UE `bIsRootItem` 조건(뿌리 항목만 두 이름)을 만족한다고 본다. 닫힌 콤보 머리 글자도 UE처럼 표시 이름 하나("Korean")다(LZ19b). 순서는 UE가 표시 이름 순이고 우리는 LZ5e 결정대로 원문 언어 다음 태그 순이다.
    - 지금 UI 언어가 pseudo(8.5절)면 이름은 원문 언어(en)로 짓는다(pseudo는 CLDR 언어가 아니다 — 글자는 pseudo 변환 없이 보인다).
    - 이름 짓기에 실패한 후보는 Warning 하나 뒤 태그 그대로 보인다(그 칸만 — 다른 후보는 이름). 설정 패널 selfCheck가 두 콤보에 원문 언어(en) 후보의 글자(지금 UI 언어로 지은 것 — en UI면 "English")가 있는지 본다.
  - **시험**: 10장 "언어 표시 이름(LZ5e5b)" 행.
- **LZ5e5c 구현 규칙**(2026-12-20 — 빈 값 "None" 고르기 — UE `SCulturePicker`의 `CanSelectNone`):
  - UE 근거: `SCulturePicker`는 `CanSelectNone`이면 목록 맨 앞에 culture 없는 항목을 더하고, 그 행과 culture 없는 콤보 머리 글자는 `LOCTEXT("None", "None")`이다. `InternationalizationSettingsModelDetails`는 미리보기 게임 언어 고르기에만 `.CanSelectNone(true)`를 준다. 에디터 언어 콤보에는 없다.
  - `MakeLabeledOptionsCell(args, labeler, empty)`(지금 서명은 아래 LZ19b): 세 번째 인자 `InspectorEmptyOption`(`Hidden`·`Offered`)은 명시 인자다(기본 인자 없음 — 쓰는 곳이 고른다). `Offered`면 빈 값 항목이 늘 맨 앞이다(UE도 None은 늘 맨 앞). 후보 속 빈 값은 건너뛴다(빈 값 항목 하나). 순서는 빈 값 항목 → 후보 밖의 지금 값 → 후보다. 빈 값은 후보 밖 값이 아니다.
  - 빈 값 항목 글자는 Inspector가 준다: `Inspector.Combo.None`("None" — 클래스·struct 고르기 콤보의 비우기 항목과 같은 키)을 기본 텍스트 공급자(`DefaultTextContextProvider`, 없으면 원문 언어 문맥)로 푼다. labeler는 빈 값에 부르지 않는다. 풀지 못하면 칸마다 Warning 한 번 뒤 원문 패턴이다(OutOfMemory는 칸 실패). 다시 보이기·펼침마다 다시 푼다(UI 언어가 바뀌면 새 글자).
  - 지금 값이 비면 빈 값 항목을 고른다. `Hidden`이면 지금처럼 고름 없음이다. 여러 대상의 값이 다르면 빈 값 항목이 있어도 고름 없음이다(고르면 모두에 빈 값). 행 값을 읽지 못하면 고름 없음이고 칸마다 Warning 한 번이다(빈 값 항목을 고른 것처럼 보이지 않게 — 조용한 대체 금지).
  - 빈 값 항목을 고르면 빈 값을 쓴다: String 행은 빈 문자열, Name 행은 None Name이다(`MakeName`을 거치지 않는다).
  - SettingsEditor: `previewGameLanguage`는 `Offered`(빈 값 = 원문 언어), `editorLanguage`는 `Hidden`이다(빈 값 = OS UI 언어, 그다음 원문 언어 — UE도 이 콤보에 None 항목이 없다). 필드마다 공장이 다르다. 빈 에디터 언어의 콤보 머리 글자는 지금 쓰는 언어의 이름이다(LZ10d). None 항목은 UE처럼 검색 필터 밖이라 늘 보인다(LZ19b).
  - 시험: 10장 "빈 값 None 고르기(LZ5e5c)" 행.
- **LZ19b 구현 규칙**(2026-12-27 — 콤보 머리 글자와 고정 항목 — UE `SCulturePickerCombo`):
  - UE 근거: 콤보 단추는 `GetCultureDisplayName(…, bIsRootItem=false)`라 표시 이름 하나이고, `SCulturePicker::RebuildEntries`는 None 항목을 거르기 전에 넣는다.
  - ToolElements `SearchableComboBox`: 항목마다 머리 글자(`headers` — 비면 항목 이름)와 맨 앞 고정 항목 수(`pinned`)를 받는다(`SearchableComboItems`). 고정 항목은 검색 글자와 무관하게 보인다. 검색 글자를 치면 강조는 글자에 맞는 첫 항목이고(고정 항목도 맞으면 그것), 맞는 항목이 없으면 강조가 없어 Enter가 아무것도 고르지 않는다(None을 뜻하지 않게 고르지 않는다). 공백뿐인 검색은 빈 검색과 같아 강조가 고른 항목에 남는다. 검색은 항목 이름만 본다.
  - UiFramework `ComboBox::SetHighlighted(번호)`: 펼친 목록의 강조를 코드가 정한다.
  - Inspector `MakeLabeledOptionsCell`: labeler 대신 `InspectorOptionLabels{item, header}`를 받는다. `header`가 비면 항목 글자가 머리 글자다. `Hidden`의 빈 값 머리도 `header`가 준다. `Offered`의 빈 값 항목은 고정 항목이고 머리도 "None"이다.
  - SettingsEditor: 세 언어 칸의 머리는 지금 UI 언어로 쓴 이름 하나다(`LanguageHeaderLabel` — pseudo UI 언어면 원문 언어로).
  - 시험: 10장 "콤보 머리 글자와 고정 항목(LZ19b)" 행.

### 8.5 pseudo 언어

- 언어 이름 `pseudo`(UE LEET 자리, 표준 pseudo 태그 `en-XA`도 같은 뜻으로 받는다). 출시 빌드에는 없다(`IsReleaseBuild`이면 `Unsupported`).
- catalog 없이 해석 때 바꾼다: Localized·코드 문구의 원문에서 영문자를 모양이 비슷한 악센트 글자로 바꾸고(C→Ç, e→é, a→à, o→ö, u→ü, n→ñ, i→ï, y→ý), 앞뒤에 `[`·`]`를 붙이고, `]` 앞에 원문 길이의 30%(`PseudoExpansionPercent`)만큼 `!`를 채운다(처음 계획한 `~`는 md4c 취소선과 짝지어져 LZ3g에서 `!`로 바꿈 — 아래).
- 바꾸지 않는 것: 서식 인자 자리와 문법 문자, 리치 텍스트 태그와 Markdown 문법 문자(UiToolkit 27장 — 태그가 깨지지 않게), Invariant 문구와 `FromValue` 값.
- 확인하는 것: 대괄호 없이 보이는 글자는 번역 경로를 거치지 않은 문자열이다. 잘린 대괄호는 레이아웃 넘침이다(LR11).
- 서식 규칙은 원문 언어 규칙을 쓴다.

LZ3g 구현 규칙:

- **태그.** Localization `IsPseudoCulture(const CultureTag&)`는 정규화 표기가 `pseudo` 또는 `en-XA`이면 참이다. `CultureTag::Parse`는 둘 다 받는다(`pseudo`는 5–8 글자 언어). CLDR 표에는 `pseudo`가 없으므로 확장형·사슬·폴더 고르기를 부르기 전에 이 함수로 가른다.
- **문맥.** `TextContextSnapshot::Create`는 culture가 pseudo면 pseudo 문맥을 만든다: 사슬이 비어 있어야 하고(아니면 InvalidArgument — pseudo는 catalog를 읽지 않는다), 출시 빌드(`IsReleaseBuild`)는 Unsupported다(UE `ENABLE_LOC_TESTING` — LD9). 관찰자는 붙여도 불리지 않는다(빈 사슬). `TextContextSnapshot::IsPseudo()`가 참이고 `Culture()`는 요청한 표기(`pseudo` 또는 `en-XA`)다. 글꼴 언어는 그 표기를 그대로 받는다(culture 지정 보조 typeface가 맞지 않아 일반 구간 — 라틴 악센트 글자는 기본 글꼴에 있다).
- **TextService.** `SetCulture`는 pseudo 태그면 폴더를 찾지 않고 빈 사슬의 pseudo 문맥을 게시한다(출시 빌드 Unsupported — 문맥이 거부). 번역 누락 진단은 붙이지 않고(원문 언어처럼), 감시 관련 판정의 언어 목록은 비운다(원문 폴더 변경은 늘 관련이라 다시 게시해도 같은 결과). 처음 언어 고르기(`ApplyStartupCulture`)는 CLDR 표 확인 전에 pseudo를 가르고, 출시 빌드의 pseudo는 "쓸 수 없는 언어"(설정이면 Warning, OS 목록이면 Info 뒤 다음 — 명령줄이면 시작 실패, 다른 언어와 같은 규칙)다. 개발 빌드에서 OS 목록의 `en-XA`(Android 개발자 옵션의 pseudo 언어)는 그대로 고른다(그 옵션을 켠 사람은 pseudo를 보려는 것이다). 설정 따르기·미리보기 언어도 `SetCulture`를 거치므로 그대로 받는다.
- **어디를 바꾸나.** Localized 노드(코드·에셋 문구)마다 해석한 결과 하나가 단위다: 서식 문구면 고른 글자 조각(`OnLiteral`)만 바꾸고 인자 값·숫자·`#`·조사는 그대로 넣는다. 서식이 아닌 Localized와 문법이 틀린 데이터 문구(원문 그대로 보이는 경우)는 글자 전체를 같은 규칙으로 바꾼다. Format의 pattern이 Localized면 그 pattern이 단위이고 Invariant pattern은 바꾸지 않는다. 인자로 들어간 Localized는 따로 단위라 대괄호가 중첩된다(`Saved {File}`에 File = `Loc("File")`이면 `[Sàvéd [Fïlé!!]!!!!]` — UE LEET와 같다). select 인자의 selector를 고르려 푸는 인자 글은 바꾸지 않는다(바꾸면 case가 맞지 않는다).
- **글자 표.** ASCII 영문자 `A a C c E e I i N n O o U u Y y`만 `À à Ç ç É é Ï ï Ñ ñ Ö ö Ü ü Ý ý`로 바꾼다(그 밖의 글자·숫자·기호·비ASCII는 그대로 — Markdown 문법 문자는 모두 기호라 그대로다). 이 글자들은 기본 글꼴의 Latin-1 구간이다.
- **건너뛰는 구간(글자 그대로).** 조각 경계를 넘어 상태를 잇는다(`<a href="{Url}">`처럼 인자가 태그 안에 있어도).
  - 리치 텍스트 태그: `<` 다음이 `[A-Za-z0-9_/]`이거나 `<`가 조각 끝(다음이 인자 자리일 수 있다 — `<{Style} …>`)이면 `>`까지(큰따옴표 안의 `>`는 건너뜀). `<-`·`<.`(화살표·줄임)는 태그로 보지 않는다. `>`가 끝까지 없으면 나머지가 그대로다(보수적 — 대괄호는 붙는다). Markdown 자동 링크 `<https://…>`도 여기 걸린다.
  - 코드 펜스 줄: 줄 머리(문구 처음이나 `\n` 뒤)에서 앞 공백 3칸 이하 뒤 ```` ``` ```` 또는 `~~~`로 시작하면 그 줄 끝까지(언어 이름 ```` ```cpp ````의 `cpp`는 문법이다 — 한 줄 레이블 `~~~ Wave`도 그대로가 되는 것은 보수적 한계). 코드 블록 안의 글은 바꾼다.
  - 엔티티: `&` 다음 `[A-Za-z0-9#]+;`(같은 조각 안 — `&amp;`·`&quot;`·`&#x41;`).
  - 링크 주소: `](` 다음 `)`·공백·줄바꿈까지.
  - 앞 글자(`](`의 `]`, URL 단어 경계)는 인자 값을 넣은 뒤면 그 값의 마지막 글자다.
  - URL: 영숫자가 아닌 글자 뒤(또는 처음)에서 `http://`·`https://`·`www.`·`mailto:`로 시작하면 공백·줄바꿈·`<`·`>`·`)`까지(md4c permissive 자동 링크가 주소를 그대로 잡게).
- **대괄호와 채움.** 결과 앞에 `[`, 끝에 `!`를 `ceil(원문 코드포인트 수 × PseudoExpansionPercent / 100)`개와 `]`를 붙인다(`[Sàvé!!]` — 채움이 대괄호 안이라 잘린 `]`가 늘어난 길이의 넘침을 보인다. `~`는 같은 문단의 두 문구 채움이 md4c 취소선 짝이 되므로 쓰지 않는다 — `!`는 `![` 꼴이 아니면 Markdown·리치 텍스트 문법이 아니다)(`PseudoExpansionPercent` = 30, 원문은 그 노드의 원문 — 번역이 없으므로 서식 자리 포함 그대로 센다). 빈 원문은 빈 결과다(빈 레이블을 채우지 않는다). Markdown이 깨지지 않게:
  - 아래의 줄 나누기(빈 줄 추가)는 여러 줄 문구에만 한다(한 줄 문구는 표·setext 제목이 될 수 없어 레이아웃이 바뀌지 않게 — `| Pause` 같은 레이블).
  - 여러 줄 문구의 첫 줄이 글을 붙일 수 없는 줄(코드 펜스, 구분선 — 공백 밖이 모두 같은 `-`·`*`·`_`·`=`)이면 `[`를 빈 줄 앞 문단으로 둔다(`[\n\n` + 문구).
  - `[`는 첫 줄 머리의 블록 표지 뒤에 넣는다: 앞 공백·탭, 그다음 되풀이되는 `#`(1–6)+공백, `>`(+공백), `-`·`*`·`+`+공백, 숫자(1–9자리)+`.`·`)`+공백, `[ ]`·`[x]`·`[X]`+공백, 첫 `|`(표 머리 칸 수를 바꾸지 않게).
  - `!…]`는 끝 줄바꿈(`\n`·`\r\n`) 앞에 넣는다. 여러 줄 문구의 마지막 줄이 코드 펜스(앞 공백 3칸 이하 뒤 ```` ``` ```` 또는 `~~~`), 구분선·setext 밑줄(공백 밖이 모두 같은 `-`·`*`·`_`·`=`), 표 행(앞뒤 공백을 뗀 줄이 `|`로 시작하거나 끝남)이면 빈 줄 뒤 새 문단으로 넣는다(`\n\n!…]` — 닫는 펜스 줄에 글자가 붙으면 펜스가 닫히지 않고, 밑줄에 붙으면 제목이 문단이 되며, 표 행 끝에 붙으면 남는 칸이라 버려지고, 바로 다음 줄은 표 행이 된다).
  - 버퍼에 모은 변환 결과는 코드포인트 경계에서만 내보낸다(한 글자의 byte가 나뉘면 UTF-8 검사가 해석 전체를 실패시킨다).
- **한도.** 바꾼 글자는 2–3 byte이므로 출력 한도·work는 바꾼 결과로 센다(서식 해석 한도 그대로 — 넘치면 CapacityExceeded).
- **갤러리 확인(LZ3k3a, 2026-12-15).** UiDemo `--snapshot --culture=pseudo`로 갤러리·대화상자·알림·창 테두리 21장을 찍어 직접 보았다.
  - 대괄호가 붙음(번역 경로를 거침): 툴바·명령 표(분류·명령 이름·새 단축키 칸)·검색 칸·대화상자 문구와 단추·알림(제목·본문·링크·단추)·차트 제목과 범례·Lists 열 머리·변환 입력 축 이름·출력 로그 검색과 콘솔 입력·배열 요소 수·Game UI의 엔진 견본 글자. 잘린 대괄호(넘침)는 없었다.
  - 대괄호 없음 — 번역하지 않는 것으로 정함:
    - UiDemo 자신의 견본 글자(2.3절 "UI 견본 프로그램" 행): 행 제목과 API 설명 줄, 견본 데이터(목록 항목·색 이름·글꼴 견본·버튼 이름 등), 갤러리 탭 이름, Project Settings 견본 자료와 안내, 스냅샷 파일 이름. 기준은 "엔진 부품의 현지화 경로를 보이는 글자인가"다 — 그런 견본(예: 대화상자·툴바·알림·명령 표·차트 제목과 범례·Lists 열 머리·변환 축 이름)은 `Loc`로 두고, 나머지는 고정 글자면 `Invariant`, 실행 중 값이면 `Text::FromValue`다.
    - 출력 로그 줄: 로그 메시지는 영어 진단(값 — 2.3절 로그 행)이다.
    - 단위 기호(차트 축 `ms`·`s`·`µs`, 각도 `°`): 2.3절 "단위 기호 → Invariant"이고, UE 5.8 `FUnitConversion` 표시 문자열(`UnitConversion.cpp` 131–165행 TCHAR 표)도 번역하지 않는다. 숫자 서식은 LZ4다.
  - 대괄호 없음 — 고침:
    - 단축키 글자(명령 표·메뉴·툴팁의 `Ctrl+Y` — UiCore `FormatKeyChord`가 String에 내부 이름을 씀): UE 5.8은 수정키 이름(`InputChord.cpp` `LOCTEXT("KeyName_Control", "Ctrl")` 등)과 키 표시 이름(`FKey::GetDisplayName` — `EKeys` 표의 LOCTEXT)을 현지화한다 → LZ3k3b.
    - 창 테두리 스냅샷의 제목(`Message` — UiDemo `MakeSnapshotChrome`이 StringView 제목을 글꼴로 바로 찍음): 실제 창처럼 대화상자 제목 Text를 묶은 레이블로 그린다(LZ3k3a).
  - 후속(형식만 — 화면은 같음): UiDemo가 고정 탭 이름을 `Text::FromValue`로 감싼 자리(`DemoProjectSettingsWindow.cpp`의 ProjectSettingsTab, `MainMenu.cpp`의 TopLevelTabs 원소)는 `Invariant`가 맞다(키 보기에서 값과 고정 글자가 다르게 보인다). LP3 검사는 다른 파일의 상수·배열 원소를 잡지 못한다. 탭 표시 이름 API(DockManager가 id를 이름으로 보이는 baseline 항목)가 Text로 바뀔 때 함께 고친다. 게임 쪽 키 표시(InputActions)는 LZ3k3b의 키 표시 이름을 쓰게 하는 것이 후속이다(UE도 같은 `FKey` 표시 이름).

LZ3k3b 구현 규칙(단축키 글자 — UE 5.8 `FInputChord::GetInputText`·`GetModifierText`, `EKeys` 표시 이름):

- **API(UiCore `KeyChord.h`).**
  - `Result<Text> KeyChordText(const KeyChord& chord)`: `Loc("KeyChord.Format", "{Modifiers}{Key}")`에 수정키 글자와 키 표시 이름을 넣은 Format이다(UE `InputText`). 빈 단축키(`KeyChord{}`)는 빈 값 Text(`IsEmpty` 참 — Format 인자로 넣어도 된다)다. `IsValid`가 아니면(수정키만 있는 단축키 포함) InvalidArgument다. 문구 allocator 실패는 Fatal이라 다른 오류는 없다.
  - `Text KeyChordModifierText(const KeyChord& chord)`(실패 없음): 눌린 수정키마다 이름과 구분자(`Loc("KeyChord.Appender", "+")`)를 `Loc("KeyChord.Modifiers", "{Mod1}{Appender1}{Mod2}{Appender2}{Mod3}{Appender3}{Mod4}{Appender4}")`에 차례로 넣는다(UE `FourModifiers` — 빈 자리는 빈 Text). 키를 누르기 전 단축키 편집 상자(`Ctrl+Shift+`)도 이것을 쓴다. 키·버튼은 보지 않는다. 눌린 수정키가 없으면 빈 값 Text다. UE와 차이(개선): UE `GetModifierText`는 키가 없으면 구분자를 비워 `SChordEditor`가 `CtrlShift`를 보이지만, Rocks는 구분자를 늘 뒤에 붙여 다음 키가 올 자리를 보인다.
  - `Text KeyDisplayName(input::Key)`, `Text MouseButtonDisplayName(input::MouseButton)`, `Text GamepadButtonDisplayName(input::GamepadButton)`: 표시 이름이다(UE 긴 이름 `bLongDisplayName = true`, 메뉴·툴팁이 쓰는 꼴). None·Count·범위 밖은 계약 위반 Fatal이다.
  - 수정키 자체를 키로 둔 단축키(`{key = LeftShift, control}` — 키 선택기·설정 파일로만 생긴다)는 `Ctrl+Left Shift`다. UE와 차이(개선): UE `GetKeyText`는 수정키면 빈 글자라 `Ctrl+`로 보인다.
  - `FormatKeyChord(chord, String&)`는 지운다(하위 호환 없음). `KeyChord::InputName`·`FromInputName`은 설정 파일 식별자로 남고 표시에는 쓰지 않는다.
- **수정키 순서와 이름.** UE 순서 Ctrl·Cmd·Alt·Shift를 따른다(Rocks `super`가 Cmd 자리 — 지금의 Ctrl·Alt·Shift·Super 순서와 `KeyChord.h` 주석의 "UE 순서"를 바로잡는다). 이름: control `Loc("KeyChord.Control", "Ctrl")`, super `Loc("KeyChord.Command", "Cmd")`(UE `KeyName_Command` — Windows에서도 Cmd), alt `Loc("KeyChord.Alt", "Alt")`(Mac은 `Loc("KeyChord.Option", "Option")` — UE `KeyName_Option`), shift `Loc("KeyChord.Shift", "Shift")`. Rocks는 UE와 달리 Mac에서 control·super 깃발을 바꾸지 않으므로(super가 Command 키) 실제 키 이름을 보인다. Mac에서 Command 묶음이 없는 Ctrl 단축키를 ⌘로도 부르는 것(UiFramework `Commands.cpp` 폴백)의 표시, 그리고 UE가 Mac에서 BackSpace를 `Delete`·Delete를 `Fn+Delete`로 부르는 것(InputCoreTypes.cpp 568–569행 — Rocks는 지금 모든 플랫폼에서 `Backspace`·`Delete`)은 Mac 확인 단계에서 정한다(지금 Mac 미빌드).
- **키 표시 이름 표(원문 — UE `EKeys` 긴 이름, 키 `KeyChord.Key.<Rocks 이름>`).** 글자 `A`–`Z`와 숫자 `Digit0`–`Digit9`, 억음 `Grave`(`` ` ``)는 UE처럼 값(모든 언어에서 같은 글자 — `Invariant`)이다. 그 밖은 `Loc`다: `F1`–`F12`(`F1`…), Escape `Escape`, Enter `Enter`, Tab `Tab`, Backspace `Backspace`, Space `Space Bar`, Insert `Insert`, Delete `Delete`, Home `Home`, End `End`, PageUp `Page Up`, PageDown `Page Down`, Left·Right·Up·Down `Left`·`Right`·`Up`·`Down`, LeftShift `Left Shift`, RightShift `Right Shift`, LeftControl `Left Ctrl`, RightControl `Right Ctrl`, LeftAlt `Left Alt`, RightAlt `Right Alt`, LeftSuper `Left Cmd`, RightSuper `Right Cmd`, Minus `Hyphen`, Equals `Equals`, LeftBracket `Left Bracket`, RightBracket `Right Bracket`, Backslash `Backslash`, Semicolon `Semicolon`, Apostrophe `Apostrophe`, Comma `Comma`, Period `Period`, Slash `Slash`, CapsLock `Caps Lock`, Numpad0–9 `Num 0`…`Num 9`, NumpadAdd `Num +`, NumpadSubtract `Num -`, NumpadMultiply `Num *`, NumpadDivide `Num /`, NumpadDecimal `Num .`, NumpadEnter `Num Enter`(UE에 없는 Rocks 키), Back `Android Back`(UE `EKeys::Android_Back` 표시 이름), Pause `Pause`. 마우스(`KeyChord.Mouse.<이름>`): `Left Mouse Button`·`Right Mouse Button`·`Middle Mouse Button`·`Thumb Mouse Button`·`Thumb Mouse Button 2`. 패드(`KeyChord.Gamepad.<이름>` — UE 일반 표지 `EConsoleForGamepadLabels::None`): South `Gamepad Face Button Bottom`, East `…Right`, West `…Left`, North `…Top`, LeftShoulder `Gamepad Left Shoulder`, RightShoulder `Gamepad Right Shoulder`, Back `Gamepad Special Left`, Start `Gamepad Special Right`, LeftThumb `Gamepad Left Thumbstick Button`, RightThumb `Gamepad Right Thumbstick Button`, DPadUp·Down·Left·Right `Gamepad D-pad Up`…. 그래서 예전 내부 이름 글자(`Digit0`·`NumpadEnter`·`GamepadSouth`)와 달라진다 — 같은 꼴은 `Ctrl+Shift+S` 같은 글자 키뿐이다.
- **호출처는 Text를 받는다.** 메뉴 단축키 칸(`MenuBuilder` — `MenuRow::KeybindingText`는 묶인 Text의 사본이고 확인 코드는 `IsIdentical`로 비교), 툴바 툴팁(단축키를 `Loc` 패턴으로 붙임), 명령 표 이름 툴팁의 기본 단축키, 단축키 편집 상자(누르고 있는 수정키·대기 단축키·충돌 문구, 접근 글자도 Text), 키 선택기 캡션(콜백이 `const Text&`를 받아 레이블에 묶는다 — UiWidget `AttachControlCaption`도 같다). 키 선택기의 선택 중·빈 글자는 UE `SInputKeySelector` 기본값처럼 `Loc("InputKeySelector.Selecting", "...")`·`Loc("InputKeySelector.Empty", "Empty")`다(예전 값 `None`은 UE 문구 `Empty`로 바꾼다). 묶인 레이블로 그려 창 언어를 따른다.
- **명령 표 검색.** 단축키 칸 검색은 표의 호스트 문맥으로 푼 보이는 글자와 맞춘다(3.2절 — 검색 색인용 풀기). 내부 이름은 맞추지 않는다(보이는 글자만 찾는다).
- **허용 목록.** `FormatKeyChord`·`out` 항목을 지우고, `MenuRow::KeybindingText`는 Text가 되므로 항목을 지운다. `KeyChord::InputName`·`FromInputName`은 "identifier(설정 파일 이름)"로 다시 분류한다.
- **시험이 비교하는 것.** 메뉴 단축키 칸을 보는 시험·self-test(ToolElements `MenuBarTests`, Editor `GraphCanvasArrangeTests`·`GraphCanvasEditTests`, LevelEditor `OutlinerViewAssetOptionsSelfTest`·`OutlinerViewSelectSelfTest`)는 칸의 Text를 같은 단축키의 `KeyChordText`와 `IsIdentical`로 비교한다(언어와 무관 — 글자는 `KeyChordTextTests`가 본다). 화면 글자를 보는 시험(툴팁·명령 표·편집 상자)은 원문 문맥 글자와 비교한다.
- **명령 표 검색 비용.** 검색할 때마다 명령마다 `KeyChordText` 둘을 만들어 푼다(다시 짓기 한 번에 명령당 한 번). 바인딩은 문맥 변경 없이도 바뀌므로 풀린 글자를 행에 캐시하지 않는다.

### 8.6 서버

- 서버도 CLDR 표가 있으므로 서식은 돈다. 하지만 서버는 화면이 없어 언어를 고르지 않는다. 전용 서버 부트(`DedicatedServerHost` — BuildTargets BS7c)는 `TextService` 없이 원문 문맥 공급자 `SourceTextContextProvider`만 설치한다.
- **서버가 클라이언트에 보내는 조합 문구**: 이력째 보낸다(4.9절 "LZ7 구현 규칙"). 서버는 `Text::Format(Loc("Game.Joined", "{Player} joined"), …)`을 그대로 `Text` 속성·RPC 인자에 두고, 클라이언트는 받은 이력을 자기 언어로 푼다. 복제 codec은 wire Text와 같은 형태를 쓰거나 `WriteTextHistory`를 직접 부르고, 받는 쪽은 `Localization/ReceivedText.h`로 읽는다(상대가 지어낸 키를 알림에 남기지 않는다 — 4.9절 LZ7c, 네트워킹 6.3절). 푼 글자(UTF-8)로 보내지 않는다 — 서버 언어의 글자가 클라이언트에 보인다. 받은 byte의 한도는 네트워킹이 더 좁힌다(형식 한도는 1 MiB다).
- 서버 로그는 영어 문자열이므로 영향이 없다.

### 8.7 진단

- 번역이 없거나 낡은 문구는 (언어, TextId)마다 한 번 Warning을 남긴다. 코드 문구면 키도 적는다. 원문 언어에서는 남기지 않는다.
- `TextService`는 언어별 누계(missing·stale)를 Trace 카운터로 낸다.

LZ3d3 구현 규칙:

- **해석이 알린다.** 해석(`ResolveText`)은 사슬에서 맞는 번역을 못 찾을 때마다 문맥에 붙은 관찰자를 부른다. 빈 사슬(원문 언어)은 찾지 않으므로 부르지 않는다. 진단 계수(`ResolvedText::diagnostics`)는 그대로 센다.

  ```cpp
  // Localization/TextContext.h(LZ3d3)
  struct TextTranslationMiss {
      TextId id;
      StringView key;     // 코드 문구(Loc)의 키, 에셋 문구는 빈 값 — 부르는 동안만 유효
      bool stale = false; // 사슬에 같은 TextId가 있었으나 원문 revision이 달랐음
  };

  class TextTranslationObserver {
  public:
      virtual ~TextTranslationObserver() noexcept;
      // 여러 스레드의 해석이 동시에 부른다. 해석을 붙잡고 있으므로 짧게 끝내고 ResolveText를
      // 다시 부르지 않는다. 실패를 돌려주지 않는다(진단이 해석을 실패시키지 않는다).
      virtual void OnTranslationMissing(const TextTranslationMiss& miss) noexcept = 0;
  };

  // observer는 문맥이 공유해 쥔다(문맥이 공급자보다 오래 살아도 된다). 비어 있으면 알리지 않는다.
  static Result<TextContextSnapshot> TextContextSnapshot::Create(
      Span<const CatalogSnapshot> chain, SharedPtr<TextTranslationObserver> observer = {}) noexcept;
  ```

- **TextService가 언어마다 관찰자 하나를 둔다.** 같은 언어를 다시 게시하거나 다른 언어에 갔다가 돌아와도 같은 관찰자를 쓴다 — 그래서 (언어, TextId)마다 한 번이 언어 전환을 넘어 지켜진다. 이미 알린 TextId 집합은 문구 allocator에 둔다. 확장형의 언어가 원문 언어(`en`)이면 관찰자를 붙이지 않는다 — 원문 문맥(빈 사슬)뿐 아니라 폴더 있는 원문 언어 변형(`en-GB`)도 그렇다. 변형 catalog는 다른 표기만 담으므로 없는 항목이 정상이다.
- **로그**: TextCatalog 범주 Warning이다. 코드 문구는 `Text '{Key}' ({TextId}) in culture '{Culture}': {Problem}`, 에셋 문구는 `Text {TextId} in culture '{Culture}': {Problem}`이고 Problem은 `no translation` 또는 `the translation is out of date`다. 로그는 관찰자의 gate 밖에서 남긴다.
- **한도**: 언어 하나에서 `MaxReportedTranslationMisses`(4096)개를 알린 뒤 새 TextId가 오면(한도를 넘으면) Warning 하나(`Culture '{Culture}' has more than {Limit} texts without a current translation; further ones are not reported`)를 남기고 그 언어의 알림과 셈을 멈춘다. TextId 집합 할당이 실패하면 Error 하나(`A translation miss in culture '{Culture}' could not be recorded ({Error}); further recording failures are not reported` — 그 언어에서 처음 한 번)를 남기고 그 TextId는 알리지도 세지도 않는다(기본 문구 allocator면 Fatal이라 시험 override에서만 생긴다).
- **Trace 카운터**: `text.translation.missing`·`text.translation.stale`(정수, `Count`, `OnChange`)는 **지금 게시한 언어**의 서로 다른 TextId 수다(방문 횟수가 아니다 — 같은 문구를 프레임마다 풀어도 늘지 않는다). 게시할 때 그 언어의 누계로 Set하고 이후 그 언어의 새 TextId마다 1 더한다. 카운터는 프로세스 전역이라 TextService가 여럿이면(에디터 UI와 게임 미리보기 — 8.4절) 마지막으로 게시한 서비스의 값이다: 카운터를 쥔 관찰자는 프로세스에 하나이고, 게시하면 이전 소유자(다른 서비스의 것 포함)를 끈 뒤 자기 누계로 Set한다. 원문 언어를 게시하면 소유자를 끄고 둘 다 0이다. 꺼진 관찰자(이전 언어·다른 서비스·사라진 서비스의 문맥으로 아직 푸는 해석)는 Warning은 남기지만 카운터를 바꾸지 않는다(관찰자 gate 아래에서 켜져 있는지 본다 — 잠금 순서는 소유자 gate 다음 관찰자 gate). 서비스가 사라지면 자기 관찰자를 끈다(카운터 값은 그대로 둔다).
- **해석 실패**: 번역을 고를 때 알리므로 그 뒤 해석 전체가 한도 등으로 실패해도 알림과 기록은 남는다.

### 8.8 서식 언어

**LZ10 구현 규칙**(2026-12-26). 화면 언어는 영어로 두고 숫자·날짜는 독일 표기로 보는 식으로, 번역과 표기를 따로 고른다. UE의 Language와 Locale이다. 이름은 하는 일대로 **서식 언어**(`FormatCulture`)라 한다.

```cpp
service.SetCulture("en");
service.SetFormatCulture("de");   // "Dec 24, 2026" → "24.12.2026", 1,234.5 → 1.234,5
service.SetFormatCulture("");     // 다시 화면 언어를 따른다
```

- **무엇이 따르나.** 숫자·백분율·통화·기간·날짜·시각·skeleton의 표기(숫자 체계, 달·요일 이름 포함)는 서식 언어다. 번역, 복수형·서수, 조사, 글꼴 언어는 화면 언어다. UE와 같다(`AsNumber`·`AsDate` 등은 `GetCurrentLocale`, 복수형은 `GetCurrentLanguage` — `TextFormatArgumentModifier.cpp` 290행). 달 이름이 화면 언어와 다른 말로 나오는 것도 UE와 같다.
- **문맥(LZ10a).** `TextContextSnapshot::Create(culture, formatCulture, chain, observer)`를 더한다(인자 넷 모두 명시). 빈 `formatCulture`는 `culture`와 같다. 지금의 `Create(culture, chain, observer)`는 그대로이고 이것을 부른다.
  - `Rules()`는 서식 언어의 표기에 화면 언어의 복수·서수 묶음을 붙인 것이다. 그래서 `ResolveText`는 바뀌지 않는다. `CultureRules::WithFormatsOf(const CultureRules& formats)`가 붙인다.
  - `FormatCulture()`는 서식 언어의 태그다(따르는 중이면 `Culture()`와 같다. pseudo 문맥에서 고르지 않았으면 원문 언어). `UsesRootNumbers()`는 서식 언어의 것이다.
  - pseudo 화면 언어도 서식 언어를 가질 수 있다. 서식 언어가 pseudo면 InvalidArgument다(표기가 없는 태그).
- **서비스(LZ10c).** `TextService::SetFormatCulture(tag)`는 파일을 다시 읽지 않고 지금 사슬과 번역 누락 진단으로 새 문맥을 게시한다. 표기하는 언어가 그대로면 게시하지 않고 고른 것만 기억한다(`ko`를 따르는 중에 `ko`를 고른 경우). 빈 값은 고른 것이 아니다 — 화면 언어 설정이 바뀌면 서식 언어 설정을 다시 본다. `FormatCulture()`는 지금 문맥의 값이다.
  - 오류: 태그 문법, pseudo InvalidArgument, CLDR에 없는 언어 Unsupported. 실패하면 지금 문맥이 그대로다. 숫자 데이터가 없는 언어는 받고 root 표기 경고를 남긴다(`SetCulture`와 같다). 번역 폴더는 필요 없다.
  - `SetCulture(tag)`는 사용자가 고른 서식 언어를 지키고 새 언어를 읽는다. OS에서 온 서식 언어는 버리고 새 언어를 따른다(게임이 언어를 분명히 골랐다). 파일 감시의 재게시는 둘 다 지킨다.
- **처음 고르기(LZ10c).** `ApplyStartupCulture`가 언어와 함께 고르고 **한 번만 게시한다**. UE처럼 단계마다 서식 언어 값을 먼저, 언어 값을 다음에 본다(TLMC 220–305행):

  1. 명령줄 `--format-culture=<태그>`
  2. 명령줄 `--culture=`가 있으면 화면 언어를 따른다
  3. 사용자 설정 `internationalization.format_culture`(CVar, `UserSetting()`, 기본 빈 값)
  4. 언어를 사용자 설정이 정했으면 화면 언어를 따른다(에디터 제외 — 아래)
  5. OS의 지역 서식(`useOsLanguages`일 때)
  6. 화면 언어를 따른다

  - 명령줄 값은 명시 요청이다. 빈 값·두 번·쓸 수 없는 값은 Error와 시작 실패다. 설정·OS 값을 쓸 수 없으면 Warning 뒤 다음 순서다.
  - **게임은 OS 지역 서식을 그 언어의 번역이 있을 때만 쓴다**(`SelectCultureFolders`가 폴더를 고르거나 원문 언어 — UE `ValidateRequestedCulture`). 영어만 있는 게임이 한국어 Windows에서 영어 문장에 `12월 24일`을 섞지 않는다. `en-GB`는 쓴다. 맞지 않으면 정상이라 Info다. 순서가 5번에 왔을 때만 언어 폴더를 찾는다.
  - **에디터는 어느 지역이든 쓴다**(UE도 에디터는 이 검사를 건너뛴다 — TLMC 468–469행). 에디터 언어 설정은 UE의 Language라 4번으로 막지 않는다. `StartupCultureRequest::osFormats`(`Translated`·`Any`)로 고르고 Strata UI만 `Any`다.
- **설정 따르기(LZ10c).** `FollowCultureSettings`(이름을 바꿈)가 서식 언어 설정의 이름도 받는다. 언어 설정이 바뀌면 둘을 함께 다시 고르되, 이미 고른 서식 언어(명령줄·설정·직접)는 지킨다. 서식 언어 설정만 바뀌면 화면 언어는 건드리지 않고 `SetFormatCulture`만 부른다(게임이 직접 고른 언어를 되돌리지 않는다). 값을 비우면 3번 뒤부터 다시 고른다 — 서비스가 지금 언어의 출처를 기억한다(직접 부른 `SetCulture`는 설정이 정한 것과 같게 본다). 고르기에 실패해 적용하지 못한 서식 언어 설정은 다음에 무엇이든 바뀐 Sync에서 다시 고른다.
- **OS 지역 서식(LZ10b).** PlatformBase `platform::GetPreferredFormatLanguage(out)`(`Platform/UiLanguages.h`). 태그 하나이고 확장과 Windows 정렬 꼬리(`de-DE_phoneb`)를 뗀다.
  - Windows `GetUserDefaultLocaleName`, macOS·iOS `CFLocaleCopyCurrent`의 identifier, Android는 `LocaleList.getDefault()`의 첫 언어를 Launch가 등록한 값(등록 전 NotFound)이다. `Locale.getDefault`는 쓰지 않는다: 앱에 언어 자원이 있으면(6.6절 앱 이름) Android가 자원에 있는 언어 가운데서 고르므로 화면 언어와 어긋난다.
  - OS의 세부 사용자 설정(소수점 글자, 날짜 순서 직접 지정)은 읽지 않는다. UE와 같다.
- **Strata(LZ10d).** `RegionAndLanguageSettings::editorFormatCulture`("Editor Region Format", 콘솔 이름 `internationalization.editor_format_culture`, 빈 값 = OS 지역 서식). UE Editor Locale 자리다. 후보는 표기 데이터가 있는 모든 언어이고 글자는 언어 표시 이름(LZ5e5b)이다. 게임 미리보기는 미리보기 언어를 따른다(UE도 미리보기 서식 언어를 두지 않는다).
- **서버.** 서버는 문구를 풀지 않으므로 서식 언어도 고르지 않는다(8.6절).
