## 27. 리치 텍스트(UW4r — 9.1절)

- 상태: 설계 개정 1(2026-12-01 — 초안 + 교차 검증 33건 반영). 이 장이 UW4r의 기준이다.
- 지금은 UiWidget `RichTextBlockWidget`(이름 태그별 색·밑줄·취소선, 자체 닫힘 태그 이미지 데코레이터)뿐이라 에디터 부품이 쓸 수 없고 갤러리에도 없다. 글꼴(굵기·크기)을 바꿀 수 없고, 링크·인라인 Element·선택이 없다.
- 목표: UiFramework `RichText` Element(UE `SRichTextBlock`·`FRichTextLayoutMarshaller`·`ITextDecorator`·`FSlateHyperlinkRun`·`FSlateImageRun`·`FSlateWidgetRun` 대응), 그 바탕(줄마다 기준선 배치, 여러 글꼴 셰이핑), 링크 열기. UiWidget `RichTextBlockWidget`은 이것을 감싼다.

### 27.1 UE 대응과 차이

| UE | Rocks | 비고 |
|---|---|---|
| `SRichTextBlock` | `RichText`(UiFramework Element, 컨테이너) | 읽기 전용 |
| `FDefaultRichTextMarkupParser` | `ParseRichTextMarkup` | 27.2 |
| `FRichTextLayoutMarshaller` + 텍스트 스타일 집합 | `RichTextStyleSet` | 27.3 |
| `ITextDecorator` | `RichTextDecorator` | 27.4 |
| `FSlateHyperlinkRun`·`FHyperlinkStyle`·`SRichTextHyperlink` | 링크 데코레이터 `<a>`, 링크 초점 자식 | 27.7 |
| `FSlateImageRun` | 아이콘 데코레이터 `<icon>` | SVG 벡터 brush |
| `FSlateWidgetRun` | 인라인 Element | 앱 데코레이터 |
| `FTextLayout` 줄 높이(run별 `GetMaxHeight`·`GetBaseLine`) | `TextLayoutModel` 클러스터 기준선 | 27.5 |
| `FPlatformProcess::LaunchURL` | `platform::LaunchUrl`(PlatformBase) + `LinkService` | 27.10 |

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
- 잘못된 마크업은 글자 그대로 둔다(UE와 같다): `>` 없는 `<`, 문법이 틀린 태그(`<b x>`, `<b x='1'>`, `<b x="1"y="2">`), 짝 없는 닫는 태그, 끝까지 닫히지 않은 여는 태그. 마지막 경우를 위해 파서는 두 번 처리한다: 1차로 태그 짝을 맞추고(닫히지 않은 여는 태그를 글자로 표시), 2차로 원문·run을 만든다(이미 입힌 스타일을 되돌리지 않는다). 파서(`RichTextMarkup` — 공개)는 문법만 본다: 결과는 태그를 벗긴 원문과 태그 목록(원문 byte 구간·부모·이름·속성 — 연 순서)이다. 데코레이터·스타일 판정과 객체 자리(U+FFFC) 넣기는 `RichText`가 한다. UiWidget의 지금 파서는 지운다(공용 하나).
- 범위는 줄을 넘어도 된다(UE는 줄마다 따로 분석해 줄을 넘지 못한다).
- 결과(`RichTextMarkup`): 태그를 벗긴 원문 UTF-8(`plain` — 인라인 객체 자리는 U+FFFC 하나), 원문 byte 구간별 스타일 run, 링크 구간, 인라인 객체 목록(원문 byte 위치 — 원문에 원래 있던 U+FFFC는 객체가 아니라 그냥 글자다). 원문 byte 위치가 셰이핑·선택·복사의 좌표다.
- 입력은 `Text`(지역화)다. 마크업은 번역 뒤 원문에서 분석한다(번역자가 태그를 옮긴다 — UE와 같다). 해석은 `TextShaper::Resolve`(27.6).

### 27.3 스타일

