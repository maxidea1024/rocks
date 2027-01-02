## 49. UT2 판정과 마무리: 거리장 글자·텍스트 장면·GPU 픽셀 비교(UO)

- 상태: 개정 16(2026-12-16 — d14ee5742 리뷰 반영: OpenGL은 UiDemo(Windows Release 밖)에 링크되므로 픽셀 비교에 넣음(소프트웨어 GL 장치가 없어 하드웨어 — NVIDIA GL ES 3.2, 누수 0·색 차이 최대 4), 대조 허용치는 장치마다(소프트웨어 D3D11·D3D12 — WARP 0, 다른 장치 4)·누수 셈 허용치는 따로 0, 거리장 장면은 장면마다 새 견본 글꼴(앞 장면 글리프 cache에 기대지 않게 — `DistanceFieldTransforms` 기준을 다시 씀), 거리장 그리기 명령이 없으면 실패, 판정표 UV6 문구를 허용치 안으로 고침, 측정 장치 버전 기록). 개정 15(2026-12-16 — UO3c 구현과 UT2 완료: 거리장 글자 장면 셋(`DistanceFieldModes`·`DistanceFieldTransforms`·`BitmapBesideDistanceField` — 갤러리 견본과 같은 견본 글꼴 `DistanceFieldFont`, 비트맵 typeface 더함), D3D11·D3D12·Vulkan × lane Thread·inline 모두 통과, 허용치는 채널 차이 3·다른 화소 비율 0(lavapipe 글자 최대 3). a61e5e95e 리뷰 반영: 누수 띠는 회전 경계(볼록 사각형)에만 두고 축 정렬 사각형은 띠 없이(1화소 scissor 오차도 누수), `ClipModes` 칸 간격 50(왼쪽 넘침이 옆 칸 허용 영역에 가리지 않게)·너비 256·항상 clip 칸의 자식은 교차 없는 clip, 지연 두 요소가 제 경계로 넘치는 자식을 자름, 표면 경로 장면은 표면 pass가 없으면 실패(`PixelSceneSurfaces::Require`), 누수 바탕은 캡처 바탕색의 sRGB 값·누수 그림 `-leaks.png`). 개정 14(2026-12-16 — b98d9eaef 리뷰 반영: `--write-reference`는 D3D11 소프트웨어 장치·lane Thread에서만(아니면 Error·실패), 로그에 adapter 이름, 실패 그림 쓰기 오류의 원인 코드, 차이를 색·알파로 나눠 기록, face 공유는 같은 data 객체여야 한다는 계약. UO3b 구현: clip·층 장면 다섯(`PixelClipScenes`)과 누수 셈(`PixelMask` — 띠 `ClipMaskAntialiasBand` 1화소, 바탕은 왼쪽 위 화소), 누수가 있으면 대조·기준 쓰기를 하지 않음, `RecordAndCapture`의 표면 기록 끄기). 개정 13(2026-12-16 — 36cc5f5ad 리뷰 반영: 같은 `FontFaceDesc`의 face는 조합 글꼴이 하나만 열어 함께 씀(UE `FFontData` 같음 공유 — 한글 10개 entry가 face 셋), 거리장 Task 본문이 끝남 표시를 깨움 전에 써 깨어난 Pump가 완료 게시를 기다려 거둠, 여러 줄 IME 상자가 정렬 이동을 덮지 않는 UE 한계 주의(20.12절), `FaceEntryCount`는 typeface마다의 face 수 합. UO3 구현 규칙: UO3a 틀(`--pixel-check`·`--write-reference`, 공용 오프스크린 그리기, 기준 PNG·비교·실패 출력)과 그리기 장면, UO3b clip·층 장면과 누수 셈, UO3c 거리장 글자와 backend·lane 모든 조합·허용치 측정). 개정 12(2026-12-16 — 415b89bdb 리뷰 반영·UO2c: 가로 잘림은 보이는 폭(`VisibleWidth` — 줄마다 정렬 폭 최대)으로, 여러 줄 IME 후보 상자 폭은 그린 폭(UE `GetDrawSize().X`), 잃은 작업 해제는 생성 중 넣은 작업이 용량을 채우면 닿음(결정적 시험), 실패한 Task도 만든 결과가 있으면 깨움, RTL 가운데 정렬은 정확히 가운데(의도한 차이). UO2c: `ToolFontSet::Layout()` 구성표를 UE 기본 조합 글꼴과 대조 — 보조 순서·아랍 수학 구간·VeryLight Auto hinting·나눔고딕 Bold·ExtraBold를 UE에 맞춤). 개정 11(2026-12-16 — 2d0e4f3c7 리뷰 반영·UO2b: 줄 폭은 그린 폭·정렬 폭(soft line은 공백 뺌)·걸친 공백 수로 나눔(UE 줄 view 세 폭), 정렬은 정렬 폭으로·오른쪽에서 왼쪽 문단은 걸친 공백을 왼쪽 밖으로, 편집 스크롤은 그린 폭, 말줄임은 걸친 공백을 뺌, `IdleWaitMilliseconds`는 창마다 반영 횟수, 실패한 Task는 깨우지 않음, IME 후보 경계의 끝 caret은 trailing·글 영역은 레이블 폭, 조합 밑줄 조건). 개정 10(2026-12-15 — UO1b4 리뷰 반영: Pump는 Step 앞·끝과 모달 프레임에서 부름, 다시 그리기는 창마다 거리장 반영 횟수로 정함, Step 끝에 반영했으면 Run이 기다리지 않음, 생성기 여럿의 반영 자리 예약·잃은 작업의 pending 해제, Task 실패 로그는 같은 오류면 한 번, 텍스처 상한 경고는 flush마다 한 번, FontText allocator는 병행 할당을 지원해야 함. UO2 구현 규칙: UO2a 줄·단어 경계 culture와 줄바꿈 장면(ICU `ko`·`ja`는 `line_normal` — 작은 가나 앞에서도 나눔, 빈 culture는 root `line`), UO2b IME 조합 중 줄바꿈, UO2c UV8 글꼴 구성 대조). 개정 9(2026-12-15 — UO1b3 리뷰 반영: 넓히기 실패는 항목에 적어 flush까지 다시 만들지 않음, 상한이면 페이지를 만들지 않음, skew 기준선 계약. UO1b4 구현 규칙: GlyphCache 생성·반영 분리(페이지 쓰기는 소유 스레드), FontText worker scheduler·Pump·Finish, UiWindowSet Step이 반영 뒤 모든 창을 다시 그림, 견본은 제 글꼴로 따로 찍는 스냅샷). 개정 8(2026-12-15 — UO1b1·UO1b2 리뷰 반영: 넓히기 실패는 있던 거리장을 둠, run 기록 실패는 전체 되돌림, face 설정 표, 배율 1·회전은 채움·외곽선 거리장이 둘(문장 정정), FontText 거리장 경로 시험. UO1b3 구현 규칙: skew는 셰이핑한 글리프가 들므로 `SameShaping`에 넣어 바뀌면 다시 셰이핑(UE `FShapedGlyphFaceData::FontSkew`와 같다), ±5로 자름, 리치 텍스트 run 양식에도, 거리장 상자 shear 변환식). 개정 7(2026-12-15 — UO1b 설계 리뷰 반영: 모드 CVar는 enum(이름 대소문자 무시, 모르는 이름은 거절), 정책은 `UiWindowSet::SetFontRasterPolicySource`가 창마다 그리기 앞에서 넘기고 바뀌면 곧바로 다시 셰이핑(UE는 PostLoad·PostEditChange 때만 — 의도한 차이), 거리장 spread는 그리는 배율로 정함(UE는 layout FontScale — 의도한 차이), cache는 UE spread 범주로 거리장을 나눠 쓰고 모자라면 넓혀 바꿈(채움·외곽선이 한 거리장 — UE와 같다), pixelSpread는 거리장 ppem으로, 기울임 shear는 외곽선 상자에도, 생성 gate는 진행 중 Task를 기다린 뒤 남은 작업을 하고 업로드는 게임 lane만, 계약 위반 로그는 프로세스에 한 번·투명 외곽선은 두께를 보지 않음). 개정 6(2026-12-15 — UO1a 리뷰 반영: bias는 (0, 1) 안이어야 그린다(외곽선이 거리장 바깥 spread를 넘으면 InvalidArgument — UE는 외곽선 두께로 spread를 넓힌다), `RecordBox`가 거리장 상자를 검사, batch는 셰이더가 쓰는 값만 비교. UO1b를 b1 설정·모드 선택, b2 기록 때 resolve(UE처럼 그리는 배율·외곽선으로 spread), b3 기울임, b4 생성 일정·갤러리로 나눔). 개정 5(2026-12-15 — UO1a 구현 반영: `PaintDistanceField`에 emSize(외곽선 em 계산), 외곽선 bias·모드는 `TryAddGlyphOutlineRun`이, 셰이더 상수 xy는 페이지 크기로 셰이더가 나눔, 셰이더 파일은 `UiDistanceFieldText.rsf`). 개정 4(2026-12-15 — UO1 구현 규칙: UO1a 그리기 경로(`PaintDistanceField`를 글리프·상자·명령에, 명령 단위 상수, `UiDistanceFieldText.rsf`)와 UO1b 글자 쪽(CVar·face 설정·모드 선택·생성 일정)으로 나눔). 개정 3(2026-12-15 — 재리뷰 반영: IME 후보 경계 세로는 시작 줄 위~끝 줄 아래(UE 식은 한 줄 위로 어긋남 — 20.12절 의도한 차이), 게임 스타일 글꼴은 typeface 이름만 대조하고 파일 구성은 FT7로). 개정 2(2026-12-15 — 설계 리뷰 반영: 줄바꿈은 문맥 culture로 구하고 바뀌면 다시 나눔(UE는 OS 기본 culture를 한 번 — 20.12절 의도한 차이), IME 후보 경계는 UE 규칙(여러 줄이면 글 영역 전체 폭), 거리장 그리기 종류는 내용 종류·거리장 표시·외곽선 모서리로(UE `ElementBatcher`), 픽셀 비교 전 명시 gate, UV8 글꼴 구성 대조를 빈자리로, 거리장을 만들 수 없는 글리프는 비트맵(의도한 차이), clip 누수는 장면 마스크로, OpenGL·lane 두 방식 비교, 조합 밑줄 조건, 거리장 켜기 CVar). 개정 1(2026-12-15 — 48장 UC1–UC3로 UT1이 끝난 뒤 9장 UT2 완료 조건(UV5, UV6 픽셀 비교, UV8 핵심·게임 스타일, 한국어 IME 조합)과 범위(PW1–PW7, TextLayout, UiRender, SVG, 기본 스타일)를 지금 코드·시험과 맞춰 본 판정과 빈자리의 설계). 설계만 있다.
- 근거: 9장 UT2 행, 8장 UV5·UV6·UV8, 7.2절 PW1–PW7, [글꼴 설계](../Font/06-TextLayoutCore.ko.md) 6.5절 래스터·[10장](../Font/10-Stages.ko.md) FT6·FV15. UE 기준은 5.8(`C:\github\UnrealEngine`, 읽기만)이다.

### 49.1 판정(2026-12-15)

UT2 범위와 완료 조건을 항목마다 근거와 맞췄다. "통과"는 근거 시험이 지금 EngineTests·EditorTests·UiDemo self-test에서 통과한다는 뜻이다.

