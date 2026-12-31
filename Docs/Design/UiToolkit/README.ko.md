# UI 툴킷 — 게임 UI와 에디터의 단일 UI 체계

UE 5.8의 두 층 UI 구조(비객체 Element 층 + Object Widget 층)를 Rocks Core 위에 재구현

**설계 기준일 2026.11.27 · 초안 2.15 · 상태: 설계 제안 / 결정 UD1–UD12 확정, UD15는 `NotPlaceable`만 확정, UD13–UD17 권장안 · UT1 완료(2026-12-15 — 9.1절 판정, 48장 UC1–UC3)**

Rocks의 게임 UI와 에디터(Rocks Strata)는 하나의 UI 툴킷을 사용한다. 구조는 UE 5.8의 UI 체계를 그대로 따른다. 하위 층은 Object가 아닌 경량 Element로 레이아웃·그리기·입력·focus·텍스트를 처리하고, 상위 층은 `rocks::Object`인 Widget이 Element를 감싸 에셋·리플렉션·GC·자체 언어 바인딩·Designer 편집을 제공한다. 에디터는 Element 층을 직접 사용하고, 게임 UI는 Widget 층으로 작성한다. 기본 스타일과 룩도 최초 구성에서는 UE 5.8의 기본값을 따른다(4.2절).

초안 1.0(2026.11.11)의 단일 층 설계는 검토 결과 기준 구조로 삼지 않기로 하였다. 변경 내역은 12절에 기록한다.

| 항목 | 내용 |
|---|---|
| 기준 문서 | [전체 구현 계획](../EngineImplementationPlan.ko.md) 개정 1.9 · [Core·Object·Input 상세 구현 계획](../CoreObjectInputDetailedPlan.ko.md) · [Clang 생성 Reflection](../../Implementation/ReflectionMetadata.ko.md) · [리플렉션 B9](../ReflectionExtensions.ko.md) · [Sparks 언어 설계](../SparksLanguage/README.ko.md) |
| UE 기준 | 로컬 클론 `C:\github\UnrealEngine` 5.8.4-release(commit `f45729c0b6f0`). 이 문서의 UE 경로는 `Engine/Source/` 기준 상대 경로이며, 행 번호는 해당 클론의 값이다 |
| Rocks 상태 | 단계 순서보다 먼저 만든 UI 코드(UiCore·UiFramework·UiWidget·UiScreens·UiRender·UiWorld·UiDemo, 약 34k줄)가 있다. 9.1절의 리뷰 결과대로 UT1 진행 중으로 보고 UW 단계로 이 문서에 맞춘다. 글꼴은 [글꼴 설계](../Font/README.ko.md) FT1·FT2가 구현됐다. `PlatformWindow`은 Win64·Android 창, Win64 clipboard·cursor·IMM 조합 창(DPI 없음) |
| 이름 | Rocks 고유 이름을 사용한다(UD12). UI 계층 매크로는 `ROCKS_UI_` 접두. UE 이름(모듈·타입·매크로)은 대응표와 근거 열에만 적는다 |
| UE 원본 취급 | UE 소스는 구조·동작 확인을 위한 열람·대조에만 사용하고 코드를 옮기지 않는다. Epic 저작 자원(아이콘·이미지·`Engine/Content`)은 포함하지 않는다 |
| 식별자 | 단계 UT0–UT6, Core 선행 계약 CU1–CU9, Core·플랫폼 보강 CB1–CB4·PW1–PW8, 검증 UV1–UV9, 위험 UR1–UR8, 결정 UD1–UD17 |

## 요약

1. **구조:** UE 5.8과 같은 두 층이다. Element 층(UiCore·UiFramework·TextLayout)은 공유 포인터로 소유되는 비객체 트리이고, Widget 층(UiWidget)은 Element를 감싸는 Object다. 배치 속성은 부모·자식 관계인 slot에 둔다(UD1·UD2 확정).
2. **프레임:** 입력 라우팅 → 원하는 크기 계산(자식 → 부모) → 배치(부모 → 자식)와 그리기 목록 기록 → 그리기 중 hit grid 갱신 → batch → Render lane 제출 순서다(3.4절). UE와 같이 기본은 매 프레임 전체를 다시 계산하는 경로이며, 무효화 사유 플래그는 cache root 안에서 작업을 줄인다.
3. **에디터:** 독·명령·메뉴 기반·Inspector·Transaction·viewport를 UE 에디터와 같은 분담으로 구성한다(6절). 독·명령은 런타임 층(UiFramework), Object 모델에 닿는 Inspector·Transaction·자산 편집기·메뉴 등록은 에디터 전용(EditorFramework)이다.
4. **기본 룩:** 최초 구성의 색·글꼴·크기·여백·모서리 규칙은 UE 5.8 기본 스타일 값과 같게 맞춘다. 글꼴은 UE와 같은 공개 글꼴을 원 배포처에서 받고, 아이콘은 Epic 자원 대신 Rocks가 직접 그린 SVG를 nanosvg로 래스터화한다(UD10, 17장).
5. **현 단계:** Core 작업 중 Widget 층과 에디터가 의존하는 리플렉션 계약 CU1–CU9를 확정한다(7절). UiCore·UiFramework는 창·GPU 없이 시험할 수 있으므로 Foundation Gate 직후 RHI와 병행 착수한다(9절). 검증은 UE 5.8 소스 근거를 단 고정 기준값으로 수행한다(8절).

## 장 목록