- `RichTextRunStyle`: 바꾸는 항목만 값이 있다(`Optional`) — typeface(`Typeface` — 굵기 쪽), italic(`bool`), size(96 DPI 포인트), letterSpacing, color(`ColorRef`), underline, strikeThrough, highlight(글자 뒤 바탕 `ColorRef` — 인라인 코드·검색 일치).
- 합성: 바깥에서 안쪽으로 차례로 덮는다. 최종 typeface = 가장 안쪽 typeface(없으면 기본 글꼴)에 가장 안쪽 italic을 적용한 것이다. italic 적용 표: Regular→Italic, Bold→BoldItalic, Black→BlackItalic, BoldCondensed→BoldCondensedItalic, 이미 기울임이면 그대로. 기울임 짝이 없는 typeface(Medium·Light·VeryLight·Mono)에 italic이면 그 typeface 그대로이고 경고 로그 한 번이다(`<Italic><Bold>x</></>`는 BoldItalic — `Typeface`가 단일 열거라 따로 합성한다).
- `RichTextStyleSet`: 이름 → `RichTextRunStyle`. 이름 비교는 대소문자를 구별한다(UE `FName`은 구별하지 않는다 — 앱 코드 이름이라 오타를 숨기지 않고, 알 수 없는 이름은 경고한다).
- 기본 스타일은 `RichText`의 `TextStyle`(글꼴·색 — UE `TextStyle` 인자)이다.
- 기본 집합(`RichTextStyleSet::AddDefaults` — `RichText`가 처음에 단다, 앱이 더하거나 바꾼다): `Bold`(typeface Bold), `Italic`(italic), `Mono`(Mono), `Code`(Mono + highlight `Input`), `Warning`(색 Warning), `Error`(색 Error), `Muted`(색 White25), `Hyperlink`(27.7).
- 색은 `ColorRef`다(테마 슬롯이면 그릴 때 활성 테마로 푼다 — 테마를 바꿔도 다시 셰이핑하지 않는다). 지정된 색은 레이블 색을 **바꾼다**(곱하지 않는다 — UE run 스타일 색과 같다). 비활성 흐림은 레이블 규칙 그대로다.
- 셰이핑 경계: 글꼴(typeface·size·letterSpacing)이 바뀌는 곳에서만 run을 나눠 셰이핑한다. 색·밑줄·취소선·바탕은 셰이핑 뒤 클러스터별로 입힌다(한 run 안의 결합 글자·아랍 연결을 나누지 않는 지금 규칙 유지). 글꼴 경계가 grapheme 안에 떨어지면 경계를 그 grapheme 시작으로 옮긴다(첫 byte 스타일 — 결합 글자를 나누지 않는다).

### 27.4 데코레이터

- `RichTextDecorator`(UE `ITextDecorator`): `Supports(name, attributes)`와 `Decorate(name, attributes, content, context)`. 결과(`RichTextDecoration`)는 셋 중 하나다:
  - 스타일 run: 내용을 그 스타일로(링크는 링크 대상이 붙는다).
  - 인라인 객체: 종류(Element·아이콘 — SVG 벡터 brush·이미지 — 텍스처 `PaintGlyph`), 크기, 기준선 오프셋(비면 글자 상자 가운데 — 27.5), alt 글자. 범위 태그면 내용은 버리고 객체 하나다(UE `FSlateWidgetRun`).
  - 실패(오류): `RichText`가 경고 로그(태그 이름·원인)를 남기고 그 태그는 알 수 없는 태그처럼(내용은 바깥 스타일) 둔다.
- 고르는 순서: 앱 데코레이터(등록 순서, `Supports`가 참인 첫 것) → 기본 데코레이터(링크·아이콘) → 스타일 집합 이름 → 알 수 없음(27.1). 알 수 없는 이름은 경고 로그를 이름마다 한 번(마크업을 바꿀 때까지).
- 아이콘 `<icon src="Common/Settings" size="16" color="Primary" alt="Settings"/>`: `VectorImageKey` 경로, size는 UI 단위(배율 1의 px — UE brush `ImageSize`와 같다, 기본 = 기본 글꼴의 ascent), color는 테마 슬롯 이름 또는 `#RRGGBB`·`#RRGGBBAA`(기본 = 그 자리 글자색), alt는 복사·접근 글자. src가 비었거나 값이 잘못되면 실패다. 키의 등록 여부는 그릴 때 `PaintList`의 벡터 이미지 해석기가 판정한다(데코레이터 시점에는 아틀라스가 없다). 아이콘은 그리기만 하는 객체다(자식 Element가 아니다 — `PaintList` 벡터 brush).
- 인라인 Element(`<widget id="x"/>` 같은 앱 데코레이터): 데코레이터가 `SharedPtr<Element>`를 준다. `RichText`의 자식이 되고 입력(누름·초점·hover)을 받는다. 원하는 크기가 바뀌면(자식 `InvalidateLayout`) 그 객체 클러스터의 폭·ascent·descent를 고치고 다시 줄을 나눈다(다시 셰이핑하지 않음 — UE도 배치마다 `GetDesiredSize`). 마크업을 바꾸면 버리고 새로 만든다.

