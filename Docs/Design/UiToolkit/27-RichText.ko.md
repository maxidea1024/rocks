## 27. 리치 텍스트(UW4r — 9.1절)

- 상태: 설계 개정 4(2027-01-01 — 한 글꼴 `Shape` 경로도 문단 기준선을 알리고, 잉크가 없는 글리프는 내지 않는다, 27.5절). 개정 3(2026-12-02 — 개정 3: UW4r 끝 교차 검증 반영 — 문단 방향 전달, 숨은 인라인 Element·전체 글자 툴팁·Widget 선택, 아이콘 크기·점선 두께·메뉴 키 서술 정정. 개정 1: 초안 + 교차 검증 33건 반영, 개정 2: UW4r4 구현 전 세부 — URL 열기·정책을 범용 층(Core `OpenUrl`·`UrlPolicy`, PlatformBase `LaunchUrl`)으로, 링크 데코레이션·초점 자식·툴팁·누름 초점 규칙). 이 장이 UW4r의 기준이다.
- 지금은 UiWidget `RichTextBlockWidget`(이름 태그별 색·밑줄·취소선, 자체 닫힘 태그 이미지 데코레이터)뿐이라 에디터 부품이 쓸 수 없고 갤러리에도 없다. 글꼴(굵기·크기)을 바꿀 수 없고, 링크·인라인 Element·선택이 없다.
- 목표: UiFramework `RichText` Element(UE `SRichTextBlock`·`FRichTextLayoutMarshaller`·`ITextDecorator`·`FSlateHyperlinkRun`·`FSlateImageRun`·`FSlateWidgetRun` 대응), 그 바탕(줄마다 기준선 배치, 여러 글꼴 셰이핑), 링크 열기. UiWidget `RichTextBlockWidget`은 이것을 감싼다.

### 27.1 UE 대응과 차이

| UE | Rocks | 비고 |
|---|---|---|
| `SRichTextBlock` | `RichText`(UiFramework Element, 컨테이너) | 읽기 전용 |
| `FDefaultRichTextMarkupParser` | `RichTextMarkup`(Localization) | 27.2 |
| `FRichTextLayoutMarshaller` + 텍스트 스타일 집합 | `RichTextStyleSet` | 27.3 |
| `ITextDecorator` | `RichTextDecorator` | 27.4 |
| `FSlateHyperlinkRun`·`FHyperlinkStyle`·`SRichTextHyperlink` | 링크 데코레이터 `<a>`, 링크 초점 자식 | 27.7 |
| `FSlateImageRun` | 아이콘 데코레이터 `<icon>` | SVG 벡터 brush |
| `FSlateWidgetRun` | 인라인 Element | 앱 데코레이터 |
| `FTextLayout` 줄 높이(run별 `GetMaxHeight`·`GetBaseLine`) | `TextLayoutModel` 클러스터 기준선 | 27.5 |
| `FPlatformProcess::LaunchURL` | Core `OpenUrl`·`UrlPolicy` + `platform::LaunchUrl`(PlatformBase) + UI `LinkService` | 27.10 |

UE와 다르게 정한 것(개선이거나 Rocks 규칙):

- 태그 중첩 허용(UE는 한 단계 정규식 — 중첩 불가). 안쪽 태그가 정한 항목만 바깥을 덮는다(27.3).
- 닫는 태그는 UE `</>`와 이름 있는 `</name>` 둘 다(지금 UiWidget 규칙 유지).
- 알 수 없는 태그: UE는 태그 글자까지 원문 그대로 보인다(`RichTextLayoutMarshaller.cpp` 168–177행). Rocks는 범위면 내용만 바깥 스타일로, 자체 닫힘이면 아무것도 넣지 않고 경고 로그를 남긴다(마크업 오타가 화면에 새지 않고 로그로 드러난다).
- 링크 글자는 바깥 run 스타일을 이어받는다(UE `<a>`는 `NormalText` 고정 — 굵은 문장 안 링크가 굵지 않다). `style="이름"` 속성으로 스타일 집합의 스타일을 덮을 수 있다(UE `textstyle`).
- 읽기 전용 선택·복사(UE `SRichTextBlock`은 선택 불가 — 27.8).
- 링크 열기는 허용 스킴 목록이 기본이다(UE는 스킴을 거의 거르지 않는다 — `file:` 등이 `ShellExecute`로 간다, 27.10).
- 강제 줄바꿈은 `\n`과 CRLF만(Rocks 텍스트 전체 규칙 — UE는 `\r` 단독·U+2028 등 `IsLinebreak` 전체). 객체 자리 문자는 U+FFFC(UE 이미지 run은 U+200B — 줄바꿈 기회는 셰이퍼가 객체 앞뒤에 강제로 둔다, 27.6).

### 27.2 마크업

- 문법(UE `RichTextMarkupProcessing.cpp` 63–64행 정규식 기준, 차이는 표시):
  - 범위 `<Name a="v">내용</>` 또는 `<Name …>내용</Name>`(Rocks), 자체 닫힘 `<Name a="v"/>`.
  - 요소 이름 `[A-Za-z0-9_.-]+`, 속성 이름 `[A-Za-z0-9_.]+`(UE와 같이 `-` 없음). ASCII만이다(UE `\w`는 유니코드 — 앱 코드 이름이라 ASCII로 좁힌다).
  - 속성 앞 구분은 공백 한 칸 이상(공백·탭 — UE는 정확히 공백 한 칸), `=` 주위 공백 없음, 값은 큰따옴표만(`"…"`). 작은따옴표·따옴표 없는 값은 태그 실패(지금 UiWidget 파서가 받던 작은따옴표는 없앤다).
  - 이스케이프: 본문과 속성 값에서 `&quot;` `&lt;` `&gt;` `&amp;`(UE 네 가지). 그 밖의 `&…;`는 글자 그대로다.
- 중첩: 열린 범위 안에 범위·자체 닫힘을 둔다. `</>`는 가장 안쪽을 닫는다. `</Name>`은 가장 안쪽이 그 이름일 때만 닫고, 아니면 그 닫는 태그는 글자 그대로다(`<b><i>x</b></i>` — `</b>`는 글자, `</i>`가 `i`를 닫고, 끝까지 닫히지 않은 `b`는 아래 규칙).
- 잘못된 마크업은 글자 그대로 둔다(UE와 같다): `>` 없는 `<`, 문법이 틀린 태그(`<b x>`, `<b x='1'>`, `<b x="1"y="2">`), 짝 없는 닫는 태그, 끝까지 닫히지 않은 여는 태그. 마지막 경우를 위해 파서는 두 번 처리한다: 1차로 태그 짝을 맞추고(닫히지 않은 여는 태그를 글자로 표시), 2차로 태그를 벗긴 원문과 태그 목록을 만든다. 파서(`RichTextMarkup` — 공개, Localization 모듈 `Localization/RichTextMarkup.h`: 번역문 태그 검사와 pseudo 변환이 UI 아래에서 같은 문법을 쓰므로 거기 둔다 — Docs/Design/Localization LD31)는 문법만 본다: 결과는 태그를 벗긴 원문과 태그 목록(원문 byte 구간·부모·이름·속성 — 연 순서)이다. 데코레이터·스타일 판정과 객체 자리(U+FFFC) 넣기는 `RichText`가 한다. UiWidget의 지금 파서는 지운다(공용 하나).
- 범위는 줄을 넘어도 된다(UE는 줄마다 따로 분석해 줄을 넘지 못한다).
- `RichText`의 결과(파서 결과를 받아 만든다): 태그를 벗긴 원문 UTF-8(`plain` — 인라인 객체 자리는 U+FFFC 하나), 원문 byte 구간별 스타일 run, 링크 구간, 인라인 객체 목록(원문 byte 위치 — 원문에 원래 있던 U+FFFC는 객체가 아니라 그냥 글자다). 원문 byte 위치가 셰이핑·선택·복사의 좌표다.
- 입력은 `Text`(지역화)다. 마크업은 번역 뒤 원문에서 분석한다(번역자가 태그를 옮긴다 — UE와 같다). 해석은 `Element::ResolveDisplayText`(그 창의 언어 — 언어가 바뀌면 `ApplyTextContext`에서 다시 풀어 글자가 바뀌었을 때만 다시 분석한다, Localization 9.2b절).

