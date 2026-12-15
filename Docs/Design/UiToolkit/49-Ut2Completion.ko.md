## 49. UT2 판정과 마무리: 거리장 글자·텍스트 장면·GPU 픽셀 비교(UO)

- 상태: 개정 1(2026-12-15 — 48장 UC1–UC3로 UT1이 끝난 뒤 9장 UT2 완료 조건(UV5, UV6 픽셀 비교, UV8 핵심·게임 스타일, 한국어 IME 조합)과 범위(PW1–PW7, TextLayout, UiRender, SVG, 기본 스타일)를 지금 코드·시험과 맞춰 본 판정과 빈자리 셋의 설계). 설계만 있다.
- 근거: 9장 UT2 행, 8장 UV5·UV6·UV8, 7.2절 PW1–PW7, [글꼴 설계](../Font/06-TextLayoutCore.ko.md) 6.5절 래스터·[10장](../Font/10-Stages.ko.md) FT6·FV15. UE 기준은 5.8(`C:\github\UnrealEngine`, 읽기만)이다.

### 49.1 판정(2026-12-15)

UT2 범위와 완료 조건을 항목마다 근거와 맞췄다. "통과"는 근거 시험이 지금 EngineTests·EditorTests·UiDemo self-test에서 통과한다는 뜻이다.

| 항목 | 판정 | 근거 |
|---|---|---|
| PW1–PW7(Win64) | 통과 | 9.1절 UW7a–UW7h(19장)·33장 창 호스트. 시험 PlatformWindow `WindowTests`·`CustomFrameTests`(PW7)·`PumpWaitTests`·`PointerLockTests`·`RawMouseDeltaTests`(PW5)·`OsFileDragSessionTests`·`OsFileDropTargetTests`(PW6)·`TextInputDocumentTests`·`TextInputSessionTests`(PW3 TSF), UiWindowHost 시험 30건(다중 창·DPI·modal) |
| PW1–PW7(Mac·iOS·Android) | 미확인 | 코드와 입력 대응 시험(`MacInputMappingTests`·`IosInputMappingTests`)은 있으나 기기 빌드·실행 확인이 없다(Mac 미빌드). UT2 판정은 Win64로 하고 49.6절에 남긴다 |
| TextLayout(FreeType·HarfBuzz·ICU·msdfgen) | 통과(거리장 그리기 제외) | 글꼴 FT1·FT2. 시험 TextLayout·TextLayoutBackend(shaping·BiDi·조합 글꼴·거리장 생성 `GlyphCacheTests`) |
| FT6 GPU atlas·거리장 셰이더 | **빈자리** | `GlyphCacheTextures`가 거리장 텍스처를 RGBA8 Image로 올릴 뿐 거리장 셰이더가 없다(`UiElements.rsf`는 Image·Mask·Alpha·Color 표본만). UI 경로는 거리장 글리프를 요청하지 않는다(49.2절 UO1) |
| UiRender(Render lane 제출·atlas·render target·viewport 합성) | 통과 | 9.1절 UW6(18장). 시험 UiRender `LaneUiRendererTests`·`ClipStencilPassTests`·`VectorImageAtlasTests`, UiDemo self-test(lane Thread·Inline 두 방식) |
| SVG | 통과 | 17장. nanosvg 연결(`NanoSvgHooks.cpp`)·`VectorImageAtlas`, 시험 `VectorImageAtlasTests` |
| 기본 핵심·게임 스타일(4.2절)·UV8 핵심·게임 | 통과 | UiCore `CoreStyles.cpp`·`GameWidgetStyles.cpp`. 시험 `UiCore_DefaultButtonStyleMatchesUe`·`UiCore_PrimaryAndSimpleButtonStylesMatchUe`·`UiCore_TextStylesMatchUe`·`UiCore_PaintListThemeDefaultsToUeDark`·`UiCore_GameWidgetStylesMatchUmgCoreStyle`·`UiCore_GameWidgetStyleSetHasNoParentAndOnlyPortableKeys`(값마다 UE 출처 행). UV8의 "UE 에디터와 같은 구성 화면 비교 캡처"는 에디터 스타일이라 UT4다 |
| UV5 glyph advance·BiDi 순서·grapheme 커서·culture별 보조 글꼴·culture 변경 무효화 | 통과 | `TextLayoutBackend_ShapeArabicAndMixedFaces`·`TextLayoutBackend_BidiRunsInVisualOrder`·`TextLayoutBackend_ParagraphRunBoundaryInsideGraphemeMovesToItsStart`·`TextLayout_CompositeCulturePriority`·`UiWindowHost_FontCultureFollowsTheProviderLanguage`·`UiFramework_BoundLabelIsResolvedAgainWhenTheHostContextChanges`·`FontLanguageReshapeTests`, EditableText 커서 시험 |
| UV5 줄바꿈 위치 | **빈자리** | 줄 경계 시험은 `"hello world"` 하나(`TextShapingTests`)다. 한국어·영문·아랍어 혼합을 고정 글꼴로 실제 UI 줄바꿈 경로에 흘린 장면이 없다. 또 `FontText`가 줄 경계를 빈 culture로 구한다(UE는 기본 culture의 ICU 반복자 — 49.3절 UO2) |
| UV5·한국어 IME 조합 중 줄바꿈 | **빈자리** | 조합 시험은 한 줄(`UiFramework_EditableTextPressCommitsCompositionAndDrawsDottedUnderline`)뿐이다. 여러 줄 편집에서 조합 범위가 줄을 넘는 장면이 없다(49.3절 UO2) |
| UV6 픽셀 비교(GPU job) | **빈자리** | UV6 CPU 부분은 9.1절에서 통과. 같은 장면을 offscreen으로 그려 픽셀을 비교하는 GPU 시험이 없다(스냅샷 비교는 손으로 하는 확인이다 — 49.4절 UO3) |
| 글리프 텍스처 영역 갱신(FV15 갱신 사각형) | 렌더 대기 | `GlyphCacheTextures::Upload`는 바뀐 텍스처 전체를 올린다. `graphics::Device::UpdateTexture`가 mip 전체만 받으므로 영역 업로드는 Graphics API(렌더 세션 GX8 업로드 ring) 뒤다. 결과 픽셀은 같아 UT2 판정을 막지 않는다(49.6절) |