### 27.5 줄 배치 — 클러스터 기준선(UE `FTextLayout` 122–127·426·448–451행)

- `text::TextCluster`에 `hasMetrics`, `ascent`, `descent`(기준선 위·아래, px)를 더한다. `hasMetrics`가 거짓이면 문단 값(ascent = 문단 기준선 B, descent = `lineHeight` − B)이다. descent는 음수일 수 있다(기준선 위에 뜬 객체). 입력 검증: 유한수, ascent + descent ≥ 0.
- 줄 높이 = 그 줄의 (최대 ascent + 최대 descent) × `lineHeightScale`(UE `MaxAboveBaseline + MaxBelowBaseline`, `LineHeightPercentage`, 마지막 줄 `scaleLastLine` 그대로). 빈 줄(클러스터 없음)은 그 줄 바로 앞 클러스터의 값(없으면 문단 값 — UE 빈 줄은 그 줄 run 글꼴).
- 글꼴 값은 한 식이다: ascent = 그 글꼴 ascender, descent = 그 글꼴 lineHeight − ascender(line gap은 아래 — 지금 DemoText 배치와 같다). 그래서 한 글꼴 `Shape` 경로와 `ShapeRuns` 경로의 줄 높이가 같다(시험).
- 문단 기준선 B는 `TextLabel::SetShapedText`의 끝 인자 `baseline`(기본 0 = `lineHeight` — 지금처럼 클러스터 위 기준)이다. 호출처는 바뀌지 않는다.
- `text::TextLine`에 `baseline`(줄 위에서 기준선까지)을 더한다. `TextLayoutModel`은 줄마다 y·height·baseline을 누적하고(고정 `lineHeight_` 멤버를 없앤다), `DesiredSize`는 줄 높이 합, `HitTest`는 줄 y 이분 탐색이다.
- 레이블은 글리프를 `line.baseline − 클러스터 ascent`만큼 내려 그린다(글리프 위치는 지금처럼 클러스터 위 기준 — 클러스터 위 = 그 run 글꼴 ascender 위).
- 인라인 객체: ascent = 높이 − 오프셋, descent = 오프셋(오프셋 = 기준선에서 객체 아래까지, UE `FSlateImageRun` `Baseline` 기본 0 — 객체 아래가 글자 기준선). 아이콘 기본은 글자 상자 가운데: 문단 A·D, 높이 h면 ascent = (A − D)/2 + h/2, descent = h/2 − (A − D)/2.
- 밑줄·취소선은 클러스터 글꼴 기준이다(UE `FSlateTextUnderlineLineHighlighter` — run 스타일 글꼴): `LabelDecoration`에 underlineOffset(기준선 아래)·thickness를 싣고(셰이퍼가 `FontMetrics::underlinePosition`·`underlineThickness`로 채운다, 0이면 지금 규칙 — 줄 바닥·`lineHeight/16`), 취소선은 기준선 − ascent × 0.3(UE strike 기본 위치 — 시험 값). 히트 테스트·caret·선택 상자 높이는 줄 높이다.

### 27.6 여러 글꼴 셰이핑