### 27.3 스타일

- `RichTextRunStyle`: 바꾸는 항목만 값이 있다(`Optional`) — typeface(`Typeface` — 굵기 쪽), italic(`bool`), size(96 DPI 포인트), letterSpacing, color(`ColorRef`), underline, strikeThrough, highlight(글자 뒤 바탕 `ColorRef` — 인라인 코드·검색 일치).
- 합성: 바깥에서 안쪽으로 차례로 덮는다. 최종 typeface = 가장 안쪽 typeface(없으면 기본 글꼴)에 가장 안쪽 italic을 적용한 것이다. italic 적용 표: Regular→Italic, Bold→BoldItalic, Black→BlackItalic, BoldCondensed→BoldCondensedItalic, 이미 기울임이면 그대로. 기울임 짝이 없는 typeface(Medium·Light·VeryLight·Mono)에 italic이면 그 typeface 그대로이고 경고 로그 한 번이다(`<Italic><Bold>x</></>`는 BoldItalic — `Typeface`가 단일 열거라 따로 합성한다).
- `RichTextStyleSet`: 이름 → `RichTextRunStyle`. 이름 비교는 대소문자를 구별한다(UE `FName`은 구별하지 않는다 — 앱 코드 이름이라 오타를 숨기지 않고, 알 수 없는 이름은 경고한다).
- 기본 스타일은 `RichText`의 `TextStyle`(글꼴·색 — UE `TextStyle` 인자)이다.
- 기본 집합(`RichTextStyleSet::AddDefaults` — `RichText`가 처음에 단다, 앱이 더하거나 바꾼다): `Bold`(typeface Bold), `Italic`(italic), `Mono`(Mono), `Code`(Mono + highlight `Input` + 색 `Foreground` — 바탕을 정하는 스타일은 대비를 위해 글자색도 정한다 — 바깥 run 색(예: `Warning` 안 `Code`)도 물려받지 않는다: 물려받은 색이면 그때의 밝은 툴팁 안에서 어두운 글자가 어두운 바탕에 놓여 안 보였다, 2026-12-08 사람 확인. 지금은 밝은 툴팁이 없다 — 9.1 UW4t 정정), `Warning`(색 Warning), `Error`(색 Error), `Muted`(색 White25), `Hyperlink`(27.7).
- 색은 `ColorRef`다(테마 슬롯이면 그릴 때 활성 테마로 푼다 — 테마를 바꿔도 다시 셰이핑하지 않는다). 지정된 색은 레이블 색을 **바꾼다**(곱하지 않는다 — UE run 스타일 색과 같다). 비활성 흐림은 레이블 규칙 그대로다.
- 셰이핑 경계: 글꼴(typeface·size·letterSpacing)이 바뀌는 곳에서만 run을 나눠 셰이핑한다. 색·밑줄·취소선·바탕은 셰이핑 뒤 클러스터별로 입힌다(한 run 안의 결합 글자·아랍 연결을 나누지 않는 지금 규칙 유지). 글꼴 경계가 grapheme 안에 떨어지면 경계를 그 grapheme 시작으로 옮긴다(첫 byte 스타일 — 결합 글자를 나누지 않는다).

### 27.4 데코레이터

- `RichTextDecorator`(UE `ITextDecorator`): `Supports(name, attributes)`와 `Decorate(name, attributes, content, context)`. 결과(`RichTextDecoration`)는 셋 중 하나다:
  - 스타일 run: 내용을 그 스타일로(링크는 링크 대상이 붙는다).
  - 인라인 객체: 종류(Element·아이콘 — SVG 벡터 brush·이미지 — 텍스처 `PaintGlyph`), 크기, 기준선 오프셋(비면 글자 상자 가운데 — 27.5), alt 글자. 범위 태그면 내용은 버리고 객체 하나다(UE `FSlateWidgetRun`).
  - 실패(오류): `RichText`가 경고 로그(태그 이름·원인)를 남기고 그 태그는 알 수 없는 태그처럼(내용은 바깥 스타일) 둔다.
- 다시 부름(2026-12-08): 같은 데코레이터가 다른 소유자를 위해 다시 불릴 수 있다 — 말줄임 전체 글자 툴팁 사본(27.9)이 같은 마크업을 새 `RichText`로 다시 짓는다. 그래서 `Decorate`는 부를 때마다 새 Element를 돌려주고(이미 부모가 있는 Element는 붙지 못해 빈칸이 된다), 소유자 전용 부수효과(앱 상태에 "그 Element" 기록 등)를 두지 않는다. 데코레이터는 사본도 공유 소유하므로 앱 객체 참조는 툴팁이 닫힐 때까지 살아 있어야 한다.
- 고르는 순서: 앱 데코레이터(등록 순서, `Supports`가 참인 첫 것) → 기본 데코레이터(링크·아이콘) → 스타일 집합 이름 → 알 수 없음(27.1). 알 수 없는 이름은 경고 로그를 이름마다 한 번(마크업을 바꿀 때까지).
- 아이콘 `<icon src="Common/Settings" size="16" color="Primary" alt="Settings"/>`: `VectorImageKey` 경로, size는 UI 단위(배율 1의 px — UE brush `ImageSize`와 같다, 기본 = 그 자리 글꼴의 em — 96 DPI 포인트 × 4/3. 개정 3: "기본 글꼴의 ascent"에서 바꿈 — 굵은·큰 run 안 아이콘이 그 글자 크기를 따른다), color는 테마 슬롯 이름 또는 `#RRGGBB`·`#RRGGBBAA`(기본 = 그 자리 글자색), alt는 복사·접근 글자. src가 비었거나 값이 잘못되면 실패다. 키의 등록 여부는 그릴 때 `PaintList`의 벡터 이미지 해석기가 판정한다(데코레이터 시점에는 아틀라스가 없다). 아이콘은 그리기만 하는 객체다(자식 Element가 아니다 — `PaintList` 벡터 brush).
- 인라인 Element(`<widget id="x"/>` 같은 앱 데코레이터): 데코레이터가 `SharedPtr<Element>`를 준다. `RichText`의 자식이 되고 입력(누름·초점·hover)을 받는다. 원하는 크기가 바뀌면(자식 `InvalidateLayout`) 그 객체 클러스터의 폭·ascent·descent를 고치고 다시 줄을 나눈다(다시 셰이핑하지 않음 — UE도 배치마다 `GetDesiredSize`). 마크업을 바꾸면 버리고 새로 만든다.

### 27.5 줄 배치 — 클러스터 기준선(UE `FTextLayout` 122–127·426·448–451행)