빈자리 셋(UO1–UO3)을 채우면 9장 UT2를 완료로 적는다.

### 49.2 거리장 글자 그리기(UO1 — FT6)

UE `EFontRasterizationMode`(`SlateCore/Public/Fonts/FontRasterizationMode.h`)·`FFontRasterizationSettings`(`CompositeFont.h` 133–139행, 기본 Bitmap)와 `SlateElementPixelShader.usf`의 `ST_SdfFont`·`ST_MsdfFont` 경로(334·366–382·552–559·603–605행)를 옮긴다. 거리장 생성(msdfgen MTSDF·단일 채널, 자리표시 뒤 교체)과 모드·ppem 선택은 글꼴 설계 6.5절이 이미 정했고 `text::GlyphCache`(`FindOrAddDistanceField`·`RunPendingDistanceFields`)가 구현했다. UO1은 UI 쪽 연결이다.

- **모드 고르기.** UI 텍스트 경로(`FontText`)가 글꼴 설계 6.5절 규칙(face 설정의 모드, `ui.font.distance_field_mode`·`ui.font.distance_field_level`)대로 `GlyphKey::mode`·`distanceFieldPpem`을 채운다. 기본은 UE처럼 Bitmap이다. face 설정을 든 Font 자산은 FT3이므로, 그 전에는 조합 글꼴 항목의 face 설정을 쓴다(글꼴 설계가 정한 이름을 따른다).
- **그리기 종류.** UiRender가 글리프 텍스처의 내용 종류(Alpha·Color·Msdf·Sdf)를 그리기 종류로 옮긴다. Msdf·Sdf는 새 픽셀 모드이고, 정점이 UE `SdfData`와 같은 값(화면 픽셀당 거리 범위 — spread와 배율에서)을 싣는다. 셰이더는 `UiElements.rsf`에 UE `SampleFontSignedDistance`·`GetFontSignedDistanceData`·`GetFontSignedDistanceOpacity`(같은 `SlateElementPixelShader.usf`) 대응 함수를 둔다. 외곽선 글리프도 같은 경로다.
- **생성 일정.** 자리표시 글리프는 바로 그리고, 생성 작업은 Task에서 `RunPendingDistanceFields(예산)`로 돈다. 바뀐 텍스처는 다음 `GlyphCacheTextures::Upload`가 올리고 텍스트 요소는 다시 그린다(무효화 — 자리표시와 metric이 같아 배치는 바뀌지 않는다).
- **시험(CPU).** 모드 선택(기본 Bitmap, 설정·CVar 우선순위), 내용 종류 → 그리기 종류, 자리표시 → 교체 뒤 다시 그리기, 거리장을 만들 수 없는 글리프는 비트맵(UE `bSupportsSdf`). **시험(GPU).** UO3 장면에 거리장 글자(Msdf·Sdf, 확대·회전)를 넣는다(FV15 거리장 셰이더 픽셀 비교).

### 49.3 텍스트 장면(UO2 — UV5 나머지)