| 항목 | 판정 | 근거 |
|---|---|---|
| PW1–PW7(Win64) | 통과 | 9.1절 UW7a–UW7h(19장)·33장 창 호스트. 시험 PlatformWindow `WindowTests`·`CustomFrameTests`(PW7)·`PumpWaitTests`·`PointerLockTests`·`RawMouseDeltaTests`(PW5)·`OsFileDragSessionTests`·`OsFileDropTargetTests`(PW6)·`TextInputDocumentTests`·`TextInputSessionTests`(PW3 TSF), UiWindowHost 시험 30건(다중 창·DPI·modal) |
| PW1–PW7(Mac·iOS·Android) | 미확인 | 코드와 입력 대응 시험(`MacInputMappingTests`·`IosInputMappingTests`)은 있으나 기기 빌드·실행 확인이 없다(Mac 미빌드). UT2 판정은 Win64로 하고 49.6절에 남긴다 |
| TextLayout(FreeType·HarfBuzz·ICU·msdfgen) | 통과(거리장 그리기 제외) | 글꼴 FT1·FT2. 시험 TextLayout·TextLayoutBackend(shaping·BiDi·조합 글꼴·거리장 생성 `GlyphCacheTests`) |
| FT6 GPU atlas·거리장 셰이더 | 통과(UO1) — 아래 옛 판정 | 49.2절 UO1a·UO1b1–UO1b4 시험(EngineTests UiRender·UiWindowHost 거리장 경로), UiDemo 거리장 견본 스냅샷, UO3c 픽셀 비교 장면(49.4절). 옛 판정: `GlyphCacheTextures`가 거리장 텍스처를 RGBA8 Image로 올릴 뿐 거리장 셰이더가 없다(`UiElements.rsf`는 Image·Mask·Alpha·Color 표본만). UI 경로는 거리장 글리프를 요청하지 않는다(49.2절 UO1) |
| UiRender(Render lane 제출·atlas·render target·viewport 합성) | 통과 | 9.1절 UW6(18장). 시험 UiRender `LaneUiRendererTests`·`ClipStencilPassTests`·`VectorImageAtlasTests`, UiDemo self-test(lane Thread·Inline 두 방식) |
| SVG | 통과 | 17장. nanosvg 연결(`NanoSvgHooks.cpp`)·`VectorImageAtlas`, 시험 `VectorImageAtlasTests` |
| 기본 핵심·게임 스타일(4.2절)·UV8 테마 색·글꼴 크기·여백·brush | 통과 | UiCore `CoreStyles.cpp`·`GameWidgetStyles.cpp`. 시험 `UiCore_DefaultButtonStyleMatchesUe`·`UiCore_PrimaryAndSimpleButtonStylesMatchUe`·`UiCore_TextStylesMatchUe`·`UiCore_PaintListThemeDefaultsToUeDark`·`UiCore_GameWidgetStylesMatchUmgCoreStyle`·`UiCore_GameWidgetStyleSetHasNoParentAndOnlyPortableKeys`(값마다 UE 출처 행). UV8의 "UE 에디터와 같은 구성 화면 비교 캡처"는 에디터 스타일이라 UT4다 |
| UV8 글꼴 구성 | 통과(UO2c) — 아래 옛 판정 | UO2c 시험 `ToolFontSet_LayoutMatchesTheUeDefaultCompositeFont`·`UiCore_TypefaceNamesMatchTheUeDefaultFont`·`ToolFontSet_LoadBuildsTheSpecFromTheLayout`(49.3절). 옛 판정:  스타일 시험은 `FontStyle{typeface, 크기}`만 본다. 조합 글꼴의 typeface 목록·파일·보조 글꼴(`ToolFontSet.cpp` 16–43행 — UE `LegacySlateFontInfoCache.cpp` 111–122행 대응)을 UE 출처와 대조하는 시험이 없다(49.3절 UO2) |
| UV5 glyph advance·BiDi 순서·culture별 보조 글꼴·culture 변경 무효화 | 통과 | `TextLayoutBackend_ShapeArabicAndMixedFaces`·`TextLayoutBackend_BidiRunsInVisualOrder`·`TextLayout_CompositeCulturePriority`·`UiWindowHost_FontCultureFollowsTheProviderLanguage`·`UiFramework_BoundLabelIsResolvedAgainWhenTheHostContextChanges`·`FontLanguageReshapeTests` |
| UV5 grapheme 커서 | 통과 | `TextLayoutBackend_ParagraphRunBoundaryInsideGraphemeMovesToItsStart`·`UiWidget_EditableTextUsesClusterBoundariesAndPersistsInput` |
| UV5 IME 조합 범위(한 줄) | 통과 | `PlatformWindow_TextInputDocumentFlushesCompositionAsTsfRecords`·`PlatformWindow_TextInputDocumentCancelledCompositionRestoresText`·`PlatformWindow_TextInputDocumentOverflowRestoresTheTextBeforeComposition`·`UiFramework_EditableTextPressCommitsCompositionAndDrawsDottedUnderline` |
| UV5 줄바꿈 위치 | 통과(UO2a) — 아래 옛 판정 | 49.3절 UO2a 시험(UiWindowHost — 실제 FontText·ICU로 한국어·영문·아랍어·일본어 줄 시작 위치). 옛 판정: 줄 경계 시험은 `"hello world"` 하나(`TextShapingTests`)이고, `UiWidget_AutoWrapReflowsClustersAtTheAllottedWidth`는 가짜 cluster로 줄을 나눈다. 한국어·영문·아랍어 혼합을 고정 글꼴로 실제 shaping 경로에 흘린 장면이 없다. 또 `FontText`가 줄 경계를 빈 culture로 구한다(49.3절 UO2) |
| UV5·한국어 IME 조합 중 줄바꿈 | 통과(UO2b) — 아래 옛 판정 | 49.3절 UO2b 시험(여러 줄 IME 후보 경계·조합 밑줄 조건). 옛 판정: 여러 줄 편집에서 조합 범위가 줄을 넘는 장면이 없고, `EditableText::GetTextBounds`가 여러 줄 범위를 두 caret의 x 범위로만 감싼다(UE와 다름 — 49.3절 UO2) |
| UV6 픽셀 비교(GPU job) | 통과(UO3) — 아래 옛 판정 | `UiDemo --pixel-check` 13장면(49.4절 UO3a–UO3c)이 D3D11·D3D12(WARP)·Vulkan(lavapipe)·OpenGL(하드웨어 — 소프트웨어 GL 장치가 없다) × lane Thread·inline 모두 장치별 허용치 안이고(WARP는 허용치 0 — 기준과 비트까지 같음, 다른 장치는 채널 차이 4 이하) clip 누수가 0이다. D3D11·D3D12·Vulkan 하드웨어 장치로는 돌리지 않았다(오프스크린 실행이 소프트웨어 장치를 고른다). 옛 판정: UV6 CPU 부분은 9.1절에서 통과. 같은 장면을 offscreen으로 그려 픽셀을 비교하는 GPU 시험이 없다(스냅샷 비교는 손으로 하는 확인이다 — 49.4절 UO3) |
| 글리프 텍스처 영역 갱신(FV15 갱신 사각형) | 구현(UO4 — 빌드·시험 전) — 아래 옛 판정 | 49.7절. 옛 판정: `GlyphCacheTextures::Upload`는 바뀐 텍스처 전체를 올린다. 장치와 RenderLane에 영역 업로드가 없어 미뤘다. 결과 픽셀은 같아 UT2 판정을 막지 않았다 |

빈자리를 UO1–UO3으로 채워 9장 UT2를 완료로 적었다(2026-12-16).

### 49.2 거리장 글자 그리기(UO1 — FT6)

UE `EFontRasterizationMode`(`SlateCore/Public/Fonts/FontRasterizationMode.h`)·`FFontRasterizationSettings`(`CompositeFont.h` 134행, 기본 Bitmap·ppem 0), `ElementBatcher.cpp`의 글자 셰이더 고르기(3438–3460·3504·3524–3536·3793–3806행), `SlateElementPixelShader.usf`의 `ST_SdfFont`·`ST_MsdfFont` 경로(327·334·350–382·552–559·603행)를 옮긴다. 거리장 생성(msdfgen MTSDF·단일 채널, 자리표시 뒤 교체)과 모드·ppem 선택은 글꼴 설계 6.5절이 정했고 `text::GlyphCache`(`FindOrAddDistanceField`·`RunPendingDistanceFields`)가 구현했다. UO1은 UI 쪽 연결이다.

- **모드 고르기.** UI 텍스트 경로(`FontText`)가 글꼴 설계 6.5절 규칙대로 `GlyphKey::mode`·`distanceFieldPpem`을 채운다: `ui.font.distance_field_enable`(UE `UI.SlateSDFText.Enable`, `FontCache.cpp` 78–93행)이 꺼져 있으면 Bitmap, 켜져 있으면 face 설정의 모드와 `ui.font.distance_field_mode`·`ui.font.distance_field_level`. 기본은 UE처럼 Bitmap이다. face 설정을 든 Font 자산은 FT3이므로, 그 전에는 조합 글꼴 항목의 face 설정을 쓴다(글꼴 설계가 정한 이름을 따른다).
- **그리기 종류.** 글리프 내용 종류는 Alpha·Color·DistanceField 셋이고, 단일 채널 거리장(Sdf·SdfApproximation)은 Alpha에 들어가 `CachedGlyph::distanceField`로 구분된다(`GlyphRaster.h`·`GlyphCache.cpp`). UiRender는 UE `ElementBatcher.cpp` 3524–3536행대로 고른다.
  - Alpha이고 거리장 표시가 없으면 글자 Alpha(지금 경로), Color면 컬러 글자.
  - Alpha이고 거리장 표시가 있으면 `Sdf` 픽셀 모드.
  - DistanceField(MTSDF)면 `Msdf` 픽셀 모드. 단 외곽선이 있고 외곽선 모서리가 mitered가 아니면 MTSDF의 실제 거리 채널을 쓰는 `Sdf` 모드.
  - 외곽선 글리프는 별도 래스터가 아니라 같은 거리장에 외곽선 bias(UE `EmOutlineSize`, 3441–3460행)를 정점에 실어 그린다.
  - 정점은 UE `SdfData`와 같은 값(화면 픽셀당 거리 범위 — spread·배율·bias)을 싣는다. spread·pixel spread·bias가 다르면 batch를 나눈다(3504행). 기울임 글리프는 정점 shear로 기울이고(3793–3801행), 거리장 정점은 픽셀 반올림을 하지 않는다(3804–3806행).
  - 셰이더는 `UiDistanceFieldText.rsf`에 UE `SampleFontSignedDistance`·`GetFontSignedDistanceOpacity`(같은 `SlateElementPixelShader.usf`) 대응 함수와 `Sdf`·`Msdf` 픽셀 모드를 둔다(`GetFontSignedDistanceData`는 머티리얼 글자용이라 UI 머티리얼 글자가 올 때 옮긴다).