- `text::TextCluster`에 `hasMetrics`, `ascent`, `descent`(기준선 위·아래, px)를 더한다. `hasMetrics`가 거짓이면 문단 값(ascent = 문단 기준선 B, descent = `lineHeight` − B)이다. descent는 음수일 수 있다(기준선 위에 뜬 객체). 입력 검증: 유한수, ascent + descent ≥ 0.
- 줄 높이 = 그 줄의 (최대 ascent + 최대 descent) × `lineHeightScale`(UE `MaxAboveBaseline + MaxBelowBaseline`, `LineHeightPercentage`, 마지막 줄 `scaleLastLine` 그대로). 빈 줄(클러스터 없음)은 그 줄 바로 앞 클러스터의 값(없으면 문단 값 — UE 빈 줄은 그 줄 run 글꼴).
- 글꼴 값은 한 식이다: ascent = 그 글꼴 ascender, descent = 그 글꼴 lineHeight − ascender(line gap은 아래 — 지금 DemoText 배치와 같다). 그래서 한 글꼴 `Shape` 경로와 `ShapeRuns` 경로의 줄 높이가 같다(시험).
- 문단 기준선 B는 `TextLabel::SetShapedText`의 끝 인자 `baseline`(기본 0 = `lineHeight` — 클러스터 위 기준)이다. 글꼴 값을 아는 셰이퍼는 한 글꼴 경로에서도 넘긴다(개정 4). 넘기지 않아도 글자는 같은 자리에 그려지지만, `Baseline()`과 줄 `baseline`을 읽는 쪽(글꼴 metric 표시, 가운데 놓는 객체, 말줄임 표지)이 줄 바닥을 기준선으로 본다.
- 빈칸처럼 잉크가 없는 글리프는 폭만 있다. 글리프 캐시가 atlas 칸을 주지 않고, 셰이퍼는 `LabelGlyph`를 내지 않는다(개정 4, UE `bIsVisible`).
- `text::TextLine`에 `baseline`(줄 위에서 기준선까지)을 더한다. `TextLayoutModel`은 줄마다 y·height·baseline을 누적하고(고정 `lineHeight_` 멤버를 없앤다), `DesiredSize`는 줄 높이 합, `HitTest`는 줄 y 이분 탐색이다.
- 레이블은 글리프를 `line.baseline − 클러스터 ascent`만큼 내려 그린다(글리프 위치는 지금처럼 클러스터 위 기준 — 클러스터 위 = 그 run 글꼴 ascender 위).
- 인라인 객체: ascent = 높이 − 오프셋, descent = 오프셋(오프셋 = 기준선에서 객체 아래까지, UE `FSlateImageRun` `Baseline` 기본 0 — 객체 아래가 글자 기준선). 아이콘 기본은 글자 상자 가운데: 문단 A·D, 높이 h면 ascent = (A − D)/2 + h/2, descent = h/2 − (A − D)/2.
- 밑줄·취소선은 클러스터 글꼴 기준이다(UE `FSlateTextUnderlineLineHighlighter` — run 스타일 글꼴): `LabelDecoration`에 underlineOffset(기준선 아래)·thickness를 싣고(셰이퍼가 `FontMetrics::underlinePosition`·`underlineThickness`로 채운다, 0이면 지금 규칙 — 줄 바닥·`lineHeight/16`), 취소선은 기준선 − ascent × 0.3(UE strike 기본 위치 — 시험 값). 히트 테스트·caret·선택 상자 높이는 줄 높이다.

#### 27.5a 줄 높이 배율의 남는 공간(2026-12-31)

- 줄 높이 배율로 늘어난 공간은 모두 기준선 아래에 붙는다(UE와 같다). 여러 줄 본문에서는 문제가 없지만, 말풍선·표 칸·코드 상자·체크 상자 옆 글처럼 **둘레 상자 안에서 가운데로 보여야 하는 글**은 위로 치우친다.
- `ParagraphMetrics::centersLines`(기본 거짓)를 더한다. 참이면 남는 공간을 줄의 위아래에 반씩 둔다(CSS half-leading). 줄의 `baseline`만 `(줄 높이 − 자연 높이) / 2`만큼 내려가고 줄 높이와 문단 크기는 같다. 배율이 1보다 작으면 위아래에서 똑같이 줄어든다.
- `centersLines`에서 늘릴 때 배율은 **문단 글꼴의 줄 높이**에만 건다. 다른 글꼴의 글자와 인라인 객체(칩·아이콘·그림)는 제 높이대로 그 안에 놓이고, 늘어난 줄보다 높을 때만 줄을 넓힌다(CSS strut). 줄에 무엇이 있든 줄 간격이 같고, 표의 칸에 칩만 있어도 옆 칸의 글과 가운데가 맞는다. 처음에는 객체의 높이에도 배율을 걸어 칩이 있는 줄이 5px쯤 높고 표의 칩이 1.5px 낮았다(2027-01-01 화면 확인).
- 글리프, 밑줄, 인라인 객체는 모두 `baseline`에서 자리를 얻으므로 따로 고칠 것이 없다. caret과 선택 상자는 지금처럼 줄 높이다.
- 마크다운(28장)은 켠다. 다른 곳의 모양은 바뀌지 않는다.

### 27.6 여러 글꼴 셰이핑

- 공용 함수(TextLayout — 셰이퍼마다 따로 짜지 않는다): `text::ShapeParagraphRuns(backend, font, plain, runs, options, out)`.
  - 문단 경계(grapheme·줄바꿈·단어)와 BiDi는 문단 전체로 한 번 찾는다.
  - 세그먼트 = 글꼴 run ∩ BiDi run. 방향은 세그먼트마다 고정해서 셰이핑한다(`ShapeText`의 자체 BiDi를 쓰지 않는다).
  - HarfBuzz 문맥: `ShapeRunRequest`에 문단 원문과 세그먼트 위치(item offset·length)를 넘긴다(`hb_buffer_add_utf8` 문맥 — 글꼴 경계 양쪽의 아랍 연결형이 문맥을 본다).
  - 객체 run: U+FFFC 한 클러스터, 글리프 없음, 주어진 폭·ascent·descent, 앞뒤 줄바꿈 기회를 강제로 둔다. 객체 뒤의 결합 문자·ZWJ는 독립 클러스터다(grapheme 규칙 GB9보다 객체 경계가 먼저).
  - 출력: 클러스터(`hasMetrics`·ascent·descent·bidi level·경계), 클러스터별 글리프, 클러스터별 밑줄 값, 문단 기준선.
  - BiDi 범위: 수준은 짝·홀(0·1)만 낸다(지금 DemoText와 같다 — 중첩 수준은 UW4e 뒤 과제), 문단 기본 방향은 Auto(첫 강한 문자).
  - 문단 방향(개정 3): 백엔드 `TextBackend::ResolveBidi`가 run과 함께 문단 기본 방향(`rightToLeft` — ICU `ubidi_getParaLevel`의 홀짝, 빈 글은 base가 RTL일 때만 참)을 돌려주고, `ShapedParagraph::rightToLeft`에 싣는다. 셰이퍼(`DemoTextShaper` `Shape`·`ShapeRuns`)는 이 값을 `TextLabel::SetShapedText`의 방향으로 넘긴다(전에는 늘 LTR이라 아랍 문단 안 LTR run의 단어 순서가 뒤집혔다).
  - 성능(개정 3): 클러스터의 run·방향은 앞으로만 가는 커서로 찾고(방향 run은 시작 위치로 정렬), 글리프는 클러스터별 계수 정렬(안정 O(n))로 둔다.