- 공용 함수(TextLayout — 셰이퍼마다 따로 짜지 않는다): `text::ShapeParagraphRuns(backend, font, plain, runs, options, out)`.
  - 문단 경계(grapheme·줄바꿈·단어)와 BiDi는 문단 전체로 한 번 찾는다.
  - 세그먼트 = 글꼴 run ∩ BiDi run. 방향은 세그먼트마다 고정해서 셰이핑한다(`ShapeText`의 자체 BiDi를 쓰지 않는다).
  - HarfBuzz 문맥: `ShapeRunRequest`에 문단 원문과 세그먼트 위치(item offset·length)를 넘긴다(`hb_buffer_add_utf8` 문맥 — 글꼴 경계 양쪽의 아랍 연결형이 문맥을 본다).
  - 객체 run: U+FFFC 한 클러스터, 글리프 없음, 주어진 폭·ascent·descent, 앞뒤 줄바꿈 기회를 강제로 둔다. 객체 뒤의 결합 문자·ZWJ는 독립 클러스터다(grapheme 규칙 GB9보다 객체 경계가 먼저).
  - 출력: 클러스터(`hasMetrics`·ascent·descent·bidi level·경계), 클러스터별 글리프, 클러스터별 밑줄 값, 문단 기준선.
  - BiDi 범위: 수준은 짝·홀(0·1)만 낸다(지금 DemoText와 같다 — 중첩 수준은 UW4e 뒤 과제), 문단 기본 방향은 Auto(첫 강한 문자).
- `ui::TextShaper`:
  - `ShapeRuns(TextLabel&, StringView plain, Span<const TextShapeRun>, const ParagraphShapeOptions&)` — run: 끝 byte, 종류(글자·객체), 글꼴(`FontStyle` — typeface·size·letterSpacing), 객체면 폭·ascent·descent. `ParagraphShapeOptions`: culture(빈 것은 셰이퍼 기본), 기본 방향(Auto·LTR·RTL), 기본 글꼴(`FontStyle` — 문단 기준선·빈 줄 값).
  - `Resolve(const Text&, String& out)` — 지역화 해석(기본 구현: 번역 없는 원문 — 지금 위젯이 한 번 셰이핑해 번역문을 얻던 우회를 없앤다). culture는 `ShapeRuns`가 받는다.
  - 기본 구현의 `ShapeRuns`: run이 하나이고 글꼴이 셰이퍼 기본(Regular·자간 0)이고 객체가 없으면 `Shape`로 처리한다. 아니면 `Unsupported`(조용히 한 글꼴로 바꾸지 않는다 — `RichText`가 경고 로그). UiDemo `DemoTextShaper`·시험 셰이퍼가 공용 함수로 구현한다.

### 27.7 링크

- 마크업: `<a href="https://…">글자</>`, `<a id="name">글자</>`, 둘 다 있어도 된다. 그 밖의 속성도 모두 링크에 남는다(UE는 속성 맵 전체를 `NavigateDelegate`로 넘긴다). href·id가 둘 다 없으면 실패(경고).
- 모양(UE `"Hyperlink"` 534–538행 — 보통 점선 밑줄 `HyperlinkDotted`, hover 실선 `HyperlinkUnderline`): 스타일 `Hyperlink`(글자색 `Primary`), 보통 1 px 점선 밑줄, hover·초점 실선 밑줄. 점선은 편집 텍스트 조합 밑줄 그리기(22장 — 1 px 칠·빔 조각)를 공용 도우미로 옮겨 같이 쓴다. 글자 글꼴은 바깥 run 스타일 + `style` 속성(27.1).
- 툴팁: href가 있으면 href 전체를 툴팁으로 보인다(UE `SlateHyperlinkRun.cpp` 91–99행 — 보이는 글자와 실제 주소가 다른 링크를 사용자가 알아챈다). 앱이 툴팁을 끌 수 있다.
- 초점(UE는 링크 블록마다 focusable `SButton`): 링크마다 보이지 않는 초점 자식(`RichTextLinkTarget` — 크기는 첫 보이는 조각 상자, `HitTestInvisible`, 초점 가능)을 둔다. 그래서 Tab·Shift+Tab은 Application 탐색 그대로 링크 사이를 돌고 밖으로 나간다(들어온 방향을 따로 알 필요가 없다). 초점 자식이 Enter·Space(확인 동작)를 받아 연다. 초점 외곽선은 `RichText`가 그 링크의 모든 조각을 감싸 그린다(자식은 `OnQueryShowFocus` 거짓).
- 마우스: 포인터 아래 클러스터가 링크면 그 링크(모든 줄 조각) hover, 커서 Hand. 왼쪽 누름 → 같은 링크 위 놓음(끌기 문턱 안)이면 연다. 문턱을 넘으면 선택(27.8 — 선택이 꺼져 있으면 아무것도 안 함). 링크 안 아이콘을 눌러도 링크다. 링크 안 링크는 안쪽이 이긴다.
- 열기: `SetOnLinkClicked(Delegate<bool(const RichTextLink&)>)`(href·id·속성)가 참을 돌려주면 끝이다. 거짓이거나 묶이지 않았으면 href를 `LinkService`(27.10)로 연다. href 없이 처리되지 않은 id 링크는 경고 로그.
- 접근성: 링크마다 `AccessibleRole::Link` 노드는 UW4e 범위다. `RichText` 접근 글자는 원문(태그 없음, 객체는 alt — 27.9).