- [1. 방향과 원칙](01-Principles.ko.md)
- [2. 계층 구조와 모듈](02-LayersAndModules.ko.md)
- [3. Element 층](03-ElementLayer.ko.md)
- [4. 스타일과 기본 룩](04-Style.ko.md)
- [5. Widget 층](05-WidgetLayer.ko.md)
- [6. 에디터 프레임워크](06-EditorFramework.ko.md)
- [7. Core 선행 계약](07-CorePrerequisites.ko.md)
- [8. 검증](08-Verification.ko.md)
- [9. 단계 계획](09-Stages.ko.md)
- [10. 위험과 대응](10-Risks.ko.md)
- [11. 결정 항목](11-Decisions.ko.md)
- [12. 개정 기록과 기존 스펙의 개정 위치](12-Revisions.ko.md)
- [13. 참고 자료](13-References.ko.md)
- [14. 에디터 스타일 값(UE 5.8.4 Starship)](14-EditorStyleValues.ko.md)
- [15. 에디터 부품 빈칸 목록](15-EditorPartsGap.ko.md)
- [16. UI 갤러리 구성](16-Gallery.ko.md)
- [17. 벡터 이미지(SVG)와 아이콘](17-VectorImages.ko.md)
- [18. 렌더 경계(UW6 상세 설계)](18-RenderBoundary.ko.md)
- [19. 창·입력 계약(UW7 상세 설계)](19-WindowInputContract.ko.md)
- [20. Element 동작 정렬(UW8 상세 설계)](20-ElementBehavior.ko.md)
- [21. Widget 층 정렬(UW9 상세 설계)](21-WidgetLayerAlignment.ko.md)
- [22. 편집 텍스트 공개(UW4f2 상세 설계)](22-EditableText.ko.md)
- [23. 입력 컨트롤 2차(UW4b 2차 상세 설계)](23-InputControls2.ko.md)
- [24. 숫자 입력(UW4n 상세 설계)](24-NumericInput.ko.md)
- [25. 색 선택(UW4p 상세 설계)](25-ColorPicker.ko.md)
- [26. 에디터 견본 탭과 선행 부품(UW4w 상세 설계)](26-EditorSamples.ko.md)
- [27. 리치 텍스트(UW4r 상세 설계)](27-RichText.ko.md)
- [28. 마크다운 뷰(UW4m 상세 설계)](28-Markdown.ko.md)
- [29. 끌어 놓기(UW4g 상세 설계)](29-DragDrop.ko.md)
- [30. 차트·그래프·flame chart(UW4h 상세 설계)](30-Charts.ko.md)
- [31. 에디터 기본 부품(UW4c 상세 설계)](31-EditorBasics.ko.md)
- [32. 메뉴·툴바 빌더(UW4d1 상세 설계)](32-ToolBars.ko.md)
- [33. 창 호스트(UiWindowHost — 19장 후속)](33-WindowHost.ko.md)
- [34. 회전·변환 입력과 명령 단축키 표(UW4d2 상세 설계)](34-EditorInputs.ko.md)
- [35. 이름·값 격자 — 디테일 패널 부품(UW4d3 상세 설계)](35-PropertyGrid.ko.md)
- [36. 드롭 후보 표시와 외부 파일 드래그(29장 후속)](36-DropTargets.ko.md)
- [37. Output Log 부품(OL1 — 9장 UWM 후속)](37-OutputLog.ko.md)
- [38. 목록 스크롤 막대(LS1 — 9장 UWM 후속)](38-ListScrollBar.ko.md)
- [39. 갤러리 Lists·Game UI 탭과 창 깜박임(GL1 — 15장 G10·G15)](39-ListsGameUiTabs.ko.md)
- [40. 위젯 바인딩을 변경 통지 위로(CN5 UI 몫 — ChangeNotification CN-D23)](40-BindingChangeNotification.ko.md)
- [41. 편집 거르기·알림·모달과 UI 머티리얼(UW4u — 15장 G4–G6, 9장 UW4u)](41-EditorDialogsAndUiMaterial/README.ko.md)
- [42. 여백·크기 테마화(UWS — 9장 UWS)](42-StyleMetrics.ko.md)
- [43. Liquid glass(LQ — 9장 LQ)](43-LiquidGlass.ko.md)
- [44. 진단 기반 — 입력 전처리기·진단 강조(DH — RocksStrata ST5f6)](44-DiagnosticHooks.ko.md)
- [45. 글자 외곽선과 범용 그림자(TX-OL·SH — 9장 SH)](45-TextOutlineAndShadows/README.ko.md)
- [46. Widget 편집 메타 이관(CU1f-UI — WM1–WM5)](46-WidgetEditorMetadata.ko.md)
- [47. UE 실행 기준값 덤프(UP — UD6, UT1 판정)](47-UeParityDump.ko.md)
- [48. UT1 마무리: clip 방식·지연 그리기·전처리기 구간(UC)](48-Ut1Completion.ko.md)
- [49. UT2 판정과 마무리: 거리장 글자·텍스트 장면·GPU 픽셀 비교(UO)](49-Ut2Completion.ko.md)
- [50. UT3 판정과 예산 측정(UB)](50-Ut3Completion/README.ko.md)
- [51. UT5 판정과 게임 연결(UG)](51-Ut5Completion/README.ko.md)
- [52. 꼭짓점 픽셀 맞춤(PS)](52-PixelSnapping.ko.md)
- [53. UT6 판정과 완성(UH)](53-Ut6Completion/README.ko.md)
- [54. 웹 화면(WB)](54-WebBrowser.ko.md)