- `ui::TextShaper`:
  - `ShapeRuns(TextLabel&, StringView plain, Span<const TextShapeRun>, const ParagraphShapeOptions&)` — run: 끝 byte, 종류(글자·객체), 글꼴(`FontStyle` — typeface·size·letterSpacing), 객체면 폭·ascent·descent. `ParagraphShapeOptions`: culture(빈 것은 셰이퍼 기본), 기본 방향(Auto·LTR·RTL), 기본 글꼴(`FontStyle` — 문단 기준선·빈 줄 값).
  - 기본 구현의 `ShapeRuns`: run이 하나이고 글꼴이 셰이퍼 기본(Regular·자간 0)이고 객체가 없으면 `Shape`로 처리한다. 아니면 `Unsupported`(조용히 한 글꼴로 바꾸지 않는다 — `RichText`가 경고 로그). UiDemo `DemoTextShaper`·시험 셰이퍼가 공용 함수로 구현한다.

### 27.7 링크

- 마크업: `<a href="https://…">글자</>`, `<a id="name">글자</>`, 둘 다 있어도 된다. 그 밖의 속성도 모두 링크에 남는다(UE는 속성 맵 전체를 `NavigateDelegate`로 넘긴다). href·id가 둘 다 없거나 빈 값이면 실패(경고). 자체 닫힘 `<a …/>`는 내용이 없어 링크도 없다(실패 — 경고).
- 링크 데코레이터(`RichTextLinkDecorator` — 아이콘과 같은 기본 데코레이터, 아이콘 다음에 본다): 이름 `a`. 결과는 스타일 run이고 `RichTextDecoration::link`가 참이다. 앱 데코레이터도 `link`를 참으로 돌려 링크를 만들 수 있다(예: `<doc page="…">` — 링크 값은 그 태그의 속성 전체다). 링크의 스타일 = 바깥 합성 스타일 ⊕ 스타일 집합 `Hyperlink`(있으면) ⊕ `style` 속성이 가리키는 집합 스타일(없는 이름이면 경고 한 번) ⊕ 데코레이터가 준 style.
- 모양(UE `"Hyperlink"` 534–538행 — 보통 점선 밑줄 `HyperlinkDotted`, hover 실선 `HyperlinkUnderline`): 스타일 `Hyperlink`(글자색 `Primary`), 보통 1 px 점선 밑줄, hover·초점 실선 밑줄. 점선은 편집 텍스트 조합 밑줄 그리기(22장 — 칠·빔 조각)를 공용 도우미로 옮겨 같이 쓴다. 점선·실선 두께는 그 클러스터 글꼴의 밑줄 두께(셰이퍼가 준 값 — 없으면 27.5절 기본, 개정 3: "1 px 점선"을 바로잡음 — 큰 글자 링크는 밑줄도 굵다). 글자 글꼴은 바깥 run 스타일 + `style` 속성(27.1). 밑줄 종류는 클러스터 장식(`LabelDecoration::underline`)으로 바꾼다 — hover·초점이 바뀌면 `SetDecorations`만 부른다(다시 셰이핑·배치하지 않는다). 링크 안의 객체 클러스터에는 밑줄을 긋지 않는다.
- 링크 값(`RichTextLink` — 콜백 동안만 유효한 보기): 번호(문서 순서), `Href()`·`Id()`(없으면 빈 값), 속성 전체(이름·이스케이프를 푼 값). `RichText`가 태그 속성을 복사해 둔다(마크업 분석 결과는 Rebuild 뒤 버린다).
- 툴팁: href가 있으면 href 전체를 툴팁으로 보인다(UE `SlateHyperlinkRun.cpp` 91–99행 — 보이는 글자와 실제 주소가 다른 링크를 사용자가 알아챈다). `SetLinkToolTips(false)`로 끈다(기본 켬). `RichText`의 툴팁 칸은 `RichText`가 쓴다: 처음에 factory를 달고 hover 링크가 바뀌면 다시 달아 revision을 올린다(Application이 툴팁을 닫고 새 링크로 다시 연다). href 없는 링크·링크 밖에서는 factory가 NotFound(툴팁 없음)다. 이 칸은 부품 자신의 툴팁(`Element::SetOwnToolTipFactory`)이다. 앱이나 위젯이 `SetToolTipFactory`로 정한 툴팁이 있으면 그것이 먼저이고, 떼면 부품의 툴팁이 돌아온다(개정 53 — 전에는 위젯이 툴팁을 정하지 않아도 이 칸을 지웠다). 말줄임 레이블의 전체 글자 툴팁(27.9절)도 같다. 툴팁 글자는 `TextShaper::Shape`로 셰이핑한 `ToolTip` 글자(기본 툴팁 글꼴 크기)다.
- 초점(UE는 링크 블록마다 focusable `SButton`): 링크마다 보이지 않는 초점 자식(`RichTextLinkTarget` — UiFramework Private 형식, 크기는 첫 보이는 조각 상자, 아무것도 그리지 않음, 초점 가능)을 둔다. 보이기 값은 Visible이다(Application Tab 수집은 `HitTestInvisible` 하위를 건너뛴다) — 대신 `RichText::HitTestChildren`이 자식 목록 끝의 초점 자식을 빼서 누름·hover·커서는 `RichText`가 받는다. 그래서 Tab·Shift+Tab은 Application 탐색 그대로 링크 사이를 돌고 밖으로 나간다(들어온 방향을 따로 알 필요가 없다). 초점 자식이 Enter·Space(확인 동작 `NavigationAction::Accept`, 반복 아닌 KeyDown)를 받아 연다. 말줄임으로 조각이 하나도 보이지 않는 링크의 초점 자식은 초점을 받지 않는다(`SupportsKeyboardFocus` 거짓). 초점 외곽선: 초점 자식은 외곽선 brush가 없고(`FocusOutlineBrush` nullptr — 첫 조각만 감싸는 상자를 그리지 않는다), `OnQueryShowFocus`는 기본(Application 규칙 — 키보드·패드 이동이면 보임)이다. 초점 자식의 외곽선이 켜져 있으면 `RichText`가 그 링크의 보이는 조각마다 `FocusOutlineStyle()`을 그린다.
- 마우스: 포인터 아래 클러스터가 링크면 그 링크(모든 줄 조각) hover, 커서 Hand. 판정은 보이는 클러스터(말줄임 이동 반영)의 줄 높이 상자다. 왼쪽 누름(터치 포함) → capture, 같은 링크 위 놓음(끌기 문턱 `PointerDragThreshold` 안)이면 연다. 문턱을 넘으면 선택(27.8 — 선택이 꺼져 있으면 아무것도 안 함). 누름은 키보드 초점을 옮기지 않는다(UE `SButton`은 누른 링크로 초점을 옮긴다 — 편집 중인 칸의 초점을 빼앗지 않게 Rocks는 옮기지 않는다). 취소·capture 잃음은 누름을 버린다. 링크 안 아이콘을 눌러도 링크다. 링크 안 링크는 안쪽이 이긴다. 인라인 Element는 자기 입력이 먼저다(그 자리는 링크 판정을 하지 않는다).
- 열기: `SetOnLinkClicked(Delegate<bool(const RichTextLink&)>)`(href·id·속성)가 참을 돌려주면 끝이다. 거짓이거나 묶이지 않았으면 href를 `LinkService`(27.10)로 연다. href 없이 처리되지 않은 id 링크는 경고 로그. 콜백 안에서 앱이 `SetText`로 링크를 바꿀 수 있어, 서비스로 넘길 href는 콜백 전에 복사해 둔다. 서비스 실패는 `RichText`가 오류 이름과 함께 경고 로그를 남긴다.
- 접근성(UW4e): 링크의 초점 자식이 `AccessibleRole::Link` 노드다(초점 가능, 경계는 첫 보이는 조각). 노드 글자는 그 링크가 가장 안쪽인 구간의 원문(객체는 alt — 링크 안 링크의 글자는 안쪽 링크 몫)이다. 글자가 모두 안쪽 링크 몫이면 바깥 링크 이름은 `href`, 그것도 없으면 `id`다(둘 다 없으면 빈 이름). 말줄임으로 숨은 링크와 마크업을 바꿔 뗀 초점 자식은 접근성 `Excluded`라 노드를 내지 않는다(다시 보이면 돌아온다). `RichText` 접근 글자는 원문(태그 없음, 객체는 alt — 27.9).

