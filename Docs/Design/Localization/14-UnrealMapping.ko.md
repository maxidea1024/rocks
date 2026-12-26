## 14. 대응표

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| `FText` | `Text` | 이력 DAG, 형태 Empty·Invariant·Localized·CodeLiteral과 조합 이력(Format·숫자·날짜 등 표기·대소문자 — 4.9절) |
| `LOCTEXT`·`NSLOCTEXT`(I18N 281–286행) | `Loc("키", "원문")` | 매크로 없음, namespace 없음, 컴파일 때 검사 |
| `NOTELOCTEXT`(I18N 289–302행) | `Loc("키", "원문", {.note = "...", .maxChars = N})` | 실행 파일에 넣지 않음 |
| `INVTEXT`(I18N 308행) | `Invariant("...")` | |
| `FText::FromString`·`AsCultureInvariant` | `Text::FromValue(값)` | |
| (namespace, key) | TextId(Guid) | 코드: `DeriveGuid(CodeKey.v2, key)`, 에셋: 무작위 Guid, 메타데이터: 안정 ID 파생 |
| 원문 해시(locres) | sourceRevision | |
| `FText::Format` + `FFormatNamedArguments` | `TextLiteral::Format({{"Name", 값}})` | allocator·`Result` 없음 |
| `\|plural`·`\|ordinal`·`\|gender`·`\|hpp`(TF 995–998행) | ICU MessageFormat `plural`·`selectordinal`·`select`·`josa` | |
| `FText::AsNumber`(FCulture 서식 규칙·FastDecimalFormat) | `{N, number}`, CLDR 생성 표 | |
| `FText::AsPercent` | `{N, number, percent}` | 값은 비율(5.7절) |
| `FText::AsCurrency`·`AsCurrencyBase` | `{N, number, currency}` + `TextCurrency` | 통화 코드는 늘 값이 가진다(5.8절) |
| `FText::AsTimespan` | `{N, duration}` | 인자 `TimeSpan`(5.8절) |
| `FText::AsDate`·`AsTime`·`AsDateTime`(`EDateTimeStyle`) | `{When, date, medium}`·`{When, time, short}` | 인자 `DateTime`(UTC)·`TextWallClock`, 그레고리력(5.7절). `long`·`full` 시각은 시간대 이름이 아니라 GMT 표기(5.9절) |
| `FText::AsDateTime(DateTime, CustomPattern)` | `{When, date, ::yMMMd}`·`{When, time, ::Hm}` | 칸만 고르고 순서는 언어가 정한다(5.9절) |
| ICU(Core 전체) | CLDR 생성 표(Localization 안) | ICU 의존 없음 |
| `FTextLocalizationManager` | `TextService`(TextCatalog) | |
| `OnTextRevisionChangedEvent`(TLM 353행) | `TextService::OnTextRevisionChanged` | 언어 전환과 같은 언어 재게시 모두 |
| `FSlateApplicationBase::InvalidateAllWidgets`(SAB 38–45행) | 창 단위 Layout 무효화 | |
| `-CULTURE=`·`[Internationalization] Culture`(TLMC 225–300행) | `--culture=`·`internationalization.culture` | |
| `SetCurrentLocale`·`-LOCALE=`·`[Internationalization] Locale` | `TextService::SetFormatCulture`·`--format-culture=`·`internationalization.format_culture` | OS 지역은 번역이 있을 때만(에디터는 언제나) — 8.8절 |
| `[Internationalization.AssetGroupClasses]`·`AssetGroupCultures`·`SetCurrentAssetGroupCulture` | `AssetCultureGroupSettings`·`EngineAssetsSubsystem::SetAssetGroupCulture` | 두 그룹에 든 타입은 경고가 아니라 시작 실패 — 6.5절 LZ11 |
| `FText::ToUpper`·`ToLower`, `ETextTransformPolicy` | `Text::ToUpper`·`ToLower`, `ui::TextTransformPolicy` | 결과는 ICU와 같다(5.10절) |
| `FText::CompareTo`·`CompareToCaseIgnored`·`FSortPredicate`, `ETextComparisonLevel` | `TextCollator`(`Compare`·`TryMakeSortKey`), `TextCompareLevel`, 목록은 `SortByShownText` | 푼 글자를 비교한다. `Text` 메서드로 두지 않는다(5.11절) |
| `EnableGameLocalizationPreview`·편집 잠금(TLM 292–298행) | 게임용 TextService·`previewCulture`·원문 편집 잠금 | |
| LEET·KEYS 언어(TLMC 1040–1050행) | `pseudo` 언어·키 보기 단축키 | |
| `ELocalizationLoadFlags`(LTS 46–74행) | 게임 catalog와 에디터 catalog | |
| `.locres`(`TextLocalizationResourceVersion.h` 41–54행) | `<언어>.textcat` | |
| manifest·archive | 원문 언어 JSON5·언어별 JSON5 | |
| PO 교환(`PortableObjectExport.ini`, `PortableObjectFormatDOM.h`) | PO 교환(기본), XLIFF·CSV | |
| GatherText 9단계(`Config/Localization/Editor.ini`) | `text-sync`·`text-check` | |
| StringTable·`LOCTABLE`(STR 109–137행) | 없음(스크립트 `Loc`, 에셋 Text) | |
| `/Game/L10N/<culture>/`(`PackageLocalizationCache.cpp` 377–395행 — 새 로드부터) | `/Game/Localized/<언어>/` | 새 로드부터(같음) |
| `CulturesToStage`·`-CookCultures=`(CK 412–422행) | `CookSettings.cultures`(LZ5d2b)·`--cultures` | |
| 편집기 저장 때 키 재발급, PIE 복제 제외(`TextHistory.cpp` 868–893행) | 복제·다른 에셋 붙여 넣기 때 재발급, Tryout 제외 | |
| `UObjectDisplayNames`·`UObjectToolTips` 경로 키 | 메타데이터 안정 ID 키 | |
| `FTextHistory_NamedFormat`·`FTextHistory_AsNumber`의 `Serialize`(저장·`FText` 복제) | `WriteTextHistory`·`ReadTextHistory`, wire Text 형태 4 `Composed`(4.9절 LZ7) | |
| `FTextStringHelper`·`FTextHistory::WriteToBuffer`·`ReadFromBuffer`(`LOCGEN_…` 글자) | `WriteTextJson`·`ReadTextJson`(4.9절 LZ17) | 글자 대신 JSON 값이다. 명령행 표기는 없음 |
| `FCulture::IsRightToLeft`·`FLayoutLocalization::GetLocalizedLayoutDirection` | `IsRightToLeftCulture`, `Application`이 `SetLocalizedLayoutDirection`을 부름(9.4a절) | 창마다 언어가 달라도 된다 |
| `ApplicationDisplayName`(Android)·`BundleDisplayName`(iOS) | `AndroidPackage.DisplayName`·`IosPackage.DisplayName`(6.6절) | 번역도 같은 번역 파일에서 넣는다 |
