## 1. UE 5.8 구조

UE의 현지화는 다섯 부분으로 되어 있다. Rocks는 구조(1.1–1.4)를 가져오고 선언·수집 방식(1.5)은 따르지 않는다. 행 번호는 5.8.4 원본에서 확인했다.

### 1.1 문구 정체성과 해석

- `FText`는 (namespace, key)와 원문을 가진다. 표시 문자열은 `FTextLocalizationManager::FindDisplayString`(TLM 207행)이 현재 언어의 번역 표에서 찾는다. 번역이 낡았는지는 원문 해시로 안다.
- `FText::IdenticalTo`(`Text.h` 610행), `IsCultureInvariant`(847행), `ShouldGatherForLocalization`(851–852행)이 문구 종류를 가른다. `INVTEXT`(I18N 308행)는 번역하지 않는 문구다.
- Rocks 대응: `Text`의 Localized·Invariant 형태와 `ResolveText`가 이미 같은 일을 한다([Name·Text 구현](../../Implementation/NameTextImplementation.ko.md)). Rocks는 (namespace, key) 대신 TextId(Guid)를 쓴다.

### 1.2 언어 선택과 전환

- 요청 언어는 명령줄 `-CULTURE=`·`-LANGUAGE=`·`-LOCALE=`, 그다음 설정 `[Internationalization] Culture`(EditorSettings → GameUserSettings → Game → Engine ini 순)에서 찾는다(TLMC 225–300행). 시험용 `-LEET`·`-KEYS` 가짜 언어도 여기서 고른다.
- 언어(Language)와 지역 서식(Locale)을 따로 둔다(`SetCurrentLanguage`·`SetCurrentLocale`, I18N 66·80행). 에셋 그룹별 언어도 있다(`SetCurrentAssetGroupCulture`, I18N 98행).
- 에디터 안 게임 미리보기 언어를 따로 켠다(`EnableGameLocalizationPreview`, TLM 292–298행).
- 번역 데이터가 바뀌면 `OnTextRevisionChangedEvent`(TLM 353행)가 울리고, Slate는 모든 위젯을 무효화한다(`InvalidateAllWidgets`, SAB 38–45행). 글꼴 cache는 `OnCultureChanged`로 다시 만든다(`SlateCore/Private/Fonts/FontCache.cpp` 931행).
- 시험용 LEET 언어는 원문을 바꿔 보여 준다(TLMC 1040–1050행, `ENABLE_LOC_TESTING` 빌드만).

### 1.3 서식

- `FText::Format`의 인자 수식자는 `plural`·`ordinal`·`gender`·`hpp`(한국어 조사)다(TF 995–998행). 문법은 UE 전용이다(`{Count}|plural(one=..,other=..)`).
- 숫자·통화·백분율은 `FText::AsNumber`·`AsCurrency`·`AsPercent`(`Text.cpp` 582–685행)가 언어(FCulture)의 서식 규칙으로 표기한다(숫자는 `FastDecimalFormat` 경로).

### 1.4 번역 데이터와 쿠킹

- 번역 대상 묶음(target)마다 경로가 있다: `Engine/Content/Localization/{Engine,Editor,Keywords,Category,ToolTips,PropertyNames}`(`Config/BaseEngine.ini` 1763행, `Config/BaseEditor.ini` 13–17행). 언어 폴더 아래 `<target>.locres` 이진 파일이다.
- 로드 범주는 `ELocalizationLoadFlags`(Native·Editor·Game·Engine·Additional, LTS 46–74행)다.
- locres 형식은 판이 있다(`TextLocalizationResourceVersion.h` 41–54행 — 지금 CityHash64 키).
- 쿠킹은 `CulturesToStage`(`DeveloperToolSettings/Classes/Settings/ProjectPackagingSettings.h` 451행) 또는 `-CookCultures=`(CK 412–422행)로 넣을 언어를 고른다.
- 언어별 에셋은 `/Game/L10N/<culture>/` 아래 같은 상대 경로에 둔다(`Runtime/CoreUObject/Private/Misc/PackageName.cpp` 2849–2868행이 경로에서 L10N 구간을 다룬다).
- 에셋의 `FText`는 편집기 저장 때 패키지 namespace가 어긋나면 새 GUID 키를 받는다(`Runtime/Core/Private/Internationalization/TextHistory.cpp` 868–893행 — [리플렉션 확장](../ReflectionExtensions.ko.md) 1390행에서 확인한 내용). PIE 복제(`PPF_DuplicateForPIE`)에서는 발급하지 않는다(870행).
- 번역자와는 PO 파일로 주고받는다(`Config/Localization/PortableObjectExport.ini`·`PortableObjectImport.ini`, `Developer/Localization/Public/PortableObjectFormatDOM.h`, 예 `Engine/Content/Localization/Editor/en/Editor.po`). 실행 중에는 PO를 읽지 않고 locres만 읽는다.
- 언어를 바꾸면 L10N 경로 cache만 다시 만들고 이미 로드한 패키지는 다시 로드하지 않는다(`Runtime/CoreUObject/Private/Internationalization/PackageLocalizationCache.cpp` 377–395행).

### 1.5 선언과 수집 — Rocks가 따르지 않는 부분

- 코드 문구는 매크로다: 파일마다 `#define LOCTEXT_NAMESPACE` … `#undef`, 쓰는 자리 `LOCTEXT("Key", "Src")`·`NSLOCTEXT(ns, key, src)`(I18N 281–286행), 번역자 메모 `NOTELOCTEXT`(I18N 289–302행). 문구 표는 `LOCTABLE_*` 매크로와 StringTable 에셋이다(STR 109–137행).
- 원문 수집은 commandlet 사슬이다. `Config/Localization/Editor.ini`가 9단계(GatherTextFromSource → FromAssets → FromMetaData → GenerateGatherManifest → GenerateGatherArchive → InternationalizationExport(`bImportLoc=true` — PO 가져오기, 101–103행) → GenerateTextLocalizationResource → InternationalizationExport(내보내기) → GenerateTextLocalizationReport)를 적는다. 소스 수집은 C++ 소스를 문자열로 훑어 매크로와 `LOCTEXT_NAMESPACE`를 찾는다(GTS 48–49·1756·1810행). 중간 파일은 manifest·archive·PO다.
- 따르지 않는 이유: 파일마다 namespace를 선언하고 지우는 일이 번거롭다. `#undef`를 빠뜨리면 유니티 빌드에서 다음 파일로 namespace가 샌다. 매크로는 C++ namespace를 무시한다. 서식 문법은 실행 때만 검사된다. 수집 사슬과 중간 파일이 많다. 4장·7장이 대체한다.