### 27.8 읽기 전용 선택·복사(Rocks 추가)

- `SetSelectable(bool)`(기본 끔). 켜면 `RichText`가 초점을 받는다(Ctrl+C 때문 — Tab 정지이기도 하다, 링크 초점 자식보다 앞). 누르면 Application 규칙대로 경로의 가장 안쪽 초점 가능 요소인 `RichText`가 초점을 얻는다. 끄면 링크 초점 자식만 초점을 받는다 — 링크 아닌 글자를 눌러도 다른 편집기의 초점을 빼앗지 않는다. 끄면 선택을 지운다.
- 클립보드는 `ui::Platform` 쓰기(편집 텍스트와 같다) — `SetPlatform(const Platform&)`. 쓰기 함수가 없으면 복사는 NotReady(경고 로그 한 번)다.
- 선택은 원문(`GetPlainText`) byte 구간 `[begin, end)`이고 끝은 늘 클러스터 경계다. API: `GetSelection(begin, end)`, `Select(begin, end)`(클러스터 경계로 맞춘다), `SelectAll`, `ClearSelection`, `SelectedText(String&)`(객체 자리는 alt, 없으면 비움), `CopySelection()`.
- 마우스(왼쪽·터치): 누름 → 끌기로 선택(클러스터 경계 — 위치는 레이블 `HitText`), Shift+누름(`Application::IsShiftDown`)은 지금 선택의 기준점에서 넓히기, 두 번 누름 단어(`TextShaper::FindWordBoundaries`, 끌면 단어 단위로 넓힘), 세 번 누름 문단(강제 줄바꿈 사이 — 줄바꿈은 넣지 않음, 끌면 문단 단위). 링크 위 누름은 링크 누름이고, 끌기 문턱을 넘으면 그 누름 자리부터 선택이 된다(링크는 열지 않는다). 링크 아닌 곳을 누르면 앞 선택을 지우고 그 자리에서 시작한다.
- 그리기: 레이블이 바탕 highlight → 선택 → 글리프 → 밑줄 순으로 그린다(`TextLabel::SetSelectionRange(begin, end, color, opacity)` — 클러스터가 구간 안에 들면 줄 높이 상자, 배치는 바꾸지 않음). 색은 편집 텍스트 스타일 `selection`(UE SelectionBackgroundColor), 초점이 없으면 불투명도 0.5(`RichTextUnfocusedSelectionOpacity` — 초점을 잃어도 선택이 보이되 흐리다. 편집 텍스트는 초점이 없으면 선택을 그리지 않는다 — 읽기 전용 글은 복사하려고 다른 곳을 눌렀다 돌아오는 일이 잦아 남긴다).
- 키(초점이 `RichText`일 때): Ctrl+A(macOS Cmd) 전체, Ctrl+C·Ctrl+Insert 복사, Esc는 선택이 있으면 지우고 처리, 없으면 넘긴다. Shift+F10은 문맥 메뉴(메뉴 키는 `input::Key`에 아직 없다 — 입력 키를 늘릴 때 같이 받는다).
- 오른쪽 놓기 문맥 메뉴(`MenuAnchor::MakeContextAnchor`·`MenuBuilder` — 편집 텍스트 22.7a절과 같은 방식): Copy(선택이 있을 때)·Select All. 오른쪽 누름이 선택 밖이면 선택을 지운다(UE 편집 텍스트 caret 이동과 같은 결과). 선택이 꺼져 있으면 메뉴도 없다.
- 마크업을 바꾸면 선택·hover를 지운다.

### 27.8a 찾은 글 강조

`SetHighlightRanges(ranges, color)`가 원문 byte 구간들의 바탕을 칠하고, `RangeBounds(begin, end)`가 구간의 첫 보이는 줄 조각 상자를 준다. 앱이 `GetPlainText`에서 찾아 칠하고 그 자리로 스크롤한다(AI Assistant의 대화 안 찾기). 레이블의 같은 이름 함수(35.4절)를 앱이 직접 부르지 않는다. `RichText`는 링크의 hover·초점이 바뀔 때마다 레이블의 장식을 다시 입히므로 강조가 지워지고, 레이블 함수는 스타일이 준 바탕(코드 글자)을 지운다. 여기서는 스타일 바탕 위에 구간만 덮는다. 마크업을 바꾸면 강조도 지운다.

### 27.8b 글자색 구간(2026-12-31)

- `SetColorRanges(Span<const RichTextColorRange>)`가 원문 byte 구간마다 글자색(`ColorRef`)을 덮는다. 다시 셰이핑하지 않고 장식만 바꾸므로 코드에 구문 색을 입혀도 배치 비용이 없다.
- 구간은 앞에서부터 겹치지 않게 준다. 순서가 어긋나거나 글의 끝을 넘으면 `InvalidArgument`이고 앞의 색이 남는다. 링크의 색은 덮지 않는다.
- 글자가 바뀌면 지워진다. 글꼴의 언어나 스타일만 바뀌어 같은 글자로 다시 만들면 남는다(강조도 같다). 늦게 온 글꼴 때문에 코드의 색이 사라지지 않게 하기 위해서다. 강조(27.8a)와 함께 쓸 수 있다: 강조는 바탕, 이것은 글자다.

### 27.8c 글자 둘레만 칠하는 바탕(2026-12-31)

- 지금의 `highlight`는 줄 높이를 꽉 채운다. 문장 안의 코드 글자에 쓰면 줄 간격까지 칠해져 아래로 늘어지고, 두 줄로 나뉘면 위아래가 붙는다.
- `LabelDecoration`과 `RichTextRunStyle`에 `highlightRadius`를 더한다. 0(기본)이면 지금과 같다. 0보다 크면 그 글자의 자연 높이(ascent + descent)만 칠하고, 양 끝을 3씩 내밀고, 그 반경으로 둥글린다. 이어진 같은 바탕은 줄마다 상자 하나다.
- 바탕을 두르는 글자의 양 끝에는 4를 비운다(2027-01-01). 처음에는 내민 폭이 글자를 밀지 않게 했는데, 쉼표처럼 공백 없이 이어지는 글자에 바탕이 붙었다.
  - `TextShapeRun`과 `text::ParagraphRun`의 `spaceBefore`·`spaceAfter`가 그 폭이다. 셰이퍼는 run의 양 끝 클러스터의 `advance`에 더하고, `TextCluster`의 `spaceLeft`·`spaceRight`에 적는다. 줄바꿈·선택·커서는 `advance`만 보므로 따로 고칠 것이 없다. RTL 글자면 앞이 오른쪽이다.
  - 바탕은 비운 폭을 빼고 칠한다. 이어진 같은 바탕 안에서는 글꼴이 바뀌어도 벌어지지 않는다.