### 27.8 읽기 전용 선택·복사(Rocks 추가)

- `SetSelectable(bool)`(기본 끔). 켜면 `RichText`가 초점을 받는다(Ctrl+C 때문). 끄면 링크 초점 자식만 초점을 받는다 — 링크 아닌 글자를 눌러도 다른 편집기의 초점을 빼앗지 않는다.
- 누름 → 끌기로 byte 구간 선택(클러스터 경계), Shift+누름 넓히기, 두 번 누름 단어(`TextShaper::FindWordBoundaries`), 세 번 누름 문단(강제 줄바꿈 사이). 링크 위에서 시작한 끌기도 문턱을 넘으면 선택이다.
- 선택 상자는 글자 뒤(바탕 → 선택 → 글리프), 줄 높이 안 클러스터 폭, 편집 텍스트 선택 색. 초점이 없으면 흐린 색(편집 텍스트 비활성 선택과 같다). 마우스 초점이면 초점 외곽선은 숨긴다(`OnQueryShowFocus`).
- Ctrl+A 전체, Ctrl+C·Ctrl+Insert 복사, Esc 선택 지움. 복사는 원문 구간이고 객체는 alt(없으면 비움)다. 클립보드는 `ui::Platform` 쓰기(편집 텍스트와 같다).
- 오른쪽 놓기 문맥 메뉴: Copy·Select All(편집 텍스트 메뉴의 읽기 전용 부분 — `MenuAnchor::OpenAt`).
- 마크업을 바꾸면 선택·hover를 지운다.

### 27.9 레이블 쪽 바탕(UW4r1 — `TextLabel`)

- 구조: `RichText`는 컨테이너다 — 자식 `TextLabel`(글자) + 인라인 Element + 링크 초점 자식. 그리기 순서: 레이블(바탕 highlight → 선택 → 글리프 → 밑줄·취소선) → 아이콘 → 인라인 Element → 링크 초점 외곽선. 히트는 인라인 Element가 먼저, 다음 링크·선택(`RichText` 자신).
- `LabelDecoration`: color를 `ColorRef`로(테마 슬롯은 그릴 때 푼다, 지정 색은 레이블 색 대신), highlight(`ColorRef`), underline 종류(없음·실선·점선), underlineOffset·thickness, strikeThrough. 글리프 tint는 흰색으로 두고 클러스터 색으로 그린다.
- `TextLabel::SetDecorations(Span<const LabelDecoration>)`: 배치를 건드리지 않고 그리기만 무효화(링크 hover·초점 바꾸기).
- `TextLabel::SetObjectMetrics(clusterIndex, advance, ascent, descent)`: 객체 클러스터 크기 바꾸기 → 다시 셰이핑 없이 줄 다시 나누기.
- 넘침 표: 지금 `OnPaint`에서 그때그때 하던 넘침 계산(End·MultiLineEnd·Middle·Start — 오른쪽 조각을 x로 옮겨 그림)을 Arrange에서 한 번 한다. 결과 `VisibleSegments()`(줄마다 보이는 시각 클러스터 구간 + x 이동량 + 표지 자리)를 공개하고 그리기·히트·`RichText` 자식 배치가 같이 쓴다. 표지 "…"는 `line.baseline − 표지 ascent`에 둔다. 숨은 클러스터의 객체는 배치 크기 0 + `HitTestInvisible`, 링크는 판정에서 빠진다.
- 툴팁·접근 글자: `RichText`가 전체 글자 툴팁 factory와 `DefaultAccessibleText`를 재정의한다(U+FFFC → alt로 바꾼 원문).