- **거리장을 만들 수 없는 글리프.** UE는 `bSupportsSdf`가 거짓이면 그 글리프를 그리지 않는다(`FontCache.cpp` 1480–1484행, `ElementBatcher.cpp` 3438–3439행). Rocks는 비트맵으로 대신 그린다(`GlyphCache.cpp` — 글자가 사라지지 않게). 20.12절 의도한 차이다.
- **생성 일정.** 자리표시 글리프는 바로 그리고, 생성 작업은 Task에서 `RunPendingDistanceFields(예산)`로 돈다. 바뀐 텍스처는 다음 `GlyphCacheTextures::Upload`가 올리고 텍스트 요소는 다시 그린다(무효화 — 자리표시와 metric이 같아 배치는 바뀌지 않는다).
- **구현 규칙(UO1).** 둘로 나눈다.
  - **UO1a 그리기 경로.** UiCore `PaintDistanceField { mode(None·Sdf·Msdf), multichannel, pixelSpread, emSpread, bias, emSize }`를 `PaintGlyph`·`PaintBox`·`DrawCommand`에 둔다. 값은 글자 쪽이 `CachedGlyph`(em 안·바깥 spread, 거리장 ppem)에서 채운다: emSpread = 안 + 바깥, pixelSpread = emSpread × ppem, bias = 바깥 ÷ emSpread(채움), emSize = 로컬 단위 em 크기(배율 1 ppem). 외곽선은 `TryAddGlyphOutlineRun`이 같은 사각형·페이지에 bias를 외곽선 em ÷ emSpread만큼 낮춰 기록한다 — 외곽선 em = 외곽선 두께 ÷ emSize이고, 축 정렬 등배율 변환이면 두께를 그 배율 화소로 반올림한다(UE `RoundToFloat(OutlineSize × FontScale) ÷ TargetPpem`, 3447–3461행). 외곽선 모드는 MTSDF이고 mitered가 아니면 `Sdf`(실제 거리 채널), 아니면 채움과 같다(3530–3532행). 값 검사(유한, spread·emSize > 0, 모드 범위, `Msdf`면 multichannel)는 두 run이 하고 어긋나면 InvalidArgument다. `multichannel`은 텍스처 내용이 MTSDF인지다(단일 채널 거리장은 Alpha 페이지 R8, MTSDF는 linear RGBA8 — `GlyphCacheTextures`가 이미 그렇게 만든다). `TryAddGlyphRun`은 거리장 글리프를 화소에 맞추지 않고 다시 래스터하지도 않는다(크기와 무관). `DrawBatch`는 거리장 값이 같은 명령끼리만 묶는다(UE 3504행 batch 나눔과 같다 — 둥근 상자처럼 명령 단위 상수). UiRender는 `UiDistanceFieldText.rsf`의 `UiSdfTextPixel`·`UiMsdfTextPixel`을 고르고(텍스처 읽기 방식이 아니라 명령의 거리장 모드로 — 단일 채널 거리장은 비트맵과 같은 R8 페이지다) 상수 `UiDistanceFieldConstants`를 (0.5 × pixelSpread, 0.5 × pixelSpread, bias, emSpread)와 채널 선택(multichannel이면 1 — UE `ShaderParams2.x`)으로 채운다(UE 3586–3599행). UE는 xy에 페이지 크기 역수를 CPU에서 곱하지만 렌더러는 페이지 크기를 모르므로 셰이더가 `GetDimensions`로 나눈다(같은 값). 시험은 batch 나눔·상수 계산·셰이더 등록·거리장 글리프 화소 맞춤·다시 래스터 없음·외곽선 bias와 모드·값 검사다.
  - **UO1a 리뷰 반영.**
    - bias는 0보다 크고 1보다 작아야 그릴 수 있다. 채움 bias = 바깥 ÷ (안 + 바깥)은 늘 그 안이다. 외곽선 bias가 0 이하이면 거리장 바깥 spread가 외곽선보다 좁은 것이다. 그러면 페이지 끝 0 texel이 반투명·불투명 사각형이 된다. UE는 외곽선 두께로 바깥 spread를 넓혀 이런 값이 나오지 않는다(`FontCache.cpp` 1348–1349·1406–1416행). 그래서 계약 위반으로 InvalidArgument를 내고 원인을 Error 로그로 남긴다. 정상 경로에서는 UO1b2가 외곽선 글리프를 외곽선이 든 키로 resolve하므로 이 값이 나오지 않는다.
    - 같은 글자는 프레임마다 다시 기록되므로 거리장 계약 위반 Error는 프로세스에 처음 한 번만 남긴다(`ReportGlyphOutlineFailure`와 같다). 거절(InvalidArgument)은 매번 한다. 투명한 외곽선(색 a = 0)은 그리지 않으므로 두께를 보지 않는다(UO1b 리뷰 nit).
    - 공개 `TryAddBox`로 들어온 거리장 상자도 `RecordBox`가 같은 값 검사를 한다. resource가 있어야 하고, 보통 사각형 그리기(`PaintBoxKind::Box`, 둥근 상자·머티리얼 아님)여야 한다. 어긋나면 InvalidArgument다. 둥근 상자나 선이 그리기 종류 우선순위에서 거리장을 조용히 이기지 않게 하려는 것이다.
    - `DrawBatch`는 셰이더가 쓰는 값(모드·multichannel·pixelSpread·emSpread·bias)만 비교해 묶는다(UE 3504행은 EmSpread·PixelSpread·Bias). `emSize`는 기록 쪽 외곽선 계산용이라 비교하지 않는다. `CacheRoot` 자리 갱신은 struct 전체를 비교한다.
    - 시험을 더한다. 거리장 그리기 종류는 기록 장치에서 거리장 상수(48 byte)가 묶이는지로 단언한다(AlphaMask 읽기 R8 페이지 + `Sdf` 명령 → SdfText). Sdf와 Msdf는 다른 pipeline이다 — 렌더러는 같은 pipeline을 다시 묶지 않으므로 두 거리장 명령 사이에 SetPipeline이 있어야 한다. CacheRoot는 거리장 값만 바뀐 상자를 자리 갱신하지 않는다. 값 검사 음성 시험에 pixelSpread 0·음수, emSpread·emSize inf, bias 0·1, 두꺼운 외곽선을 넣는다. 셰이더 계산은 UO3 픽셀 비교와 UO1b4 갤러리 스냅샷이 본다.
  - **UO1b 글자 쪽.** 넷으로 나눈다.
    - **UO1b1 설정·모드 선택.**
      - TextLayout `FontDistanceFieldSettings`(글꼴 설계 4.2절 모양: enabled, sdfPpem·msdfPpem {low, medium, high}, overrideModes·modeOverride)를 `FontFaceDesc::distanceField`에 둔다. FT3 Font 자산이 오면 FontFace 자산이 채운다.
      - `ResolvedCompositeFont::DistanceFieldSettings(face)`는 그 face를 연 entry의 설정을 준다. 이 글꼴이 연 face가 아니면 null이다.
      - CVar는 UiWindowHost `RegisterUiFontSettings`가 등록한다. 이름·기본값은 UE와 같다.
        - `ui.font.distance_field_enable`: bool, 기본 true(UE `UI.SlateSDFText.Enable`).
        - `ui.font.distance_field_mode`: `FontRasterMode` enum, 기본 Bitmap(UE `UI.SlateSDFText.RasterizationMode`). 이름 표는 TextLayout `CVarEnumNames(FontRasterMode)`(ADL)이고, 이름은 ASCII 대소문자를 가리지 않는다. 모르는 이름은 쓰기가 거절되어 값이 그대로다. UE는 문자열 변수라 모르는 값이면 Warning 뒤 Bitmap이다(`FontFace.cpp` 36–57행) — 20.12절 의도한 차이(리뷰 L1).
        - `ui.font.distance_field_level`: int32, 기본 2(UE `UI.SlateSDFText.ResolutionLevel`). 범위를 자르지 않고 UE처럼 1 이하는 low, 3 이상은 high로 고른다.
      - CVar 값은 `ReadUiFontRasterPolicy()`가 `FontRasterPolicy`로 읽는다. 설정 문맥이 묶인 스레드에서만 읽을 수 있으므로 정책은 공급자로 받는다: `UiWindowSet::SetFontRasterPolicySource(Delegate<FontRasterPolicy()>)`. UiWindowSet은 글꼴 언어 맞추기와 같은 자리(창마다 그리기 앞 — `SyncFontCulture` 옆)에서 공급자 값을 `FontText::SetRasterPolicy`로 넘긴다. 공급자가 없으면 정책을 바꾸지 않는다(FontText 기본 — 모드 Bitmap). 호스트(UiDemo, Strata 셸)는 `ReadUiFontRasterPolicy`를 건다. FontText·UiWindowSet 시험은 정책 값을 직접 준다.
      - face 모드는 UE `UFontFace::UpdateDeviceRasterizationSettings`(`FontFace.cpp` 384–425행)와 같은 규칙이다.
        - Bitmap이 되는 경우: face 설정이 꺼짐, 켜기 CVar가 꺼짐, 모드 CVar가 Bitmap.
        - 그 밖에는 모드 CVar 값이고, overrideModes면 modeOverride 표를 거친다.
        - ppem은 최종 모드가 Msdf면 msdfPpem, 아니면 sdfPpem에서 level로 고른다(1 이하 low, 3 이상 high, 나머지 medium).
      - 정책이 바뀌면 `ShapingGeneration`이 오르고 UiWindowSet이 모든 창의 셰이핑을 무효로 해 다음 배치가 새 방식의 글리프를 쓴다. 같은 정책이면 아무것도 하지 않는다. UE는 모드·해상도 CVar를 FontFace `PostLoad`·`PostEditChangeProperty` 때만 반영하고(`FontFace.cpp` 384–425행 `UpdateDeviceRasterizationSettings` 호출처), 켜기 CVar만 바뀔 때 cache flush를 요청한다(`OnSlateSdfTextEnablementChanged`). Rocks는 세 값 모두 다음 그리기부터 반영한다 — 20.12절 의도한 차이(리뷰 L2).
      - 옛 모드·ppem의 cache 항목은 그대로 남는다(키가 달라 다시 쓰이지 않는다). FontText는 지금 `GlyphCache::AdvanceFrame`을 부르지 않아 프레임 경계 flush가 없다. 그래서 정책 변경이 flush를 요청해도 비워지지 않는다. flush 연결은 UT2 밖으로 남긴다(49.6절).
      - 프로젝트 설정(UE `bEnableDistanceFieldFontRasterization`)에 대응하는 설정은 두지 않는다. face 설정과 CVar 둘로 정한다(Font 14.8절).
    - **UO1b2 거리장 글리프 기록.**
      - FontText는 셰이핑 때 face 모드로 `GlyphKey::mode`·`distanceFieldPpem`을 채운다(배율 1, 외곽선 없음).
      - cache가 거리장 글리프를 주면 `PaintGlyph`를 다음처럼 채운다.
        - 사각형: quad bearing·크기(가장자리 반 화소를 뺀 값).
        - uv: 칸 안쪽 반 texel(UE `StartU + 0.5`·`USize − 1`).
        - `distanceField`: 모드는 Msdf면 `Msdf`, 아니면 `Sdf`. multichannel = 내용이 DistanceField. emSpread = 안 + 바깥, pixelSpread = emSpread × `GlyphKey::distanceFieldPpem`(거리장 해상도 — 목표 ppem이 아니다, UE `PixelSpread = EmSpread × SdfPpem`, `ElementBatcher.cpp` 3457행, 리뷰 L6), bias = 바깥 ÷ emSpread, emSize = 목표 ppem ÷ 배율.
      - 거리장을 만들 수 없어 비트맵이 오면 보통 글리프다.
      - `ResolvedGlyph`에 `distanceField`를 더한다(`PaintDistanceField`는 `GlyphResolver.h`로 옮긴다).
      - `TryAddGlyphRun`은 거리장 글리프도 `GlyphRasterScale`이 0이 아니면 resolver로 그 배율의 글리프를 받는다. UE는 그릴 때마다 `FontScale`로 spread를 정한다(`GetSdfGlyphFontAtlasData`). 받은 offset·크기는 배율로 나눠 놓고 반올림하지 않는다. 받은 글리프가 거리장이 아니면(만들 수 없는 글리프) 비트맵처럼 화소에 맞춘다. 배율은 그리는 변환의 배율(`GlyphRasterScale` — render 변환 포함)이다. UE는 layout 변환 배율(`FontScale` = `LayoutTransform.GetScale()`, `ElementBatcher.cpp` 1259·1601행)이라 render 변환으로 키운 거리장 글자는 spread가 화면 화소와 맞지 않는다. Rocks는 비트맵 글자와 같은 배율 규칙을 쓴다 — 20.12절 의도한 차이(리뷰 L3).
      - `TryAddGlyphOutlineRun`은 거리장 글리프를 그 배율(0이면 1)과 외곽선으로 resolve한다. 그래서 바깥 spread에 외곽선이 든다(UE 1349행).
        - 외곽선 em은 그 resolve 배율로 계산한다: Round(두께 × 배율) ÷ (emSize × 배율) = UE `RoundToFloat(OutlineSize × FontScale) ÷ TargetPpem`. 정수 목표 ppem까지 같다(리뷰 L1).
        - resolver가 없는 거리장 글리프는 UO1a 규칙(변환 배율로 반올림)을 그대로 쓴다.
      - 채움과 외곽선은 cache의 spread 범주로 한 거리장을 나눠 쓴다(UE `FSdfGlyphEntryKey`·`GetSdfGlyphFontAtlasData`, `FontCache.cpp` 181–185·1396–1456행 — 리뷰 L4).
        - `GlyphCache`의 거리장 키는 (face, 글리프, 채널, 거리장 ppem, spread 범주 = floor(ln(바깥 spread)))다. 안쪽 spread는 키에 넣지 않는다(UE와 같다).
        - 찾은 항목의 spread가 요청의 안·바깥 spread 이상이면 그대로 쓴다. 모자라면 둘 중 큰 spread로 새로 만들어 항목을 바꾼다(같은 범주라 키는 그대로다). 옛 칸은 flush까지 남는다(이미 기록된 그리기가 쓸 수 있다).
        - 옛 칸의 생성 작업은 끝나면 제 칸을 채우지만, 항목이 지금도 그 칸(텍스처·사각형)을 가리킬 때만 pending을 푼다. 바뀐 항목은 제 작업이 푼다.
        - 그래서 다시 resolve하는 배율(축 정렬, 1이 아님)에서는 외곽선 글자의 채움도 외곽선 run이 넓힌 거리장 하나를 쓴다(채움이 먼저 resolve된 첫 프레임만 좁은 거리장). 배율 1·회전에서는 채움이 셰이핑 때 받은 좁은 칸을 다시 셰이핑할 때까지 쓰고 외곽선은 넓힌 칸을 쓰므로 거리장이 둘이다(UE는 늘 하나 — 거리 0 경계가 같아 화면은 같다, 리뷰 L2). 거리장을 만들 수 없는 글리프는 spread와 무관하게 비트맵이다.
        - 넓히다 실패하면(생성 실패·텍스처 상한) 있던 좁은 항목을 두고 그 요청만 실패로 돌려준다: 생성 실패는 그 요청을 비트맵으로, 상한은 invalid로(UE FontCache 1570–1574행, 리뷰 L1). 실패는 항목에 적어 flush까지 다시 넓히지 않는다(UO1b3 리뷰 L1): 생성 실패는 spread와 무관하게 늘 실패하고, 상한은 flush 전에는 풀리지 않는다. UE는 상한 검사가 페이지를 만들기 전이라 다시 시도가 싸지만 거리장 근사 생성은 매번 한다 — Rocks는 적어 두고 건너뛴다.
        - 새 페이지·atlas 밖 텍스처는 텍스처 수 상한을 먼저 보고 만든다(UE 1570–1579행처럼 상한이면 할당 없이 invalid — UO1b3 리뷰 L1).
        - 글리프 run 기록은 중간 글리프에서 실패하면 앞 글리프까지 되돌린다(run 전체가 기록되거나 하나도 기록되지 않는다 — 리뷰 L3). 조합 글꼴은 face → 거리장 설정 표를 만들 때 세운다(글리프마다 찾는다 — 리뷰 L4). 정책이 둘 다 꺼짐이면 모드·등급이 달라도 다시 셰이핑하지 않는다(nit).
    - **UO1b3 기울임.**
      - `FontStyle::skew`(UE `FSlateFontInfo::SkewAmount`, 기본 0)를 둔다. 셰이핑한 글리프가 skew로 래스터한 배율 1 비트맵과 `PaintGlyphSource::skew`를 들므로 `SameShaping`에 넣는다(바뀌면 다시 셰이핑 — UE도 skew는 셰이핑 결과 `FShapedGlyphFaceData::FontSkew`의 일부다, SlateTextShaper.cpp 452행). 유한하지 않은 skew는 `TextLabel::BindText`·PaintList가 InvalidArgument로 거절한다. 범위는 UE `GetClampSkew`처럼 ±5로 FontText가 자른다(SlateFontInfo.cpp 242–245행).
      - 리치 텍스트 run 양식(`RichTextRunStyle::skew`)도 다른 글꼴 값처럼 겹쳐 run 글꼴에 넣는다. skew를 모르는 기본 `TextShaper`는 skew ≠ 0을 Unsupported로 거절한다(자간·typeface와 같다).
      - 비트맵 글리프는 `GlyphKey::skew`로 래스터한다(FreeType 변환 — 이미 있다).
      - 거리장 글리프는 기울이지 않은 거리장을 정점 shear로 기울인다(UE 3793–3801행): x += skew × (기준선 위 높이). 거리장 키에는 skew가 없어 skew가 달라도 한 거리장을 쓴다. PaintList가 상자 배치 변환을 {1, −skew, 0, 1, x + skew × (기준선 − y), y}로 한다(기준선은 펜 위치 y = position + penOffset). 채움 run과 외곽선 run의 거리장 상자 모두 넣는다(UE는 두 pass가 같은 정점 경로 — 리뷰 L5).
      - 거리장을 만들 수 없어 비트맵이 온 글리프는 `GlyphKey::skew`로 래스터한 비트맵이므로 shear를 넣지 않는다(두 번 기울지 않게).
      - shear 기준선은 `position + penOffset`이므로 skew ≠ 0인 거리장 글리프를 만드는 생산자는 `penOffset`에 펜(기준선) 위치를 넣어야 한다(`PaintGlyphSource::skew` 주석 — UO1b3 리뷰 L2). 기본 `TextShaper`는 유한하지 않은 run skew를 먼저 InvalidArgument로 거절하고 그 뒤 skew ≠ 0을 Unsupported로 거절한다(FontText·BindText와 오류 종류를 맞춘다 — 리뷰 nit).
      - FontText는 글꼴 지정(run이면 run 글꼴)의 skew로 래스터하고 `PaintGlyphSource::skew`에 넣는다. resolve는 source의 skew로 키를 만든다.
    - **UO1b4 생성 일정·갤러리.**
      - `GlyphCache`는 생성과 반영을 나눈다(UE도 atlas 쓰기는 소유 스레드 `UpdateCache`에서 한다 — `FontCache.cpp` 1874–1905행).
        - `GenerateDistanceFields(maxJobs)`: 어느 스레드에서나, 여러 생성기가 함께 불러도 된다. 남은 작업을 꺼내 잠금 밖에서 거리장을 만들고, 결과(화소)를 잠금 안에서 완료 목록에 둔다. 페이지는 건드리지 않는다. 작업을 꺼낼 때 완료 목록 자리를 생성 중인 작업 몫까지 예약한다(결과를 둘 자리가 없어 잃지 않게). 할당 실패로 작업을 대기 목록에 되돌리지도 못하면 그 항목의 pending을 풀고 자리표시를 쓴다(Error 로그 — 리뷰 L3).
        - `CommitDistanceFields()`: 소유 스레드(게임 lane)에서 부른다. 완료 목록의 결과를 자리표시 칸에 쓰고(페이지 dirty) 항목의 pending을 푼다. flush 뒤의 결과는 버린다. 반영한 결과 수를 돌려준다.
        - 텍스처 상한 경고는 flush마다 처음 한 번만 남긴다(리뷰 nit).
        - `RunPendingDistanceFields(maxJobs)`는 두 함수를 차례로 부르는 소유 스레드용 묶음이다. `PendingDistanceFieldCount()`는 대기·생성 중·반영 대기를 모두 센다. flush는 대기·완료 목록을 비운다(생성 중인 결과는 세대가 달라 버려진다).
      - FontText는 worker 하나짜리 `WorkerScheduler`를 Initialize 때 띄운다. 남은 작업이 있으면 Task 하나에서 `GenerateDistanceFields(DistanceFieldJobBudget)`를 돌린다(한 번에 Task 하나). Task는 생성만 하고, 끝나면 게임 lane의 대기를 깨운다(`platform::WakeMessageWait`). 실패한 Task는 실패 전에 만든 결과(`GlyphCache::GeneratedDistanceFieldCount()`)가 있을 때만 깨운다 — 할당 실패가 이어지면 깨움·Pump·다시 띄움이 쉬지 않고 돌기 때문이다(반영하면 그 수가 0이라 깨움이 이어지지 않는다, 다음 Step의 Pump가 다시 띄운다 — 2d0e4f3c7 리뷰 L4, 415b89bdb 리뷰 nit). 업로드·반영·다시 그리기 요청은 Task에서 하지 않는다. 완료는 Task handle 상태로 본다(따로 atomic을 두지 않는다).
      - `FontText::PumpDistanceFields()`(게임 lane): 끝난 Task를 거두고(실패는 Error로 남기고 다음 Task가 남은 작업을 다시 한다), `CommitDistanceFields`로 결과를 반영하고, 남은 작업이 있고 Task가 없으면 다음 Task를 띄운다. 같은 오류로 이어 실패한 Task는 처음 한 번만 Error로 남긴다(성공하면 다시 남긴다 — 리뷰 L4). FontText의 allocator는 생성 Task도 쓰므로 병행 Allocate·Deallocate를 지원해야 한다(`WorkerScheduler`와 같은 요구). 반영한 글리프가 있으면 참이다. FontText 소멸은 scheduler를 먼저 멈춘다(실행 중 Task는 끝날 때까지 기다린다).
      - UiWindowSet은 Step 맨 앞과 끝(그리기 제출 뒤)에서 Pump를 부른다. 끝의 Pump는 그 Step의 배치·기록이 만든 작업의 Task를 바로 띄운다(다음 Step까지 기다리면 Run이 대기 상한만큼 잔다 — 리뷰 L2). 반영하면 반영 횟수가 오르고, 창마다 마지막으로 그린 반영 횟수와 다르면 그 창을 다시 그린다(머티리얼 값 갱신과 같은 repaint 길). `IdleWaitMilliseconds`는 그릴 수 있는 창(최소화·크기 0·닫기 요청이 아닌 창) 가운데 마지막으로 그린 반영 횟수가 지금과 다른 창이 있으면 0이다 — Step 밖(바깥 Step 안의 모달 루프 등)에서 반영해도 창마다 본다(2d0e4f3c7 리뷰 L3). 막는 작업의 모달 프레임(`PumpModalFrame`)도 창 차례 앞에서 Pump를 부른다 — 반영했으면 맨 위 모달을 다시 그리고 나머지 창은 반영 횟수로 다음 Step에 그린다(리뷰 L1). 그 그리기의 `FontText::Upload`가 바뀐 페이지를 올린다. 자리표시와 metric이 같으므로 다시 셰이핑하지 않는다. Pump 실패는 오류 종류가 바뀔 때 Error로 남기고 Step은 계속한다(글리프는 자리표시로 남는다). 생성 Task가 있으면 Run의 대기는 Task가 깨운다.
      - `FinishPendingDistanceFields()`는 명시 gate다(게임 lane). 진행 중 Task가 있으면 그 완료를 기다리고(Task 대기 — 시간 대기 없음), 남은 작업을 `PendingDistanceFieldCount() == 0`까지 호출 스레드에서 돌린 뒤 바뀐 페이지를 올린다. 스냅샷 캡처가 `Upload` 대신 부른다.
      - 거리장 견본은 UiDemo 스냅샷 `Gallery-DistanceFieldText.ppm`으로 둔다: Msdf, Sdf, 외곽선, 확대(배율 층 2배 — 그 배율로 다시 resolve), 회전(render 변환 15도), 기울임(skew 0.3). 견본은 제 FontText(견본 글꼴)를 쓴다: Roboto Regular를 거리장 설정을 켜 `Regular`로, 같은 face를 재정의 표 Msdf → Sdf로 `Light`에 둔다(견본 안에서 Sdf 행은 `Typeface::Light`). 정책은 견본이 정한다(켬·Msdf). `FontStyle`이 조합 글꼴을 고를 수 없어(typeface 열거만 — 글꼴 자산 FT3 전) 갤러리 창의 글꼴(도구 글꼴 묶음)에 견본 face를 넣지 않는다. 그래서 Text 탭 대화형 견본은 FT3 뒤로 남긴다(49.6절). UiDemo 창은 CVar 정책 공급자를 그대로 쓴다. 모든 스냅샷 캡처는 `Upload` 대신 `FinishPendingDistanceFields`를 부른다.