- 찾은 글 강조와 고른 글은 지금처럼 줄 높이를 채운다.

### 27.8d 밑줄과 취소선의 두께(2027-01-01)

글꼴이 준 두께를 화면 픽셀의 정수로 반올림하고 적어도 1 픽셀로 그린다(UE `ISlateTextLineHighlighter::OnPaint`). 14px Roboto의 두께는 0.68이라, 그대로 그리면 놓인 자리에 따라 위아래가 같은 픽셀에 맞춰져 선이 사라졌다. 대화를 스크롤하면 취소선과 링크의 밑줄이 나타났다 없어졌다 했다. `Hyperlink`의 밑줄, `EditableText`의 조합 밑줄, 그래프 노드 제목의 띠도 같은 함수(`UiCore/WholePixels.h`)로 맞춘다. 두께 0은 선이 없다는 뜻이라 1 픽셀로 올리지 않는다.

### 27.9 레이블 쪽 바탕(UW4r1 — `TextLabel`)

- 구조: `RichText`는 컨테이너다 — 자식 `TextLabel`(글자) + 인라인 Element + 링크 초점 자식. 그리기 순서: 레이블(바탕 highlight → 선택 → 글리프 → 밑줄·취소선) → 아이콘 → 인라인 Element → 링크 초점 외곽선. 히트는 인라인 Element가 먼저, 다음 링크·선택(`RichText` 자신).
- `LabelDecoration`: color를 `ColorRef`로(테마 슬롯은 그릴 때 푼다, 지정 색은 레이블 색 대신), highlight(`ColorRef`), underline 종류(없음·실선·점선), underlineOffset·thickness, strikeThrough. 글리프 tint는 흰색으로 두고 클러스터 색으로 그린다.
- `TextLabel::SetDecorations(Span<const LabelDecoration>)`: 배치를 건드리지 않고 그리기만 무효화(링크 hover·초점 바꾸기).
- `TextLabel::SetObjectMetrics(clusterIndex, advance, ascent, descent)`: 객체 클러스터 크기 바꾸기 → 다시 셰이핑 없이 줄 다시 나누기.
- 넘침 표: 지금 `OnPaint`에서 그때그때 하던 넘침 계산(End·MultiLineEnd·Middle·Start — 오른쪽 조각을 x로 옮겨 그림)을 Arrange에서 한 번 한다. 결과 `VisibleSegments()`(줄마다 보이는 시각 클러스터 구간 + x 이동량 + 표지 자리)를 공개하고 그리기·히트·`RichText` 자식 배치가 같이 쓴다. 표지 "…"는 `line.baseline − 표지 ascent`에 둔다. 숨은 클러스터의 객체는 배치 크기 0 + `Hidden`(원래 보이기 값은 기억했다가 다시 보이면 되돌린다 — Tab 수집에서도 빠진다), 링크는 판정에서 빠지고 초점 자식도 초점을 받지 않는다.
- 흐려지는 끝(`TextOverflow::Fade`, Rocks 추가): 폭을 넘는 줄의 끝에서 줄 높이의 1.25배 안에 가운데가 든 클러스터를 저마다 한 구간으로 나누고, 끝까지의 거리에 비례한 `LabelVisibleRun::opacity`를 준다. 글자·장식·바탕·선택·외곽선·그림자에 모두 곱한다. 끝을 지난 클러스터는 숨는다. 정렬과 상관없이 논리 시작이 보이는 쪽에 붙인다. 표지를 쓰지 않는다. 바탕 위에 그라데이션을 덮지 않으므로 뒤 색과 상관없다.
- 툴팁·접근 글자: `RichText`의 툴팁 칸은 하나다 — href 링크 위면 href(27.7절), 아니면 말줄임으로 잘렸을 때 전체 글자(`RichText::MakeFullTextToolTip` — 같은 마크업·스타일 집합·앱 데코레이터로 새 `RichText`를 만들어 툴팁 내용으로 넣는다. 글자 스타일은 이 요소의 것에 색만 툴팁 글자색, 스타일 집합은 원본과 똑같이(기본 집합을 비우고 원본 것을 모두 — 원본이 기본을 지웠으면 사본도 없다), 줄바꿈 폭은 툴팁 `wrapWidth`·줄바꿈 방식은 원본 것, 말줄임 없음. 툴팁을 열 때마다 다시 분석·셰이핑한다(hover 한 번에 한 번). 그래서 인라인 아이콘·이미지·Element와 run 색·바탕이 툴팁에도 그대로 보인다 — 레이블 글리프만 복사하던 `TextLabel::MakeFullTextToolTip`은 인라인 객체 자리가 빈칸이었다, 2026-12-08 사람 확인. 툴팁 안 Element는 입력을 받지 않는다), 둘 다 아니면 없음. `SetLinkToolTips(false)`는 href 툴팁만 끈다. `DefaultAccessibleText`는 U+FFFC → alt로 바꾼 원문이다.
- 실패 원자성: 셰이핑 뒤 단계(장식·접근 글자 배열)가 할당 실패로 멈추면 레이블은 새 글자, 원문·링크·객체 표는 앞 값으로 남는다(모든 조회가 범위를 검사해 충돌하지 않는다 — 할당 실패에서만 생기고 다음 `SetText`·`Refresh`가 바로잡는다).

### 27.10 링크 열기 — 범용 `OpenUrl`·`UrlPolicy`(Core), `platform::LaunchUrl`(PlatformBase), UI 연결 `LinkService`

URL 열기는 UI 전용이 아니다(게임의 상점 페이지·콘솔 명령·에디터 도움말도 같다 — 사용자 지적 2026-12-01). 그래서 정책과 열기는 범용 층에 두고, UI는 연결점(`LinkService`)만 가진다. 개정 1·2 초안의 UiCore `LinkPolicy`와 PlatformWindow `LaunchUrl`은 쓰지 않는다(PlatformWindow는 창·입력 backend라 URL 열기와 상관이 없다).

- 플랫폼(PlatformBase `Platform/LaunchUrl.h` — UE `FPlatformProcess::LaunchURL`과 같은 프로세스 층): `FileStatus LaunchUrl(const char* url, usize bytes, UrlLaunchReport& report)`. 정책은 거르지 않는다. PlatformBase는 로그를 남기지 못하므로 실제 경로(`DefaultBrowser`·`Shell`·`ShellAfterBrowserFailure`)와 브라우저 직접 실행이 멈춘 단계(`QueryCommand`·`CommandShape`·`BuildCommandLine`·`StartProcess`)·OS 오류를 `report`에 돌려준다 — 호출자(`OpenUrl`)가 로그로 남긴다(조용한 대체가 아니다). 빈 URL·NUL·큰따옴표(명령줄 인용이 깨진다)는 InvalidArgument, 잘못된 UTF-8은 InvalidArgument.
  - Win64(UE `WindowsPlatformProcess.cpp` 350–509행): 스킴이 http·https면 `AssocQueryStringW(ASSOCF_NOTRUNCATE | ASSOCF_IS_PROTOCOL, ASSOCSTR_COMMAND, "http", "open")`로 기본 브라우저 명령을 얻고(버퍼가 모자라면 한 번 다시), 첫 따옴표 쌍을 실행 파일, 나머지를 인자로 나눠 `%1`을 모두 URL로 바꾸고(없으면 끝에 `"URL"` — UE와 같다) `CreateProcessW`로 직접 실행한다(핸들 상속 없음, `DETACHED_PROCESS`, 핸들은 바로 닫는다 — UE `CreateProc` detached). 어느 단계든 실패하면 `ShellExecuteExW`로 연다(UE 마지막 대체 경로). 그 밖의 스킴(mailto 등)은 `ShellExecuteExW("open", SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI)`. 셸 실패: 연결된 앱 없음(`ERROR_NO_ASSOCIATION`·`ERROR_FILE_NOT_FOUND`)은 NotFound, 그 밖은 SystemError(nativeError = GetLastError). 셸 호출은 COM STA 스레드(게임·UI lane — TSF가 이미 STA로 초기화)에서 부르고, 동기 호출이라 짧게 막힐 수 있다(UE와 같다). PlatformBase가 Windows에서 shell32·shlwapi를 링크한다.
  - Android·Mac(Posix 판): 입력 검사 뒤 Unsupported(Android 단계 AP에서 `ACTION_VIEW` Intent, Mac 확인 단계에서 `NSWorkspace`/`LSOpenCFURLRef` — 둘 다 그때 기록에 남긴다).