### 27.10 링크 열기 — `platform::LaunchUrl`·`LinkPolicy`·`LinkService`

- 플랫폼(PlatformBase `Platform/LaunchUrl.h` — UE `FPlatformProcess::LaunchURL`, 프로세스·셸 기능이 있는 곳이다): `Result<void> LaunchUrl(StringView url)`. 정책은 거르지 않는다(호출자가 거른다 — 아래).
  - Win64(UE `WindowsPlatformProcess.cpp` 350–509행): http·https는 `AssocQueryStringW(ASSOCSTR_COMMAND, "http", "open")`로 기본 브라우저 명령을 얻어 `%1`에 URL을 넣고 `CreateProcessW`로 직접 실행한다(UE — `ShellExecute`를 피한다). 명령을 얻지 못하면 원인을 경고 로그로 남기고 `ShellExecuteExW`로 연다(UE 마지막 대체 경로와 같다). 그 밖의 허용 스킴(mailto 등)은 `ShellExecuteExW(SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI)`, 실패는 `GetLastError` → 오류·경고 로그. 셸 호출은 COM STA 스레드(게임·UI lane — TSF가 이미 STA로 초기화)에서 부르고, 동기 호출이라 짧게 막힐 수 있다(UE와 같다).
  - Android·Mac·그 밖: 이 단계에서는 `Unsupported`(Android는 PlatformBase에 JNI 다리가 없다 — Android 단계 AP에서 `ACTION_VIEW` Intent, Mac은 Mac 확인 단계에서 `NSWorkspace`/`LSOpenCFURLRef` — 둘 다 그때 기록에 남긴다). 호출자가 경고 로그를 남긴다(동작하는 척하지 않는다).
- 정책(UiCore `LinkPolicy` — 플랫폼 무관, 시험 가능): 앞뒤 공백은 실패(자르지 않는다), 제어 문자(0x00–0x1F·0x7F)와 유니코드 방향 제어(U+202A–202E·U+2066–2069 — 표시 위조)는 거부, 길이 상한 2048 byte(브라우저·셸 한도 — 이름 있는 상수). 스킴 = RFC 3986 `ALPHA *( ALPHA / DIGIT / "+" / "-" / "." ) ":"`, 대소문자 무시. 기본 허용 `http`·`https`·`mailto`. 스킴 없음(상대 경로)·한 글자(`C:\…`)·목록 밖(`file:`·`javascript:` 등)은 거부. 앱이 허용 스킴을 더하거나 뺀다.
- 서비스(UiCore `LinkService` — 커서·스크린 색 서비스와 같은 방식): `Result<void> OpenLink(StringView url)`, `UiHostServices::SetLinkService`. 클립보드처럼 `ui::Platform` 함수 포인터가 아니라 서비스인 이유: 앱 전체에서 정책·가로채기를 한 곳에서 바꾼다(UE `ShouldLaunchUrl`·`LaunchURLOverrideDelegate`는 전역). 호스트 구현(UiDemo `DemoLinkService`): 정책 판정 → `platform::LaunchUrl`. 거부·실패는 원인과 함께 경고 로그. 서비스가 없으면 `RichText`가 경고 로그.
- `Hyperlink`(UW4c)·마크다운 링크(UW4m)도 같은 서비스로 연다.

### 27.11 Widget 층

- `RichTextBlockWidget`은 `RichText`를 감싼다. 속성: text(마크업 `Text`), 기본 글꼴 크기·tint, styles(`RichTextStyle` — name·typeface·italic·size·color·underline·strikeThrough·highlight, 값 없음은 "바꾸지 않음"), decorators, overflow(넘침 정책), selectable. 이벤트 `linkClicked`(href·id)는 `ROCKS_PROPERTY` 이벤트 필드(Sparks 노출은 위젯 이벤트 결정과 함께 — 9.1절 후속).
- UiWidget의 `RichTextDecorator`·`RichTextImageDecorator`·`RichTextMarkup`은 지운다(UiFramework 것과 이름이 겹치는 기간을 두지 않는다 — 같은 단계에서 교체, 하위 호환 없음). 이미지 데코레이터는 UiFramework 데코레이터로 다시 만든다(텍스처 brush 인라인 객체).