- **시험(CPU).** FontText 거리장 경로(실제 Roboto — 정책·face 설정으로 모드, 배치 값 uv·위치·spread·bias·emSize, 배율·외곽선 resolve, skew 자르기·source 값, 비트맵 skew 래스터 — 리뷰 M1), cache 넓히기 실패(상한·생성 실패에 있던 항목 유지), run 기록 실패 되돌림, 모드 선택(켜기 CVar 꺼짐 → Bitmap, 기본 Bitmap, 설정·CVar 우선순위, 재정의 표, 등급 경계, 잘못된 설정), CVar 등록·읽기(이름 대소문자, 모르는 이름), 조합 글꼴 face별 설정 찾기·거절, UiWindowSet 정책 공급자(바뀌면 다시 셰이핑, 같으면 그대로), cache spread 범주(같은 범주 넓히기·다른 범주 따로·옛 칸 작업이 pending을 풀지 않음), 그리는 배율 resolve와 외곽선 bias, 내용 종류·거리장 표시·외곽선 모서리 → 픽셀 모드, batch 나눔 조건, 기울임 shear, 자리표시 → 교체 뒤 다시 그리기(생성·반영 분리, Pump가 Task를 띄우고 거둠, Finish gate 뒤 pending 0, flush가 완료 목록을 버림, UiWindowSet Step이 반영 뒤 모든 창을 다시 그리고 바로 다음 조용한 Step은 그리지 않음, 모달 프레임이 Task를 띄우고 반영해 모달을 다시 그림), 넓히기 실패 기록(flush까지 다시 만들지 않음), 상한에서 페이지를 만들지 않음, 거리장을 만들 수 없는 글리프는 비트맵. **시험(GPU).** UO3 장면에 거리장 글자(Msdf·Sdf, 외곽선, 확대·회전·기울임)를 넣는다(FV15 거리장 셰이더 픽셀 비교).