- 정책(Core `Core/Text/UrlPolicy.h`·`UrlVerdict.h` — 플랫폼 무관, 시험 가능): `UrlVerdict Check(StringView url) const`가 판정 하나를 돌려준다(`UrlVerdictName`으로 로그). 순서: 빈 값 `Empty` → 길이 상한 2048 byte(`UrlPolicy::MaxUrlBytes`, 브라우저·셸 한도) `TooLong` → RFC 3986 문법(Core `TryParseUri` 재사용 — 공백·제어 문자·큰따옴표·비ASCII·잘못된 %HH, 앞뒤 공백도 문법 오류다) `Malformed` → 스킴 없음(상대 참조) `NoScheme` → 한 글자 스킴(`C:/…`) `DriveLetter` → 허용 목록 밖(`file:`·`javascript:` 등) `SchemeNotAllowed`. 비ASCII는 문법 오류라 유니코드 방향 제어(표시 위조)도 걸린다 — 국제화 주소는 percent-encoding해서 쓴다(개정 2 초안의 "비ASCII IRI 허용"을 바꾼다: 문법 검사를 하나로 두고, 위조 문자를 따로 나열하지 않는다). 허용 스킴은 대소문자 무시, 기본 `http`·`https`·`mailto`(생성 때 단다 — `AllowScheme`·`DisallowScheme`·`IsSchemeAllowed`, 스킴 문법이 틀리거나 한 글자면 InvalidArgument).
- 범용 진입점(Core `Core/App/OpenUrl.h`): `Result<void> OpenUrl(const UrlPolicy&, StringView url)` — 정책 판정(거부는 판정 이름과 경고 로그, InvalidArgument) → `platform::LaunchUrl` → 셸 대체가 있었으면 멈춘 단계·OS 오류 경고 로그 → 실패는 `FileErrorCode`로 바꾼 오류와 경고 로그. UI 밖 코드는 이것을 직접 부른다.
- UI 연결(UiCore `LinkService` — 커서·화면 색 서비스와 같은 방식): `Result<void> OpenLink(StringView url)`, `UiHostServices::SetLinkService`·`Link()`, `Application::SetLinkService`. 클립보드처럼 `ui::Platform` 함수 포인터가 아니라 서비스인 이유: 앱이 UI 링크의 정책·가로채기를 한 곳에서 바꾼다(UE `ShouldLaunchUrl`·`LaunchURLOverrideDelegate`는 전역). 호스트 구현(UiDemo `DemoLinkService`)은 자기 `UrlPolicy`로 `OpenUrl`을 부른다. 서비스가 없으면 `RichText`가 경고 로그(헤드리스·self-test — self-test는 가짜 서비스를 달아 실제 브라우저를 띄우지 않는다). UiDemo는 창마다 단다.
- `Hyperlink`(UW4c)·마크다운 링크(UW4m)도 같은 서비스로 연다.

### 27.11 Widget 층

- `RichTextBlockWidget`은 `RichText`를 감싼다. 속성: text(마크업 `Text`), 기본 글꼴 크기·tint, styles(`RichTextStyle` — name·typeface·italic·size·color·underline·strikeThrough·highlight, 값 없음은 "바꾸지 않음"), decorators(`SetDecorators` — 등록 순서 목록), overflow(넘침 정책), selectable(`ROCKS_PROPERTY` — 클립보드는 WidgetTree의 `Platform`).
- 개정 3 현황: selectable·decorators 목록은 구현했다. overflow는 아직 `ellipsis` bool(MultiLineEnd)이다 — `TextOverflow`를 리플렉션 열거(`ROCKS_ENUM`·안정 ID)로 올리는 일이 `TextLabelWidget`과 같이 걸려 있어 Widget 속성 후속(styles 글꼴 칸 Optional 지원과 같은 단계)으로 둔다. 이벤트 `linkClicked`(href·id)는 `ROCKS_PROPERTY` 이벤트 필드(Sparks 노출은 위젯 이벤트 결정과 함께 — 9.1절 후속).
- UiWidget의 `RichTextDecorator`·`RichTextImageDecorator`·`RichTextMarkup`은 지운다(UiFramework 것과 이름이 겹치는 기간을 두지 않는다 — 같은 단계에서 교체, 하위 호환 없음). 이미지 데코레이터는 UiFramework 데코레이터로 다시 만든다(텍스처 brush 인라인 객체).

### 27.12 파일

- UiFramework `Public/UiFramework/Text/RichText/`: `RichText.h`, `RichTextRunStyle.h`, `RichTextStyleSet.h`, `RichTextDecorator.h`, `RichTextDecoration.h`, `RichTextObjectKind.h`, `RichTextTagView.h`, `RichTextLink.h`, `RichTextIconDecorator.h`, `RichTextLinkDecorator.h`. `Private/Text/RichText/`에 같은 이름 cpp와 `RichTextLinkTarget.h/.cpp`(초점 자식 — 앱이 쓰지 않는 형식이라 Private), `RichTextLinks.cpp`(`RichText`의 링크 판정·입력·그리기 — 본체 파일을 나눈다). 마크업 파서 `RichTextMarkup`(헤더·cpp·시험)은 Localization 모듈에 있다(LZ3c2b).
- UiFramework `Text/TextShapeRun.h`·`ParagraphShapeOptions.h`, TextLayout `ShapeParagraphRuns`(`TextLayout/TextParagraphShaper.h`).
- Core `Core/Text/UrlPolicy.h`·`UrlVerdict.h`(+ `Private/Text/UrlPolicy.cpp`), `Core/App/OpenUrl.h`(+ `Private/App/OpenUrl.cpp`), 시험 `Core/Tests/UrlPolicyTests.cpp`. PlatformBase `Platform/LaunchUrl.h`(+ `Private/Win64/LaunchUrl.cpp`, `Private/Posix/LaunchUrl.cpp`). UiCore `LinkService.h`. UiDemo `DemoLinkService.h/.cpp`.

### 27.13 갤러리·self-test