### 27.12 파일

- UiFramework `Public/UiFramework/Text/RichText/`: `RichText.h`, `RichTextRunStyle.h`, `RichTextStyleSet.h`, `RichTextDecorator.h`, `RichTextDecoration.h`, `RichTextInlineObject.h`, `RichTextLink.h`, `RichTextMarkup.h`(파서 결과·`ParseRichTextMarkup`), `RichTextIconDecorator.h`, `RichTextLinkDecorator.h`, `RichTextLinkTarget.h`. `Private/Text/RichText/`에 같은 이름 cpp.
- UiFramework `Text/TextShapeRun.h`·`ParagraphShapeOptions.h`, TextLayout `ShapeParagraphRuns`(`TextLayout/TextParagraphShaper.h`).
- UiCore `LinkPolicy.h`·`LinkService.h`, PlatformBase `Platform/LaunchUrl.h`(+ `Private/Win64/LaunchUrl.cpp`, `Private/Common/UnsupportedLaunchUrl.cpp` 등 백엔드 배치는 그 모듈 규칙).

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
- 정책: 허용·거부·대소문자·빈 스킴·드라이브 경로·`file:`·`javascript:`·앞뒤 공백·제어 문자·방향 제어 문자·길이 상한·앱 추가 스킴.
- 데코레이터: 등록 순서·`Supports`, 실패 경고와 바깥 스타일 내용, 알 수 없는 이름 경고 한 번, 인라인 Element 자식·입력·원하는 크기 변경 재배치, 아이콘 키 없음 실패, 배율 변경.

### 27.15 단계

- **UW4r1 레이블 바탕**: `TextCluster` `hasMetrics`·ascent·descent, `TextLine` baseline, `TextLayoutModel` 줄 누적·HitTest, `TextLabel` baseline 인자·글리프 세로 위치·`LabelDecoration`(ColorRef·highlight·점선·밑줄 값)·`SetDecorations`·`SetObjectMetrics`·넘침 표(Arrange)·표지 기준선, 점선 공용 도우미(편집 텍스트도 사용). 시험.
- **UW4r2 셰이핑**: `text::ShapeParagraphRuns`(세그먼트·HarfBuzz 문맥·객체), `ShapeRunRequest` 문맥 필드, `TextShaper::ShapeRuns`·`Resolve`·기본 구현, `DemoTextShaper`, 시험 셰이퍼. 시험.
- **UW4r3 RichText 본체**: 마크업 파서 이동·확장, 스타일·합성·기본 집합, 데코레이터·아이콘, `RichText`(run 만들기·스타일 입히기·객체 배치·넘침 연동·툴팁·접근 글자·경고), `RichTextBlockWidget` 교체(UiWidget 옛 형식 삭제), 갤러리 행, self-test 220–222.
- **UW4r4 링크**: 링크 데코레이터·초점 자식·hover·커서·누름·키보드·툴팁·콜백, `LinkPolicy`·`LinkService`·`UiHostServices`, `platform::LaunchUrl`(Win64·나머지 Unsupported), `DemoLinkService`, 갤러리 행, self-test 223–226.
- **UW4r5 선택·복사**: 선택·복사·문맥 메뉴·초점 규칙, 갤러리 행, self-test 227–229.
- 리뷰어 한 명이 UW4r 끝에 교차 검증한다. 사람 확인(링크로 브라우저 열기, 기준선·점선 밑줄 모양)은 끝에 모아서 묻는다.
- 진행(2026-12-01): UW4r1 3330ed293, UW4r2 9f7083725, UW4r3(이 커밋 — 마크업 파서·스타일 합성·아이콘 데코레이터·RichText·위젯 교체·Text 탭 RICH TEXT·self-test 220–222. Widget `RichTextStyle`은 이름·밑줄·취소선·tint만 — 글꼴 칸은 Widget 속성 Optional 지원 뒤). 다음 UW4r4.