### 49.3 텍스트 장면(UO2 — UV5 나머지·UV8 글꼴 구성)

- **줄바꿈 culture.** `FontText`는 줄 경계를 이미 든 문맥 culture(`culture_` — 앱 TextContext 언어 사슬)로 구하고, culture가 바뀌면 있는 문맥 갱신 무효화(`UiFramework_BoundLabelIsResolvedAgainWhenTheHostContextChanges`와 같은 길)로 다시 줄을 나눈다. UE는 OS 기본 culture(`GetDefaultCulture` — `Internationalization.h` 117–123행)의 ICU 반복자를 복제하고(`ICUBreakIterator.cpp` 60행), `FTextLayout`이 처음 줄을 나눌 때 한 번 만들어 계속 쓴다(`TextLayout.cpp` 1173–1177행). 그래서 UE는 앱 언어를 바꿔도 줄 규칙이 OS 언어 그대로다. Rocks는 표시 언어의 줄 규칙을 쓴다 — 20.12절 의도한 차이(개선)다.
- **줄바꿈 위치 장면.** 고정 시험 글꼴(글꼴 FT1e 시험 글꼴 — 한글·라틴·아랍 글리프)로 폭을 바꿔 가며 실제 shaping 경로(TextLabel 자동 줄바꿈)의 줄 시작 위치를 기록한다. 문장은 한국어만, 영문만, 한국어·영문 혼합, 영문·아랍어 혼합(시각 순서와 줄 경계), 공백 없는 긴 단어(강제 나눔)다. 기대값은 ICU 줄 규칙(UAX #14 — Rocks와 UE가 같은 ICU)에 근거해 적고, culture에 따라 달라지는 경우(한국어 `ko`와 빈 culture) 한 장면을 둔다.
- **IME 조합 중 줄바꿈.** 여러 줄 `EditableText`에서 조합 문자열이 줄 끝을 넘는 장면.
  - 후보 창 경계(`GetTextBounds`)는 UE `FSlateEditableTextLayout::FTextInputMethodContext::GetTextBounds`(`SlateEditableTextLayout.cpp` 4176·4201–4211행)를 따른다: 범위가 한 줄이면 두 caret 사이, 여러 줄이면 x는 0·너비는 글 영역 전체(`GetDrawSize().X`)다. 세로는 Rocks가 시작 줄 위부터 끝 줄 아래까지로 둔다. UE 식(`Position.Y = BeginPosition.Y - BeginLineHeight`, `Size.Y = EndPosition.Y - Position.Y` — 4198–4211행)은 `GetLocationAt`이 줄 위쪽을 돌려주므로(`TextLayout.cpp` 1632–1664행, `SlateTextRun.cpp` 246–256행) 시작 줄 한 줄 위부터 끝 줄 위까지가 되어 후보 창이 조합 글자를 덮을 수 있다 — 20.12절 의도한 차이. 지금 Rocks `EditableText::GetTextBounds`는 여러 줄도 두 caret의 x 범위만 감싸므로 고친다.
  - 조합 밑줄은 UE 조건(`SlateEditableTextLayout.cpp` 2788–2797행)을 따른다: 조합이 한 hard line 안에 있고 커서가 조합 범위 안일 때만 그리며, soft wrap으로 나뉜 줄마다 밑줄이 나온다. 장면: soft wrap을 넘는 조합(줄마다 밑줄), hard line을 넘는 조합(밑줄 없음), 커서가 조합 범위 밖(밑줄 없음).
  - 커서는 조합 끝이고, 확정 뒤 줄바꿈이 다시 계산된다.
- **UV8 글꼴 구성 대조.** 핵심 스타일(도구 프로그램)이 쓰는 조합 글꼴(`ToolFontSet` — Developer 모듈)의 typeface 이름·파일·보조 typeface·fallback을 UE `LegacySlateFontInfoCache.cpp` 111–122행과 `StarshipCoreStyle.cpp`의 글꼴 정의에 대조하는 시험을 둔다(4.2절 글꼴 항목). 게임 스타일은 typeface 이름(UE `UMGCoreStyle.cpp` `DEFAULT_FONT`)만 대조한다. 게임 실행의 조합 글꼴 파일은 Font 자산과 기본 글꼴 콘텐츠(글꼴 FT3·FT7)에서 오므로 파일 구성 대조는 FT7로 미룬다(49.6절).

- **구현 단계.** UO2를 셋으로 나눈다. 단계마다 리뷰어 하나가 확인한다.
  - **UO2a 줄바꿈 culture·줄바꿈 위치 장면.**
    - `FontText::Shape`의 줄 경계와 `FindWordBoundaries`(단어 경계 — 두 번 누름 선택·Ctrl 이동)를 글꼴 언어(`culture_`)로 구한다. 빈 culture는 ICU root 규칙(지금과 같다)이다. grapheme 경계는 언어와 무관하다(UAX #29 확장 grapheme — ICU에 언어별 규칙이 없다). `ShapeRuns`(문단 셰이퍼)는 이미 `options.culture` 또는 조합 글꼴 culture를 쓴다. UE `FBreakIterator::CreateWordBreakIterator`도 OS 기본 culture라 단어 경계도 20.12절 같은 차이에 든다.
    - culture를 바꾸면 `FontText::SetCulture`가 셰이핑 세대를 올리므로 모든 레이블이 다시 셰이핑하고 줄을 다시 나눈다(Localization 9.3절 LZ3f1 — 새 길을 만들지 않는다). ICU 로캘 이름 상한(63 byte)을 넘는 culture는 경계 찾기가 InvalidArgument로 실패한다(셰이핑 실패로 드러난다 — 조용히 빈 culture로 바꾸지 않는다).
    - ICU 79 데이터: root의 기본 줄 규칙은 `line.brk`(CSS strict — 작은 가나 같은 CJ 분류를 NS로, 그 앞에서 나누지 않는다)이고 `ja`·`ko`는 `line_normal.brk`(CJ를 ID로 — 그 앞에서도 나눈다)다. 한글 음절(H2·H3)은 두 규칙 모두 음절 사이에서 나눌 수 있다(UAX #14 LB31).
    - **줄 끝 공백은 걸친다(장면이 찾은 빈자리).** 지금 `TextLayoutModel`은 공백도 폭 맞춤에 넣어 "The quick "처럼 공백까지 재면 넘친다고 보고 한 단어 앞에서 나눈다(`TextCluster::resetAtLineEnd`를 채우는 셰이퍼도 없었다). UE는 줄 끝 공백을 뺀 폭(`FBreakCandidate::TrimmedWidth` — `TextLayout.cpp` 186·623행)으로 맞춤을 보고, 줄 폭은 내용 + 첫 줄 끝 공백이다(753–757행 — 커서가 공백 뒤에 설 자리). 그대로 따른다:
      - `text::IsWhitespace`·`IsWhitespaceCluster`(`TextLayout/Whitespace.h`)는 ICU `u_isWhitespace`(UE `FText::IsWhitespace` — `ICUText.cpp` 151–154행)와 같은 집합이다. 셰이퍼(FontText·문단 셰이퍼)는 공백뿐인 클러스터에 `TextCluster::whitespace`(옛 `resetAtLineEnd`를 바꾼 이름)를 켠다. 인라인 객체는 공백이 아니다.
      - 줄바꿈 폭이 있으면 공백 클러스터는 맞춤 판정을 하지 않고 걸친다(뒤 글자가 넘치면 공백 뒤 기회에서 나눈다).
      - 줄 폭은 UE 줄 view의 세 폭을 따른다. `TextLine::width`는 걸친 공백까지 그린 폭(UE `Size.X`)이다. `TextLine::justifyWidth`는 soft line이면 줄 끝 공백을 뺀 폭, hard line·마지막 줄이면 그린 폭이다(UE `JustificationWidth` — 766–773행). `TextLine::hangingCount`는 soft line 끝에 걸친 공백 클러스터 수다(hard line은 0).
      - 정렬은 `justifyWidth`로 남는 자리를 잰다(UE `JustifyLayout` 495–527행 — 오른쪽·가운데 정렬에서 걸친 공백이 글자를 밀지 않는다). 걸친 공백은 문단 방향의 보이는 끝에 놓인다 — 오른쪽에서 왼쪽 문단이면 걸친 공백만큼 왼쪽으로 옮겨 공백이 왼쪽 밖으로 나간다(UAX #9 L1 뒤 시각 끝).
      - 원하는 크기(`DesiredSize`)는 줄바꿈 폭이 있고 가장 넓은 그린 폭이 그것을 넘으면 내용 + 첫 줄 끝 공백 폭(UE `WrappedLineWidth` 753–757행 → `GetWrappedSize`), 아니면 그린 폭이다(UE `SlateEditableTextLayout.cpp` 3760–3766행). `TextLayoutModel::DrawWidth()`는 가장 넓은 그린 폭이고 편집 글의 스크롤 내용 폭이 쓴다(UE 3636행 `GetSize` — 걸친 공백 뒤 커서도 스크롤로 보인다). 레이아웃 실패(`Overflow` — float 범위)도 그린 폭으로 본다.
      - 가로 잘림(`TextLabel::IsTruncated` — 전체 글자 툴팁, 말줄임 여부, 리치 텍스트 링크)은 `TextLayoutModel::VisibleWidth()`(줄마다 `justifyWidth`의 최대 + 좌우 여백)로 본다. 걸친 공백만 폭을 넘은 줄은 숨은 글자가 없다(415b89bdb 리뷰 L2). 세로는 원하는 크기 높이다.
      - 말줄임 넘침 판정은 `justifyWidth`를 보고, 자르는 클러스터에서 걸친 공백(오른쪽에서 왼쪽 문단이면 시각 앞쪽 `hangingCount`개)을 뺀다(걸친 공백은 보이는 글자가 아니다).
      - 걸친 공백은 BiDi 수준을 문단 수준으로 되돌린다(UAX #9 L1 — 있던 처리가 이제 실제로 돈다).
      - UE는 공백을 빼고도 넘치는 줄(Word 정책 긴 단어)의 폭을 줄바꿈 폭으로 자르지만(759–764행) Rocks는 실제 폭을 둔다(말줄임·넘침 판정이 그 폭을 본다). 정렬 범위도 UE는 `max(그린 폭, view 폭)`이지만 Rocks는 줄바꿈 폭(없으면 레이블 폭)이다(20.12절). 시험(TextLayout): 공백 집합, 걸침·세 폭·`DrawWidth`, 표시 없는 옛 동작과의 차이, 오른쪽·가운데 정렬(soft line과 마지막 줄), 오른쪽에서 왼쪽 soft line의 걸친 공백 자리, 줄바꿈 폭 없음, L1.
      - L1 집합은 `IsWhitespace`(ICU `u_isWhitespace`)다. UAX #9 L1이 함께 되돌리는 isolate 표시(U+2066–2069)와 BN 분류 글자는 넣지 않는다 — 걸침 판정과 L1이 UE 줄 끝 공백 판정(`FText::IsWhitespace`)과 같은 집합을 보게 하려는 것이다(20.12절).
    - 시험(UiWindowHost — 실제 FontText·ICU, 조합 글꼴 기본 Roboto, 보조 NanumGothic(한글·가나 구간)·NotoNaskhArabic(아랍 구간)): 레이블 자동 줄바꿈(`SetLayoutOptions(0, Left, true)` → `ArrangeForWidth`)의 줄 시작 byte를 단언한다. 폭은 같은 글꼴로 잰 앞부분 폭 + 1이다(글리프 폭이 바뀌어도 장면 뜻이 그대로이게). 장면: 한국어만(공백 뒤 나눔, 음절 사이 나눔), 영문만(공백 뒤 나눔), 한국어·영문 혼합(영문 단어는 나누지 않고 한글은 음절에서), 영문·아랍어 혼합(줄 시작은 논리 순서, 아랍 클러스터는 시각 순서가 거꾸로·rightToLeft), 공백 없는 긴 단어(WordOrCluster는 클러스터에서 강제 나눔, Word는 한 줄로 넘침), culture(`"アアァ"`를 두 글자 폭에: 빈 culture는 `ア|アァ`, `ko`·`ja`는 `アア|ァ`, culture를 바꾸면 같은 레이블을 다시 셰이핑해 줄이 바뀐다).
  - **UO2b IME 조합 중 줄바꿈.** 위 IME 항목을 구현한다: `EditableText::GetTextBounds`(한 줄은 caret 사이, 여러 줄은 x 0·글 영역 전체 폭, 세로는 시작 줄 위~끝 줄 아래), 조합 밑줄 조건(한 hard line 안 + 커서가 조합 범위 안, soft line마다 밑줄), 커서는 조합 끝, 확정 뒤 다시 줄바꿈. 시험은 실제 FontText로 soft wrap을 넘는 조합·hard line을 넘는 조합·커서가 범위 밖인 장면이다.
    - 여러 줄 상자의 가로는 레이블 x 0부터 글의 그린 폭(`DrawWidth()` — UE `GetDrawSize().X`, 4207–4210행)이다. 레이블 기하 폭(보기 영역)이 아니다 — 줄바꿈 없는 편집기가 가로로 스크롤되면 둘이 다르다(415b89bdb 리뷰 L4). 비지 않은 범위의 끝 caret은 끝 앞 글자 쪽(trailing) 자리로 잰다 — soft line 끝에서 끝나는 범위가 다음 줄 첫머리로 가 여러 줄로 잡히지 않게(UE `GetLocationAt(End, false)`는 다음 줄 시작 — 20.12절 의도한 차이). 빈 범위는 leading 자리다. 세로 끝은 끝 caret 줄의 높이로 더한다.
    - 밑줄은 범위가 비었거나, 커서가 범위 밖(양 끝은 안으로 친다)이거나, 범위가 `\n`을 넘으면 그리지 않는다(UE 2788–2797행).
    - 편집 글의 스크롤 내용 폭은 `DrawWidth()`다(위 걸침 항목 — 2d0e4f3c7 리뷰 M2). 시험: 걸친 공백 뒤 커서가 편집 상자 안에 보인다.
    - 잃은 작업 해제(`AbandonDistanceFieldJob`)에 닿는 길: 생성기가 작업을 꺼내 잠금을 푼 사이 소유 스레드가 새 작업을 넣어 대기 목록 용량을 채우고, 그 생성이 메모리 부족이면 되돌림(`TryInsert`)이 늘리려다 실패한다(415b89bdb 리뷰 L1). 시험 `TextLayout_GlyphCacheAbandonsAJobItCannotRequeue`: 가짜 backend가 생성 중에 같은 cache에 글리프를 넣어 용량(첫 할당 4)을 채우고 이후 할당을 모두 실패시킨다 — 버린 항목은 자리표시·pending 풀림, 나머지 작업은 다음 생성이 만든다. 바깥 Step 안 모달 루프의 창별 반영 횟수는 모달 프레임 시험이 `IdleWaitMilliseconds`로 본다.
  - **UO2c UV8 글꼴 구성 대조.** 위 UV8 항목을 구현한다: `ToolFontSet`의 typeface 이름·파일·보조 typeface 구간·fallback을 UE 출처(`LegacySlateFontInfoCache.cpp` 111–122행, `StarshipCoreStyle.cpp`)에서 옮긴 표와 대조하는 시험, 게임 스타일 typeface 이름 대조(`UMGCoreStyle.cpp` `DEFAULT_FONT`).
    - `ToolFontSet::Layout()`(정적 표 — `ToolFontLayout`: 기본·대체 typeface의 face(이름·엔진 폴더 기준 경로·hinting), 보조 typeface(face·구간), 마지막 수단, ICU 데이터)이 구성이고 `Load`는 이 표로 조합 글꼴 설정을 만든다. 같은 경로는 한 번 읽어 함께 쓴다(Light·VeryLight, 한글 굵기 배치, 대체와 명시 대체).
    - UE에 맞춘 것: 기본 typeface 순서(UE 111–122행), VeryLight는 Light 파일을 `FontHinting::Auto`로, 보조 순서는 명시 대체(박스 그리기·블록·반각/전각) → 아랍 → 한글, 아랍 구간에 `ArabicMathematicalAlphabeticSymbols`(U+1EE00–1EEFF)를 더하고 구간 순서를 UE `APPEND_RANGE` 순서로, 한글 보조는 UE 에디터 `ko` 보조처럼 typeface 10개(Bold·BoldItalic·BoldCondensed·BoldCondensedItalic은 NanumGothic-Bold, Black·BlackItalic은 NanumGothic-ExtraBold, 나머지는 Regular). Bold·ExtraBold 파일은 `TestFontNanumGothic`에 같은 google/fonts commit에서 더한다.
    - 남는 차이(시험 표에 이유를 적는다): 파일 이름(Roboto 3의 `RobotoCondensed-Bold`, google/fonts 나눔고딕의 `-Bold`), 아랍 글꼴은 UI 변형(`NotoNaskhArabicUI`) 대신 google/fonts Noto Naskh Arabic 가변 글꼴, 한글 보조는 culture 없이 늘(33.14절), 일본어 `ja`·간체 `zh-Hans` 보조는 대체 typeface(DroidSansFallback)가 받고, Devanagari·Gurmukhi·Math·Emoji 에디터 보조는 FT3(49.6절).
    - 시험(EngineTests `Developer/ToolFontSet` — FoundationTests 목록에 더한다): `ToolFontSet_LayoutMatchesTheUeDefaultCompositeFont`(UE 표 — 이름·UE 파일 이름 대응·hinting·구간을 순서대로), `UiCore_TypefaceNamesMatchTheUeDefaultFont`(UiCore — Rocks `Typeface` 12개 이름이 UE 기본 typeface이고 게임 스타일 `UMGCoreStyle` `DEFAULT_FONT` 이름 — Regular·Mono·Bold·BoldCondensed·Light — 이 모두 있음), `ToolFontSet_LoadBuildsTheSpecFromTheLayout`(읽은 설정이 표와 같고 같은 파일은 data를 함께 씀).
  - **UO2c 리뷰 반영(개정 13).**
    - face 공유: `ResolvedCompositeFont`가 연 face를 `FontFaceDesc`(글꼴 data·sub face·hinting·layout·ascent/descent 재정의·거리장 설정) 같음으로 묶어 하나만 연다. `CompositeFontEntry::face`와 마지막 수단 face는 그 face를 가리키고, face → 거리장 설정 표도 face마다 한 번 넣는다. UE는 `FFontData` 같음으로 face·글리프 cache를 묶는다(`SlateCore/Private/Fonts/CompositeFont.cpp` 309–335행). 한글 보조 10개 entry가 face 셋(Regular·Bold·ExtraBold)을 쓴다. 시험 `TextLayout_CompositeEqualDescsShareOneFace`(같은 기술은 typeface가 달라도 한 face, hinting·거리장 설정이 다르면 다른 face).
    - 깨움과 완료 게시: Task 본문은 깨우기 직전에 `bodyFinished`를 release로 쓴다. Pump는 Task가 아직 Running이어도 이 값이 1이면 Task 대기(`WaitDistanceFieldTask` — 본문은 이미 돌아왔으므로 scheduler 마무리뿐)로 완료 게시를 받은 뒤 거두고 다음 Task를 띄운다. 그래서 깨어난 Pump가 Running을 보고 남은 작업을 대기 상한(1000 ms)까지 멈추는 경합이 없다. 시간 대기 없이 정해진다.
    - nit: 잃은 작업 시험은 대기 목록 첫 용량 4를 `GrowthCapacityWithin`으로 static_assert하고, `ToolFontSet::FaceEntryCount`는 typeface마다의 face 수 상수 합이다(표 크기는 `ToolFontSet.cpp`가 static_assert). 영어 UE 에디터는 `ko` 보조를 빼 한글을 DroidSansFallback으로 그린다는 차이를 시험 머리말과 33.14절에 적었다.

### 49.4 GPU 픽셀 비교(UO3 — UV6)

- **장면.** UV6 장면 전부: clip 5종(48장), 회전 render 변환, 겹친 Overlay layer, 지연 그리기(내용·팝업 층), OffscreenLayer, 거리장 글자(UO1), 모서리 둥근 상자·선·SVG 아이콘. 장면은 코드로 짓고 크기는 고정(예: 256×256)이다.
- **실행.** UiDemo `--pixel-check`가 각 장면을 offscreen render target에 그리고 읽어 와(UiLaneRenderer 읽기 — `WorldWidgetSelfTest`와 같은 길) 기준 이미지와 비교한다. 창 없이 돈다.
  - backend: 빌드에 들어간 장치마다(`--graphics` — D3D11·Vulkan, OpenGL이 링크된 빌드는 OpenGL도) 같은 기준 이미지와 비교한다.
  - lane: 렌더 lane Thread와 `--lane=inline` 두 방식이 같은 결과인지도 본다.
  - 읽기 형식: 모든 backend에서 같은 형식(sRGB 8비트 RGBA)으로 읽어 비교한다.
- **캡처 전 gate.** 캡처는 결과가 정해진 뒤에만 한다(시간 대기 금지).
  - 거리장: `PendingDistanceFieldCount() == 0`까지 `RunPendingDistanceFields`를 돌리고, 그 뒤 `GlyphCacheTextures::Upload`가 끝난 프레임을 그린다.
  - SVG atlas: 래스터 대기열이 빈 뒤 업로드한 프레임을 그린다.
  - 시간: 주입 시계를 고정해 caret 깜박임·애니메이션·툴팁 지연을 정한 상태로 둔다.
- **기준 이미지.** `Programs/UiDemo/Content/PixelReference/<장면>.png`. PNG 읽기·쓰기는 공용 RasterCodec을 쓴다. 처음 만들 때는 `--pixel-check --write-reference`로 쓰고, 쓴 이미지를 직접 열어 장면 의도대로인지 확인한 뒤 확정한다(사람 확인 단계를 두지 않는다 — 스냅샷 확인과 같다). 장면을 바꾸면 기준을 다시 쓴다.
- **허용치.** 채널 차이 상한과 다른 픽셀 비율 상한을 이름 있는 상수로 둔다(백엔드 래스터 차이 — 가장자리 AA). 넘으면 장면 이름·다른 픽셀 수·최대 차이·첫 위치를 로그로 남기고 차이 이미지를 `Saved/UiDemo/PixelCheck/`에 쓴다. 실패는 종료 코드 1이다.
- **clip 누수 셈.** 이미지 비교와 별도로 clip 장면은 장면마다 허용 영역 마스크(회전 clip·장벽 zone 포함, 의도적으로 clip을 벗어나는 지연 그리기·교차 없는 clip의 영역은 허용)를 두고, 마스크 밖 픽셀이 배경과 같은지를 센다. 회전 경계 둘레의 AA 띠(이름 있는 상수 폭)는 세지 않는다(축 정렬 정수 경계는 띠가 없다 — 개정 15). 기준 이미지가 잘못 확정돼도 clip 누수는 잡는다.
- **구현 규칙(개정 13).** UO3을 셋으로 나눈다. 단계마다 리뷰어 하나가 확인한다.
  - **UO3a 틀과 그리기 장면.**
    - 명령줄: `UiDemo --pixel-check`는 모든 장면을 그려 기준과 비교하고 끝난다(창을 만들지 않는다 — `--snapshot`처럼 오프스크린 장치, D3D11·D3D12는 WARP, Vulkan은 lavapipe). `--write-reference`를 함께 주면 비교 대신 기준을 쓰고 끝난다. 장치·lane은 기존 `--graphics=`·`--lane=inline`이 고른다(한 실행에 한 backend·한 lane — 모든 조합은 실행을 되풀이한다).
    - 파일: `Programs/UiDemo/Private/PixelCheck/` 아래 `PixelCheck.{h,cpp}`(실행·비교·결과 쓰기), `PixelScenes.{h,cpp}`(장면 표와 장면 짓기), `PixelCanvas.{h,cpp}`(받은 영역에 장면의 그리기 함수 하나를 부르는 요소 — 원하는 크기 0, 맞힘 없음), `PixelCompare.{h,cpp}`(화소 대조·허용치 상수·차이 그림). 허용 영역 마스크 `PixelMask.{h,cpp}`(사각형·볼록 사각형 채우기와 AA 띠 제외)는 UO3b에서 더한다. 저장소 루트 기준 경로는 `DemoFiles`의 `RepositoryPath`가 만든다.
    - 장면 표: 이름·크기(고정)·짓기 함수(요소 트리 루트를 돌려준다). 허용 영역 함수(없으면 누수 셈을 하지 않는다)는 UO3b에서 더한다. 이름은 기준 파일 이름(`<이름>.png`)이다. 장면 루트는 `Overlay`이고 `PixelCanvas`가 장면 전체를 받는다.
    - 그리기: 갤러리 캡처의 탭 그리기(`GalleryCapture.cpp` `Render` — 글꼴 culture 맞춤, `PrepareLayout`, 표면 기록, 배치 갱신, 아이콘 atlas 업로드, `FinishPendingDistanceFields`, `DrawAndCapture`)를 `DemoCapture`의 공용 함수 `SyncCaptureCulture`(글꼴 culture 맞춤)와 `RecordAndCapture`(표면 기록부터 읽기·atlas 프레임 넘김까지)로 옮겨 두 곳이 쓴다(이동 — 스냅샷 결과는 같다). 배치(`PrepareLayout`)는 부르는 쪽이 한다. 머티리얼 lease 정리는 갤러리만 넘긴다. 시계는 `ManualClock`을 고정해 넘긴다(caret·애니메이션·툴팁 지연이 정해진 상태).
    - 비교: RGBA8(sRGB, 위에서 아래)로 읽은 화소와 기준 PNG(`RasterCodec` `DecodePng`)를 채널마다 비교한다. 한 채널이라도 장치의 대조 허용치를 넘게 다르면 다른 화소이고, 다른 화소가 전체의 `PixelDifferentRatioLimit`를 넘으면 실패다. 값은 UO3c에서 backend 사이 실제 차이를 재서 정했다(개정 16 — 소프트웨어 D3D11·D3D12는 `PixelReferenceDeviceTolerance` 0, 다른 장치는 `PixelOtherDeviceTolerance` 4, 비율 0. 로그에 쓴 허용치를 남긴다).
    - 실패: 장면 이름·backend·lane·다른 화소 수·최대 채널 차이·첫 위치를 Error로 남기고 `Saved/UiDemo/PixelCheck/<이름>-<backend>-<lane>-actual.png`와 `-diff.png`(다른 화소는 빨강, 나머지는 원본 밝기의 회색)를 쓴다. 기준이 없거나 크기가 다르면 그 장면은 실패다(조용히 넘기지 않는다). 실패가 하나라도 있으면 종료 코드 1이다.
    - 기준 쓰기: `Programs/UiDemo/Content/PixelReference/<이름>.png`(`EncodePng`)다. 기준은 D3D11 WARP·lane Thread에서 쓴다(스냅샷 기준과 같은 장치). 다른 장치(backend가 D3D11이 아니거나 소프트웨어 장치가 아니거나 lane inline)에서 `--write-reference`를 주면 쓰지 않고 Error로 실패한다(개정 14 — 기준을 다른 장치 결과로 덮지 않게). 로그는 backend·adapter 이름·lane을 함께 남기고, 차이는 가장 큰 색(RGB)·알파 차이를 따로 남긴다(UO3c 측정에서 혼합 차이 원인을 가른다). 쓴 PNG를 직접 열어 장면 의도대로인지 보고 확정한다.
    - UO3a 장면: 모서리 둥근 상자(둥근 모서리·테두리·반투명 겹침), 선(굵기·AA·끝 모양), SVG 아이콘(도구 아이콘 몇 개 — 아이콘 atlas 업로드 gate), 회전 render 변환(15도, 가운데 피벗 — 상자·선. 회전한 글자는 UO3c 거리장 장면에서 본다), 겹친 Overlay layer(반투명 층 셋 — 추가 순서와 zOrder를 다르게 줘 zOrder가 앞뒤를 정하는지 본다). 장면 이름: `RoundedBoxes`·`Lines`·`VectorIcons`·`Rotation15`·`OverlayLayers`(128×96).
    - UO3a 측정(2026-12-16, 허용치 0·0): D3D11 WARP Thread·inline과 D3D12 WARP Thread는 다섯 장면 모두 기준과 같다(다른 화소 0). Vulkan lavapipe(llvmpipe, `GALLIVM_PERF=no_aos_sampling`)는 채널 차이 최대 1로 장면마다 42–1933 화소가 다르다(반투명 겹침이 가장 많다 — 혼합 반올림). 허용치는 UO3c에서 모든 조합을 잰 뒤 정한다.
  - **UO3b clip·층 장면과 누수 셈.**
    - 장면: clip 5종(48장 — 상속·경계·교차 없는 경계·항상·필요 시를 같은 트리에서 한 칸씩, 자식이 부모 경계를 넘게), 회전한 항상 clip 장벽 아래 교차 없는 clip, 지연 그리기(내용 층 장식·팝업 층 메뉴 — 팝업 층이 위), OffscreenLayer(표면 있음·없음 둘 다 clip 장벽 — 48.2.3절).
    - 허용 영역: 각 clip 칸의 경계(회전 clip은 볼록 사각형), 교차 없는 clip은 제 경계, 지연 그리기·팝업은 그 그리기 영역이다. 마스크 밖이면서 회전 경계(볼록 사각형)에서 `ClipMaskAntialiasBand`(화소) 넘게 떨어진 화소가 바탕(캡처 바탕색)과 `PixelLeakTolerance` 넘게 다르면 누수다. 축 정렬 사각형은 정수 경계라 scissor·채우기에 부분 덮임이 없어 띠를 두지 않는다(개정 15 — 1화소 scissor 오차도 누수로 잡는다). 누수가 하나라도 있으면 실패이고 누수 화소 수·첫 위치를 남긴다.
    - 구현(개정 14):
      - 파일: `PixelClipScenes.{h,cpp}`(장면 짓기·허용 영역 짝), `PixelMask.{h,cpp}`(화소 중심 기준 사각형·볼록 사각형 채우기, 체비쇼프 띠, 누수 셈). 장면 표 항목에 허용 영역 함수와 표면 기록(`PixelSceneSurfaces` — Record·Require·Skip. Skip이면 `RecordAndCapture`가 보관 표면을 기록하지 않아 OffscreenLayer가 자식을 창 목록에 바로 그린다. Require는 기록한 표면 pass(`RecordAndCapture`의 `surfacePasses`)가 없으면 실패다 — 개정 15, 표면 경로가 회귀해 표면 없는 경로로 그려도 그림이 같아 조용히 통과하지 않게)를 더한다.
      - 장면(`AnchorCanvas` 칸 배치, 칸은 단색 `PixelCanvas`로 채운다):
        - `ClipModes`(256×96 — 개정 15): 보통 clip 칸(세로 30..66) 안에 다섯 방식 칸(x = 8 + 50i, 세로 24..72, 너비 36)을 두고 자식이 칸에서 사방으로 (6, 12)씩 넘친다. 칸 사이 14화소가 넘침보다 넓어 칸마다 왼쪽 넘침이 옆 칸 허용 영역에 가리지 않는다. 항상 clip 칸의 자식은 교차 없는 clip이다(항상 clip이 장벽이라 칸을 벗어나지 못한다 — UE `Clipping.cpp` AlwaysClip 탐색, ClipToBounds였다면 벗어난다). 허용 영역: Inherit는 넘친 자식 ∩ 보통 clip, ClipToBounds·Always·OnDemand(원하는 크기가 넘쳐 ClipToBounds)는 칸 ∩ 보통 clip, 교차 없는 clip은 칸 전체(보통 clip을 벗어난다).
        - `RotatedBarrier`: 15도 회전한 Always 장벽 → 보통 clip → 교차 없는 clip(보통 clip을 벗어나고 장벽 가로를 넘는다). 허용 영역은 장벽 기준 (0, 8)–(64, 56)을 같은 회전으로 옮긴 볼록 사각형이다.
        - `DeferredLayers`: 보통 clip 칸 안에 넘치는 보통 자식, 팝업 단계 요소(트리에서 먼저), `DeferredBox`(내용 단계). 지연 둘은 칸을 벗어나고 겹친 곳은 팝업이 위다(기준 이미지로 본다). 지연 둘은 제 경계로 자르고 자식이 8화소씩 넘친다(지연 그리기 안에서도 제 clip이 걸리는지 — UE `ExecutePaint`가 위젯 `Paint`를 다시 불러 제 clip을 건다, 개정 15).
        - `OffscreenLayerSurface`·`OffscreenLayerDirect`: OffscreenLayer 안의 교차 없는 clip이 레이어를 넘게 둔다. 표면이 있는 경로와 없는 경로 둘 다 레이어 경계가 허용 영역이다. 표면 경로는 표면·합성 상자가 레이어 크기라 장벽이 없어도 새지 않으므로 장벽은 표면 없는 경로가 시험한다(표면 경로는 Require로 표면을 탔는지만 확인한다).
      - 누수 셈: 마스크 밖이면서 회전 경계 화소의 띠 1화소 밖인 화소가 바탕과 `PixelLeakTolerance`(0 — 대조 허용치와 따로, 개정 16) 넘게 다르면 누수다. 바탕은 캡처 바탕색(`PixelCheckClear`)을 sRGB 8비트로 바꾼 값이다(개정 15 — 읽은 화소가 아니어서 바탕이 오염돼도 잡는다). 누수가 있는 장면은 기준과 대조하지도 기준을 쓰지도 않고 실제 그림과 누수 화소를 빨강으로 칠한 그림(`-leaks.png`)을 쓴다.
    - UO3b 측정(2026-12-16, 허용치 0·0): 열 장면 모두 D3D11 WARP·D3D12 WARP × lane Thread·inline에서 기준과 같고 누수는 0이다. Vulkan lavapipe도 누수는 0이고, 기준과는 색 차이 최대 1·알파 차이 0으로 장면마다 42–3070 화소가 다르다(OffscreenLayer 두 장면은 0). 기준을 쓸 때 다른 장치(lane inline)를 주면 거절하는 것을 확인했다.
  - **UO3c 거리장 글자와 모든 조합.**
    - 장면: 거리장 글자(갤러리 견본처럼 제 FontText — Msdf·Sdf·외곽선·확대·회전·기울임), 비트맵 글자와 거리장 글자 나란히.
    - 실행: 빌드에 든 backend(Windows: D3D11·D3D12·Vulkan, Release가 아닌 빌드는 OpenGL도 — `UiDemo.Build.cs`)마다 lane Thread·inline 둘을 돌려 모두 통과해야 한다. OpenGL은 소프트웨어 장치가 없어 하드웨어로 돈다(개정 16). Vulkan lavapipe는 `VK_ADD_DRIVER_FILES`·`GALLIVM_PERF=no_aos_sampling`을 준다. 허용치는 이 실행들의 실제 최대 차이로 정해 적는다.
    - 끝나면 9장 UT2 행을 완료로 바꾸고 49.1절 판정표를 맞춘다.
    - 구현(개정 15):
      - 견본 글꼴: 갤러리 견본의 글꼴 준비를 `Programs/UiDemo/Private/DistanceFieldFont.{h,cpp}`(`InitializeDistanceFieldFont`)로 옮겨 갤러리와 픽셀 비교가 같이 쓴다(이동 — 스냅샷은 같다). 도구 글꼴의 Roboto Regular face 하나를 세 typeface로 둔다: Msdf(`DistanceFieldMsdfTypeface` = Regular, 거리장 설정 켬), Sdf(`DistanceFieldSdfTypeface` = Light, 재정의 표 Msdf → Sdf), 비트맵(`DistanceFieldBitmapTypeface` = Medium, 거리장 설정 없음). 정책은 켬·Msdf다. FontStyle이 조합 글꼴을 고르게 되면(글꼴 FT3) 이름 있는 typeface로 바꾼다.
      - 장면 표: 장면 짓기 함수가 장면 글꼴(`FontText&`)을 받고, 항목의 `PixelSceneFont`(Tool·DistanceField)가 글꼴을 고른다. `RunPixelCheck`가 거리장 장면마다 도구 글꼴 구성(`ToolFontSet::Spec`)으로 새 거리장 글꼴을 만든다(개정 16 — 장면 결과가 앞 장면이 만든 글리프 cache·spread 이력과 표 순서에 기대지 않게. 만들지 못하면 그 장면은 실패). 장면 트리는 그 글꼴보다 먼저 놓인다. 캡처 전 gate는 그 글꼴의 `FinishPendingDistanceFields`다(`RecordAndCapture`). `RecordAndCapture`가 묶음의 거리장 그리기 명령 수(`CaptureCounts::distanceFieldCommands`)를 세고, 거리장 장면에서 0이면 실패다(글리프가 모두 비트맵으로 대체되면 조용히 통과하지 않게 — 개정 16).
      - 장면(`PixelTextScenes.{h,cpp}` — `AnchorCanvas` 칸에 원하는 크기로, 흰 글자):
        - `DistanceFieldModes`(256×128): Msdf·Sdf·외곽선(Msdf, 두께 2, 주황) 행, 20pt.
        - `DistanceFieldTransforms`(256×160): 배율 층 2배(10pt — 그리는 배율로 다시 resolve), 15도 회전(가운데 피벗 render 변환), 기울임 0.3.
        - `BitmapBesideDistanceField`(288×80): 같은 face의 비트맵과 Msdf를 11pt·20pt 두 행에 나란히.
    - UO3c 측정(2026-12-16, 13장면): D3D11 WARP·D3D12 WARP × lane Thread·inline은 기준과 같다(다른 화소 0). Vulkan lavapipe × Thread·inline은 clip 누수 0, 기준과는 색 차이 최대 1(그리기 장면 — 혼합 반올림, 장면마다 42–3070 화소)·글자 장면 최대 3(`DistanceFieldModes` 1628·`DistanceFieldTransforms` 1228(최대 2)·`BitmapBesideDistanceField` 665 화소 — 글리프 표본 필터 반올림)이고 알파 차이는 0이다. 두 lane의 결과는 같다. 장치: Mesa 26.2.7 llvmpipe(LLVM 23.1.5, 256 bits). 실패 경로(표면 pass 없음, 사각형 마스크 1화소 줄임 → 누수 108 화소와 `-leaks.png`)도 확인했다.
    - UO3c 측정 2(개정 16 — 장면마다 새 거리장 글꼴, `DistanceFieldTransforms` 기준을 다시 씀): OpenGL 하드웨어(NVIDIA GeForce GTX 1060 3GB, 드라이버 560.94, OpenGL ES 3.2 WGL ES profile) × Thread·inline은 clip 누수 0, 기준과는 색 차이 최대 4(`DistanceFieldModes` 한 화소)·나머지 장면 0–3, 알파 차이 0이다. 허용치는 소프트웨어 D3D11·D3D12 0(WARP — 비트 일치), 다른 장치 4, 비율 0, 누수 0이다. 이 값으로 여덟 조합(D3D11·D3D12·Vulkan·OpenGL × Thread·inline) 104건이 모두 통과한다. 거리장 설정을 끈 빌드에서 세 글자 장면이 "drew no distance field glyph"로 실패하는 것을 확인했다. 새 하드웨어 장치가 4를 넘으면 재서 값과 이 절을 함께 고친다.

### 49.5 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UO1a·UO1b1–UO1b4 | 거리장 글자(UO1a 그리기 경로, UO1b1 설정·모드 선택, UO1b2 기록 때 resolve, UO1b3 기울임, UO1b4 생성 일정·갤러리): 켜기·모드 선택, 그리기 종류 고르기(내용 종류·거리장 표시·외곽선 모서리), `UiDistanceFieldText.rsf` `Sdf`·`Msdf` 모드, 정점 값·batch 나눔·shear, 생성 Task·교체 다시 그리기 | 49.2절 CPU 시험 통과, UiDemo 거리장 글자 견본 스냅샷 확인 |
| UO2a·UO2b·UO2c | 줄·단어 경계 culture와 줄바꿈 위치 장면(UO2a), IME 조합 중 줄바꿈(후보 경계·밑줄 조건 — UO2b), UV8 글꼴 구성 대조(UO2c) | 49.3절 시험 통과 |
| UO3 | `--pixel-check`·캡처 전 gate·기준 이미지·허용치·clip 누수 셈, backend·lane 비교 | 빌드의 모든 backend와 lane 두 방식 통과, 기준 이미지 확인 |

순서는 UO1 → UO2 → UO3이다(UO3이 UO1 글자 장면을 쓴다). 단계마다 리뷰어 하나가 확인한다. 셋이 끝나면 9장 UT2를 완료로 적는다.

### 49.6 UT2 밖으로 남기는 것

- **Mac·iOS·Android PW 확인.** 기기 빌드·실행 확인은 플랫폼 단계(Mac 빌드 환경)에서 한다. UT2 판정은 Win64 기준이다.
- **게임 글꼴 파일 구성 대조.** 게임 실행의 조합 글꼴 파일·보조 글꼴은 Font 자산·기본 글꼴 콘텐츠(글꼴 FT3·FT7)가 생긴 뒤 UE `UMGCoreStyle.cpp` 글꼴 정의와 대조한다.
- **도구 글꼴의 에디터 전용 보조(UO2c에서 정함).** UE 에디터 기본 조합 글꼴의 일본어(GenEiGothicPro `ja`), Devanagari·Gurmukhi(Noto), Math(NotoSansMath), Emoji(NotoColorEmoji 구간 보조) 보조 typeface는 엔진 기본 글꼴 에셋(글꼴 FT3)에서 정한다. 그때 `ToolFontSet` 시험 표(`ToolFontSetUeTableTests.cpp`)의 UE 행을 함께 늘린다.
- **글리프 cache flush 연결.** `FontText`는 `GlyphCache::AdvanceFrame`을 부르지 않아 페이지 수 한도(UE `FSlateFlushableAtlasCache`)와 `RequestFlush`가 비우지 못한다(UO1b1 이전부터). 정책 변경으로 남는 옛 모드·ppem 항목과 spread를 넓혀 버린 칸도 그때 비워진다. 프레임 경계에서 `AdvanceFrame`을 부르고 비웠으면 `GlyphCacheTextures`를 다시 올리고 모든 레이블을 다시 셰이핑하는 연결은 글꼴 FT 단계(UE `FSlateFontCache::ConditionalFlushCache`)로 남긴다.
- **글리프 영역 업로드.** 장치와 RenderLane에 사각형 업로드(`UpdateTextureRegion`, RenderBase 6.2절 개정 85)가 생겨 49.7절(UO4)로 옮겼다.
- **대화형 거리장 견본.** `FontStyle`이 조합 글꼴(UE `FSlateFontInfo::FontObject`)을 고를 수 있게 되면(글꼴 FT3 Font 자산) 갤러리 Text 탭에 거리장 face를 쓰는 견본을 둔다. 그 전에는 견본 글꼴로 따로 찍는 스냅샷(`Gallery-DistanceFieldText.ppm`)과 UO3 픽셀 비교 장면이 거리장 글자를 본다.

### 49.7 글리프·벡터 그림의 영역 업로드(UO4 — FT6 마무리)

**문제.**

- 글자가 하나 늘어도 atlas 페이지 전체를 올린다. 1024×1024 회색조 페이지는 1 MiB, 컬러·거리장 페이지는 4 MiB다. 게임 lane이 그만큼 복사하고 렌더 lane이 업로드 공간을 그만큼 쓴다. 벡터 그림 atlas(17장)도 같다.
- `Upload`는 바뀐 사각형 기록을 먼저 비우고 올린다. 올리기가 실패하면(할당 실패 등) 기록이 없어져, 다음 `Upload`가 그 글자를 올리지 않는다. 화면에는 빈 글자가 남는다.

**UE 5.8 기준.** `FSlateFontAtlasRHI::ConditionalUpdateTexture`(`SlateRHIFontTexture.cpp`)와 `FSlateTextureAtlasRHI`는 atlas 전체를 다시 올린다. 결과 화소는 같으므로 Rocks는 바뀐 사각형만 올린다(글꼴 설계 FV15).

**API.**

- `UiRenderer::UpdateTextureRegion(texture, region, rowPitch, pixels)`를 더한다. `region`은 새 struct `UiTextureRegion { x, y, width, height }`(texel, 왼쪽 위 원점)다. `pixels`는 사각형 왼쪽 위 화소부터이고 행 간격은 `rowPitch` byte다. 그래서 atlas 화소를 다시 담지 않고 그대로 넘길 수 있다.
- 실패: 모르는 id는 NotFound. 정적 텍스처·렌더 타깃, 빈 사각형, 텍스처를 넘는 사각형, 행 byte보다 작은 `rowPitch`, 마지막 행까지 담지 못한 `pixels`는 InvalidArgument다. 실패한 갱신은 내용 revision(41.18절)을 올리지 않는다.
- 검사는 `CheckUiTextureRegion(desc, region, rowPitch, pixelBytes)` 하나다. `NullUiRenderer`와 `LaneUiRenderer`가 함께 쓴다.
- `LaneUiRenderer`는 사각형의 행만 꽉 찬 `RenderBlob`으로 옮겨 `RenderLane::UpdateTextureRegion`에 넘긴다. 같은 텍스처의 전체 갱신과 영역 갱신은 lane FIFO 순서로 적용된다.

**쓰는 쪽.**

- `GlyphCacheTextures::Upload`는 `TakeDirtyRegion`이 준 사각형만 올린다. 처음 보는 텍스처는 지금처럼 현재 화소로 만든다. 사각형이 텍스처 전체면(atlas 밖 텍스처) `UpdateTexture`다.
- `VectorImageAtlas::Upload`도 같다. 다만 페이지 텍스처는 화소 없이 만들므로(내용이 정해지지 않음) 첫 업로드는 전체다.
- 올리기가 실패하면 사각형을 되돌린다(`FontAtlasPage::RestoreDirtyRegion`, `GlyphCache::RestoreDirtyRegion`). 되돌린 사각형은 그 뒤에 바뀐 것과 합쳐져 다음 `Upload`가 올린다.

**시험.** 영역 갱신 검사(경계·간격·크기·종류), lane에 간 사각형·행 간격·화소, 글리프 하나를 더한 뒤 그 칸만 올리는지, 실패 뒤 같은 칸을 다시 올리는지(글리프·벡터 그림), 벡터 페이지의 첫 업로드가 전체인지, 되돌린 사각형이 새 사각형과 합쳐지는지를 본다. GPU 결과는 UO3의 `--pixel-check`가 전과 같은 기준으로 확인한다. 비트맵 글꼴과 아이콘은 장면들이 나눠 쓰므로 둘째 장면부터 영역 갱신을 지난다. 장치의 사각형 업로드 자체는 Sandbox의 `UploadSelfTest`가 본다. 업로드가 실패한 프레임의 창을 다음 `Step`이 다시 제출하는지는 `UiWindowHost_FailedUploadResubmitsTheWindow`가 본다(53.10.8절 6항).