- Text 탭 "Rich text" 묶음 행: 스타일 섞기(굵게·기울임·크기·색·Code 바탕·밑줄·취소선 — 한 줄의 큰 글자·작은 글자 기준선), 링크(실제 https URL — 누르면 브라우저, 사람 확인), id 링크(누르면 상태 글자 바뀜), 인라인 아이콘, 인라인 버튼 Element, 선택·복사 켠 문단, 말줄임(End·Middle).
- self-test 번호(16.8절 표, 190–215와 겹치지 않음): UW4r3 220 스타일 기준선(배치 데이터 — `line.baseline − cluster.ascent`로 큰·작은 글꼴 클러스터의 기준선이 0.5 px 안), 221 인라인 버튼 누름, 222 아이콘 자리. UW4r4 223 hover 커서 Hand·실선 밑줄, 224 id 링크 콜백, 225 href → 가짜 `LinkService`(실제 브라우저를 띄우지 않는다), 226 Tab 링크 초점. UW4r5 227 끌기 선택 → 복사 글자, 228 Ctrl+A·C, 229 Esc.

### 27.14 시험

- 마크업: 범위·자체 닫힘·`</>`·`</Name>`·중첩·`<b><i>x</b></i>`·속성 이스케이프·본문 이스케이프·잘못된 마크업 글자 그대로(`>` 없음·`<b x>`·작은따옴표·`<b x="1"y="2">`·탭 구분 허용·짝 없는 닫음·닫히지 않음)·줄 넘는 범위·원문의 진짜 U+FFFC·빈 문자열·태그만(`<Bold></>`).
- 스타일: 중첩 덮기(안쪽 색만 → 바깥 글꼴 유지), Italic+Bold → BoldItalic, 짝 없는 italic 경고, 글꼴 경계에서만 run, grapheme 안 경계 맞춤(`e` + U+0301), `<icon/>` + U+0301(독립 클러스터), 테마 전환 색.
- 배치: 크기가 다른 run 한 줄의 줄 높이·기준선(UE 식), `hasMetrics` 섞임, 줄바꿈 뒤 줄마다 따로, 큰 글꼴 범위 안 빈 줄(`<Big>a\n\nb</>`), 객체만 있는 줄, `lineHeightScale`·`scaleLastLine`, 객체 ascent·descent·음수 descent, 한 글꼴 `Shape`와 `ShapeRuns` 줄 높이 같음, HitTest 줄 경계(높이가 다른 줄), 밑줄 클러스터 글꼴 위치.
- 셰이핑: 기본 구현(기본 글꼴 한 run → `Shape`, 그 밖 `Unsupported`), 세그먼트 = 글꼴 ∩ BiDi, RTL 문단 안 LTR 굵은 run, 객체 앞뒤 줄바꿈 기회, CRLF.
- 레이블: `SetDecorations`가 배치를 바꾸지 않음, `SetObjectMetrics` 다시 줄 나누기, 넘침 표(End·Middle·Start 오른쪽 조각 x·표지 기준선), 숨은 객체.
- 링크: hover·커서·점선/실선, 누름·끌기 문턱, 링크 안 아이콘, 링크 안 링크, 여러 줄·RTL 조각 전체 강조, Tab·Shift+Tab·Enter(초점 자식), 콜백 참·거짓 → 서비스, 서비스 없음 경고, href 툴팁.
- 선택: 끌기(링크 위 시작 포함)·Shift·두 번·세 번, Ctrl+A·C(가짜 클립보드), 객체 alt, Esc, 마크업 바꾸면 선택·hover 지움, 초점 잃으면 흐린 색, 선택 꺼짐이면 초점 빼앗지 않음.
- 강조: 링크 hover 뒤에도 남음, 스타일 바탕은 구간 밖에서 그대로이고 지우면 돌아옴, 마크업을 바꾸면 지움, 원문 밖 구간 거절, 줄을 넘는 구간의 첫 조각 상자.
- 정책(Core `UrlPolicy_`): 허용·거부·대소문자·빈 값·스킴 없음·드라이브 경로(`C:/`·`C:\`)·`file:`·`javascript:`·앞뒤 공백·공백·큰따옴표·제어 문자·NUL·방향 제어·비ASCII·잘못된 %HH·길이 상한 경계·앱 추가·제거 스킴·잘못된 스킴 이름, `OpenUrl` 거부는 플랫폼에 가지 않음, `LaunchUrl` 입력 거부(null·큰따옴표·NUL).
- 데코레이터: 등록 순서·`Supports`, 실패 경고와 바깥 스타일 내용, 알 수 없는 이름 경고 한 번, 인라인 Element 자식·입력·원하는 크기 변경 재배치, 아이콘 키 없음 실패, 배율 변경.

### 27.15 단계

- **UW4r1 레이블 바탕**: `TextCluster` `hasMetrics`·ascent·descent, `TextLine` baseline, `TextLayoutModel` 줄 누적·HitTest, `TextLabel` baseline 인자·글리프 세로 위치·`LabelDecoration`(ColorRef·highlight·점선·밑줄 값)·`SetDecorations`·`SetObjectMetrics`·넘침 표(Arrange)·표지 기준선, 점선 공용 도우미(편집 텍스트도 사용). 시험.
- **UW4r2 셰이핑**: `text::ShapeParagraphRuns`(세그먼트·HarfBuzz 문맥·객체), `ShapeRunRequest` 문맥 필드, `TextShaper::ShapeRuns`·`Resolve`·기본 구현, `DemoTextShaper`, 시험 셰이퍼. 시험.
- **UW4r3 RichText 본체**: 마크업 파서 이동·확장, 스타일·합성·기본 집합, 데코레이터·아이콘, `RichText`(run 만들기·스타일 입히기·객체 배치·넘침 연동·툴팁·접근 글자·경고), `RichTextBlockWidget` 교체(UiWidget 옛 형식 삭제), 갤러리 행, self-test 220–222.
- **UW4r4 링크**: 링크 데코레이터·초점 자식·hover·커서·누름·키보드·툴팁·콜백, Core `UrlPolicy`·`OpenUrl`, PlatformBase `platform::LaunchUrl`(Win64·나머지 Unsupported), UiCore `LinkService`·`UiHostServices`, `DemoLinkService`, 갤러리 행, self-test 223–226.
- **UW4r5 선택·복사**: 선택·복사·문맥 메뉴·초점 규칙, 갤러리 행, self-test 227–229.
- 리뷰어 한 명이 UW4r 끝에 교차 검증한다. 사람 확인(링크로 브라우저 열기, 기준선·점선 밑줄 모양)은 끝에 모아서 묻는다.
- 진행(2026-12-01): UW4r1 3330ed293, UW4r2 9f7083725, UW4r3 215efc1d7(마크업 파서·스타일 합성·아이콘 데코레이터·RichText·위젯 교체·Text 탭 RICH TEXT·self-test 220–222. Widget `RichTextStyle`은 이름·밑줄·취소선·tint만 — 글꼴 칸은 Widget 속성 Optional 지원 뒤). UW4r4 372b29b3b(링크 데코레이터·초점 자식·hover·커서·누름·Tab·Enter·href 툴팁·콜백, 범용 Core `UrlPolicy`·`OpenUrl` + PlatformBase `LaunchUrl`, UiCore `LinkService`, UiDemo `DemoLinkService`, 갤러리 Links 행, self-test 223–226), UW4r5(이 커밋 — 선택·복사·키·문맥 메뉴, `TextLabel::SetSelectionRange`, 공용 `FindWordAt`, 갤러리 Selectable 행, self-test 227–229). 다음 UW4r 리뷰. Widget `linkClicked` 이벤트 필드는 위젯 이벤트 결정(9.1절 후속)과 함께 한다 — UW4r4는 Element 층까지.