- **줄바꿈 culture.** `FontText`는 줄 경계를 앱 문맥의 culture(TextContext 언어 사슬의 첫 culture — 없으면 원문 언어)로 구한다. UE `FBreakIterator::CreateLineBreakIterator`는 기본 culture의 ICU 반복자를 복제한다(`ICUBreakIterator.cpp` 60행). culture가 바뀌면 이미 있는 문맥 갱신 무효화(`UiFramework_BoundLabelIsResolvedAgainWhenTheHostContextChanges`와 같은 길)로 다시 줄을 나눈다.
- **줄바꿈 위치 장면.** 고정 시험 글꼴(글꼴 FT1e 시험 글꼴 — 한글·라틴·아랍 글리프)로 폭을 바꿔 가며 실제 UI 줄바꿈 경로(TextLabel 자동 줄바꿈)의 줄 시작 위치를 기록한다. 문장은 한국어만, 영문만, 한국어·영문 혼합, 영문·아랍어 혼합(시각 순서와 줄 경계), 공백 없는 긴 단어(강제 나눔)다. 기대값은 ICU 줄 규칙(UAX #14 — Rocks와 UE가 같은 ICU)에 근거해 적고, culture에 따라 달라지는 경우(한국어 `ko`와 빈 culture) 한 장면을 둔다.
- **IME 조합 중 줄바꿈.** 여러 줄 `EditableText`에서 조합 문자열이 줄 끝을 넘는 장면: 조합 범위가 두 줄에 걸칠 때 밑줄 상자가 줄마다 나오고, 커서는 조합 끝, 입력기 후보 창 위치(`TextInputContext` 경계)는 조합 시작 줄이다(UE `FSlateEditableTextLayout::FTextInputMethodContext::GetTextBounds`). 확정 뒤 줄바꿈이 다시 계산된다. 지금 동작이 이와 다르면 UO2에서 고친다.

### 49.4 GPU 픽셀 비교(UO3 — UV6)

- **장면.** UV6 장면 전부: clip 5종(48장), 회전 render 변환, 겹친 Overlay layer, 지연 그리기(내용·팝업 층), OffscreenLayer, 거리장 글자(UO1), 모서리 둥근 상자·선·SVG 아이콘. 장면은 코드로 짓고 크기는 고정(예: 256×256)이다.
- **실행.** UiDemo `--pixel-check`가 각 장면을 offscreen render target에 그리고 읽어 와(UiLaneRenderer 읽기 — `WorldWidgetSelfTest`와 같은 길) 기준 이미지와 비교한다. 기본 장치(D3D11)와 `--graphics=Vulkan` 모두 같은 기준 이미지와 비교한다. 창 없이 돈다.
- **기준 이미지.** `Programs/UiDemo/Content/PixelReference/<장면>.png`. 처음 만들 때는 `--pixel-check --write-reference`로 쓰고, 쓴 이미지를 직접 열어 장면 의도대로인지 확인한 뒤 확정한다(사람 확인 단계를 두지 않는다 — 스냅샷 확인과 같다). 장면을 바꾸면 기준을 다시 쓴다.
- **허용치.** 채널 차이 상한과 다른 픽셀 비율 상한을 이름 있는 상수로 둔다(백엔드 래스터 차이 — 가장자리 AA). 넘으면 장면 이름·다른 픽셀 수·최대 차이·첫 위치를 로그로 남기고 차이 이미지를 `Saved/UiDemo/PixelCheck/`에 쓴다. 실패는 종료 코드 1이다.
- **clip 판정 보강.** 이미지 비교와 별도로 clip 장면은 clip 사각형 밖 픽셀이 배경과 같은지를 직접 센다(기준 이미지가 잘못 확정돼도 clip 누수는 잡는다).

### 49.5 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UO1 | 거리장 글자: 모드 선택, 내용 종류 → 그리기 종류, `UiElements.rsf` 거리장 모드, 생성 Task·교체 다시 그리기 | 49.2절 CPU 시험 통과, UiDemo 거리장 글자 견본 스냅샷 확인 |
| UO2 | 줄바꿈 culture, 줄바꿈 위치 장면, IME 조합 중 줄바꿈 | 49.3절 시험 통과 |
| UO3 | `--pixel-check`·기준 이미지·허용치·clip 누수 셈 | D3D11·Vulkan 통과, 기준 이미지 확인 |

순서는 UO1 → UO2 → UO3이다(UO3이 UO1 글자 장면을 쓴다). 단계마다 리뷰어 하나가 확인한다. 셋이 끝나면 9장 UT2를 완료로 적는다.

### 49.6 UT2 밖으로 남기는 것

- **Mac·iOS·Android PW 확인.** 기기 빌드·실행 확인은 플랫폼 단계(Mac 빌드 환경)에서 한다. UT2 판정은 Win64 기준이다.
- **글리프 영역 업로드.** Graphics에 텍스처 영역 업로드가 생기면(렌더 세션 GX8) `GlyphCacheTextures::Upload`가 바뀐 사각형만 올린다(FV15 갱신 사각형). 그때까지는 텍스처 전체 업로드로 결과가 같다.
