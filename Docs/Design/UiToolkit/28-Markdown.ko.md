## 28. 마크다운 뷰(UW4m — 9.1절)

- 상태: 설계 개정 2(2026-12-02 — 개정 1 초안, 개정 2 교차 검증 반영: 엔티티 주입 차단·입력 상한·ScrollView 안 높이·md4c 세부(엔티티 키·속성 조각·콜백 중단·빽빽한 목록·alt)·링크 인코딩·표 열 폭·slug·HTML 정책), 개정 3 구현 리뷰 반영: 바꾸지 않는 측정 `MeasureText`·로컬 표지 기준선·표 최소 폭 단어 정책·스타일 바뀜 재구성·자르기·원자적 재구성·slug base 접미사·HTML 상태·그림 경고 상한). 이 장이 UW4m의 기준이다.
- UE 코어 Slate에는 마크다운 뷰가 없다(에디터 도움말은 UDN 문서·`SRichTextBlock` 손 마크업). Rocks는 에디터 도움말·설명 패널, 툴팁 본문, 변경 기록, 게임 패치 노트를 마크다운 원문 그대로 보인다.
- 목표: UiFramework `MarkdownView` Element — CommonMark + GFM 표·취소선·작업 목록·자동 링크를 블록 배치로 그린다. 글자는 UW4r `RichText`(27장)를 블록마다 하나씩 써서 링크·아이콘·선택을 그대로 얻는다. 파서는 md4c(사용자 결정 2026-11-26 — 직접 짜지 않는다).

### 28.1 파서 — md4c 반입

- 라이브러리: md4c 0.5.2(MIT, C — CommonMark 0.31 준수, SAX식 콜백이라 문서 트리를 만들지 않는다, 비재귀). 출처는 GitHub 저자 저장소의 태그 `release-0.5.2` 압축본(sha256 `55d0111d48fb11883aaee91465e642b8b640775a4d6993c2d0e7a8092758ef21`). 가져오는 파일: `src/md4c.c`·`md4c.h`(파서), `src/entity.c`·`entity.h`(HTML 이름 엔티티 표 — md4c-html이 쓰는 것, 파서는 엔티티를 풀지 않고 원문을 넘긴다), `LICENSE.md`. md4c-html·md2html·시험은 가져오지 않는다. 0.5.2 이후 upstream 수정(fuzz 등)은 다음 업그레이드 때 본다(지금 받은 판은 최신 릴리스).
- 반입 절차는 NanoSvg와 같다(17.2절): `Engine/Source/ThirdParty/Md4c/`에 `ThirdParty.json`(출처·라이선스·파일 해시), `Md4c.Build.cs`(ThirdPartyModuleRules), `Md4cGlue.c`. glue는:
  - 표준 헤더를 먼저 넣고 `DEBUG`를 지운다(md4c는 DEBUG에서 내부 검사 실패 때 `exit(1)` — 84–92행), `MD4C_USE_UTF8`을 정한다.
  - `malloc`·`realloc`·`free`를 `RocksMd4cMalloc`·`RocksMd4cRealloc`·`RocksMd4cFree`로, 전역 `entity_lookup`을 `RocksMd4cEntityLookupRaw`로 바꾼 뒤 `entity.c`·`md4c.c`를 한 번 컴파일한다(`qsort`·`bsearch`는 할당하지 않아 그대로).
  - `RocksMd4cLookupEntity(name, size, codePoints)`를 낸다. 키는 `&`·`;`를 **포함한** 원문 전체(`"&copy;"`)다(entity.c 표 이름과 `strncmp` 비교 — 2172행).
  - hook은 Md4c를 링크하는 UiFramework가 Core LibraryHeap으로 정의한다(UiRender NanoSvgHooks와 같다). 시험 접근(`MarkdownTestAccess.h` — Private)은 hook이 n번째 할당부터 실패하게 하는 카운트다운을 둔다(할당 실패·누수 시험 — PlatformBase `VirtualMemoryTestAccess`와 같은 방식).
- 방언: `MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS | MD_FLAG_PERMISSIVEAUTOLINKS | MD_FLAG_COLLAPSEWHITESPACE`. LaTeX·위키 링크·밑줄 확장은 끈다. 원문 HTML은 **인식은 켜고 해석하지 않는다**(패치 노트·README에 흔한 주석·`<br>`가 글자로 새지 않게): HTML 블록·인라인의 주석(`<!-- -->`)은 숨기고, `<br>`·`<br/>`·`<br />`는 강제 줄바꿈, 그 밖의 태그는 이스케이프한 글자 그대로 보인다(태그를 해석하지 않으므로 안전하다).
- 오류: 콜백은 실패하면 **음수**를 돌려주고 원인 오류를 파서 문맥에 적는다(md4c는 `ret < 0`일 때만 멈춘다 — 410행). `md_parse`가 0이 아니면 문맥의 오류(없으면 OutOfMemory — md4c 내부 실패도 -1)이고 앞 문서를 둔다. `debug_log`는 늘 경고 로그로 잇는다(성공한 파싱에서도 오는 알림 — 예 열 129개 이상 표를 문단으로 바꿈 — 은 조용한 대체라 남긴다). 실패 원인 로그는 Rocks 쪽에서 한 번 남긴다.

### 28.2 문서 모델 — `MarkdownDocument`

- md4c 콜백을 받아 Rocks 문서를 만든다(UiFramework `Text/Markdown/MarkdownDocument` — 공개, 시험 가능). 블록은 펼친 목록(연 순서)이고 각 블록이 부모 번호·깊이를 가진다.
- 입력 검사(`MarkdownDocument::Parse` 앞): 잘못된 UTF-8은 InvalidArgument(md4c는 byte를 그대로 넘긴다), 앞 BOM(U+FEFF)은 뗀다(md4c는 BOM을 모른다 — 첫 `# 제목`이 제목이 되게), 크기 상한 `MaxMarkdownBytes`(1 MiB, md4c `MD_SIZE`는 32 bit) 넘으면 InvalidArgument.
- 상한(이름 있는 상수 — 신뢰하지 않는 원문도 온다): 블록 수 `MaxMarkdownBlocks`(4096), 표 셀 수 `MaxMarkdownTableCells`(4096 — md4c는 열 128개까지 모든 행을 열 수만큼 채운다), 중첩 깊이 `MaxMarkdownDepth`(16). 넘으면: 블록·셀은 더 만들지 않고 경고 로그 한 번(문서 끝에 Muted 문단 "…"을 둔다 — 잘렸음을 보인다), 깊이는 그 이상 들여쓰기·막대가 늘지 않는다(블록은 만든다). 배치·그리기는 반복문이다(재귀 없음).
- 블록 종류(`MarkdownBlockKind`): Paragraph, Heading(수준 1–6), CodeBlock(언어 = `MD_BLOCK_CODE_DETAIL.lang` — info 첫 단어를 직접 자르지 않는다, 들여쓰기 코드는 없음, 지금은 색칠하지 않는다), Quote, List(순서 여부·시작 번호·구분자 `.`·`)`), ListItem(순서 목록이면 시작 + 순번, 작업 항목이면 체크 여부), ThematicBreak, Table(열 수·열 정렬 — 머리 줄 TH detail에서 모은다), TableRow(머리 줄 여부), TableCell(열 번호·정렬).
- 빽빽한(tight) 목록: md4c는 P만 생략하므로 LI 안에 "글 → 코드·표·하위 목록 → 다시 글"이 온다. 가장 안쪽 열린 블록이 ListItem인 상태에서 글이 오면 **암시 Paragraph**(빽빽함 표지 — 블록 간격 없음)를 열고, 자식 블록 진입이나 LI 종료 때 닫는다.
- 글자 블록(Paragraph·Heading·CodeBlock·TableCell)은 인라인 내용을 RichText 마크업 문자열로 가진다. **이스케이프는 한 곳**에서 한다: 모든 글 종류(NORMAL·CODE·풀이한 ENTITY·NULLCHAR·alt·속성 값)를 먼저 최종 UTF-8로 만들고, 마크업에 넣을 때만 `&` `<` `>` `"` → `&amp;` `&lt;` `&gt;` `&quot;`(그래서 `&lt;a id="x"&gt;`·`&lt;Bold&gt;`는 글자로 남는다 — RichText 태그를 주입할 수 없다).
  - 강조 EM → `<Italic>`, STRONG → `<Bold>`, 인라인 코드 → `<Code>`, 취소선 DEL → `<Strike>`(MarkdownView 스타일 집합이 단다). `Code` 스타일은 `italic = false`를 명시한다(기울인 코드 `*\`x\`*`에서 RichText의 "기울임 짝 없음" 경고가 나지 않게 — Mono에는 기울임 짝이 없다).
  - 링크 A → `<a href="…">`. 속성(href·title·src·코드 info)은 `MD_ATTRIBUTE` 조각(NORMAL·ENTITY·NULLCHAR — md4c.h 204–236)을 풀이한 값이다(백슬래시 이스케이프는 md4c가 이미 푼다). href는 넘기기 전에 percent-encoding한다(비ASCII·공백·`"`·`<`·`>`·`\`·`^`·`` ` ``·`{`·`|`·`}` → `%HH`, 이미 있는 `%HH`는 둔다 — md4c-html과 같다, 27.10절 정책이 문법으로 거른다). 빈 href(`[a]()`)는 링크를 만들지 않고 글자만 넣는다(RichText `<a>`는 대상 없으면 실패 경고). title은 쓰지 않는다(RichText 툴팁은 href — 27.7절. 앱이 원하면 후속). 자동 링크(URL·www·전자우편)는 md4c가 A로 준다(www는 `http://`, 전자우편은 `mailto:`가 붙는다 — md4c.c 4409행).
  - 이미지 IMG: alt는 IMG span 사이의 글이고 안쪽 span·중첩 이미지를 포함한다. IMG 깊이가 0보다 크면 span 마크업은 버리고 글만(BR·SOFTBR는 공백) 모아 평문 alt를 만든다(md4c-html 434–508행과 같다). IMG를 떠날 때 한 번 내보낸다:
    - src가 `icon:` 스킴이고 경로가 `VectorImageKey` 경로 문법(빈 것 아님, `[A-Za-z0-9_/.-]`, `/`로 시작·끝 않음, `..` 없음)이면 `<icon src="경로" alt="alt"/>`. 문법이 틀리면 경고 로그 + alt를 Muted로.
    - 그 밖의 src: 앱 그림 해석기(`MarkdownView::SetImageResolver` — `bool(StringView src, StringView alt, String& markup)`, 앱 데코레이터가 받을 마크업을 돌려준다 — 예 `<mdimage id="7"/>`)가 참이면 그 마크업, 아니면 alt를 Muted로 넣고 src마다 경고 한 번(텍스처 그림 기본 지원은 UW4u 이후).
  - 줄바꿈: soft break → 공백 하나(COLLAPSEWHITESPACE와 같이 연속 공백은 하나), hard break → `\n`(RichText 강제 줄바꿈). 코드 블록 글은 줄바꿈을 그대로 두고 md4c가 붙이는 끝 줄바꿈 하나는 뗀다(4737행). 탭은 탭 정지 `MarkdownTabSize`(4)로 공백 펼침(TextLayout에 탭 정지가 없다 — 코드·인라인 코드·문단 모두).
  - 엔티티: 숫자(`&#123;`·`&#x7B;` — md4c는 10진 1–7자리·16진 1–6자리만 엔티티로 넘긴다)는 code point로, 0·서로게이트·U+10FFFF 초과는 U+FFFD(CommonMark §2.5, md4c-html 197행과 같다). 이름은 `RocksMd4cLookupEntity`로(두 code point 엔티티 — 예 `&ngE;` — 도 낸다), 모르는 이름은 원문 글자 그대로. NULLCHAR는 U+FFFD.
  - 원문 HTML(28.1절 정책): 주석 숨김, `<br>` 강제 줄바꿈, 그 밖은 이스케이프한 글자.
- 제목은 GitHub식 조각 이름(slug — github-slugger 규칙)을 가진다: 유니코드 소문자(Core `SimpleCaseFold` — github-slugger의 `toLowerCase`와 다른 글자가 조금 있다: 끝 시그마 ς는 σ, 체로키 소문자는 대문자로 접힌다. Core에 소문자 표가 생기면 맞춘다), 유니코드 문장부호(P*)·기호(S*) 범주 글자 제거(Core `GetGeneralCategory` — 단 `-`·`_`는 남김), 공백은 `-`, 같은 이름이 또 나오면 `-1`, `-2`…(그 이름이 이미 있으면 다음 수로 건너뜀). `#조각` 링크는 percent-decode한 뒤 slug와 비교한다. 같은 base의 다음 접미사를 base마다 기억한다(같은 제목 수천 개도 후보를 처음부터 세지 않는다). 지원하지 않는 그림 경고는 src 16개까지(그 뒤는 한 번 알림).
- 접근 글자: 블록마다 마크업을 벗긴 글(아이콘은 alt)을 줄바꿈으로 잇는다.
- md4c가 지원하지 않는 GFM(알려진 차이 — 9.1절 후속 표): 각주 `[^1]`, 알림 `> [!NOTE]`, 이모지 short code. 순서 목록 `)` 구분자는 원문대로 `N)`로 보인다(GitHub HTML은 `N.` — Rocks는 원문을 보존한다).

### 28.3 배치 — `MarkdownView`

- `MarkdownView`(UiFramework Element, 컨테이너 — 앱은 자식을 직접 더하지 않는다)가 문서를 블록 Element로 만든다. 글자 블록마다 `RichText` 하나(자동 줄바꿈 — 폭은 배치 폭 − 들여쓰기), 목록 표지·장식(코드 바탕·인용 막대·구분선·표 선·순서 없는 표지 도형·작업 항목 체크 상자)은 `MarkdownView`가 직접 그린다(순서 목록 번호만 작은 `RichText`).
- 블록 RichText의 마크업은 `Text::FromValue`로 넣는다(원문은 `SetMarkdown`에서 이미 번역을 거쳤다 — 두 번 번역하지 않는다). 제목 크기는 `<H1>` 태그가 아니라 블록 RichText의 기본 `TextStyle`(크기·굵게)로 준다(빈 줄·기준선이 제목 글꼴을 따른다 — 27.5절).
- 세로 흐름: 블록 사이 간격 `MarkdownStyle::blockSpacing`(8), 제목 위 간격 `headingSpacing`(12), 목록 항목 사이 `itemSpacing`(4), 빽빽한 항목 안 블록 사이 0. 빽빽한 목록은 앞 문단·제목과도 `itemSpacing`으로 붙지만, 바탕이나 선이 있는 블록(표·코드·구분선) 뒤에서는 `blockSpacing`이다. 값·글꼴 비율·색은 `MarkdownStyle`(앱 스타일 키 `"Markdown"` — 20.11절 방식, 없으면 내장 기본값).
- 제목: 굵게 + 크기 비율 2.0·1.5·1.25·1.0·0.875·0.85(GitHub 기본), H1·H2는 아래 1 px 구분선(White25).
- 코드 블록: 바탕 `Input` 슬롯, 안쪽 여백 8, 글자는 `Mono`, 자동 줄바꿈(가로 스크롤 대신 — 숨는 글이 없다. 폭보다 긴 토큰은 RichText 규칙대로 클러스터에서 나눈다). 인라인 코드는 RichText `Code` 스타일.
- 인용: 들여쓰기 12, 왼쪽 막대 3 px(White25), 글자색 `Foreground` 슬롯(본문 기본색과 구별되는 UE 보조 글자 — 개정 1의 `White75`는 없는 슬롯). 중첩은 들여쓰기·막대가 쌓인다(깊이 상한까지).
- 목록: 표지 열 폭은 목록마다 그 목록 표지들의 최대 폭 + 간격 6(순서 목록 `100.`·9자리 시작 번호도 들어간다). 순서 없는 표지는 깊이마다 채운 원·빈 원·채운 사각(GitHub disc·circle·square — 글리프 대신 도형으로 그린다, 글꼴에 `◦`·`▪`가 없을 수 있다). 작업 항목은 표지 대신 체크 상자(1 px 테두리 + 체크면 `CoreWidgets/CheckBox/Check` 아이콘, 읽기 전용 — GitHub처럼 bullet을 숨긴다). 표지는 항목 첫 글자 블록의 첫 줄 기준선에 맞춘다(첫 블록이 코드면 코드 첫 줄).
- 구분선: 1 px(White25), 위아래 간격은 블록 간격.
- 표: CSS auto 열 폭 — 열마다 최소 폭(셀을 단어 정책 `TextWrapPolicy::Word`·폭 1로 잰 폭 최댓값 — 가장 긴 단어)과 최대 폭(줄바꿈 없는 폭 최댓값)을 재서, 배치 폭이 최대 합 이상이면 최대, 최소 합 이상이면 남는 폭을 (최대 − 최소) 비례로 나누고, 최소 합보다 좁으면 최소로 두고 표 오른쪽이 넘친다(뷰 경계에서 잘린다 — 가로 스크롤은 후속). 셀 안쪽 여백 6·4, 머리 줄 굵게·바탕 `Header` 슬롯, 선 1 px(White25), 정렬은 열 정렬(없으면 왼쪽). md4c는 셀을 열 수에 맞춰 채우고 넘치는 셀은 버린다(4594–4600행), 붙은 `||`는 빈 셀이 아니다(4595행 — GFM과 다를 수 있음, 시험으로 고정).
- 측정은 레이블을 바꾸지 않는다(개정 3 — `TextLabel::MeasureText`·`RichText::MeasureText`: 임시 배치 모델로 잰다. `MeasureForWidth`로 여러 폭을 재면 레이블 줄이 바뀌어 원하는 크기 무효화가 배치마다 되풀이된다). 블록 RichText의 실제 줄은 배치(`ArrangeIfNeeded`)가 한 번 나눈다. 표지 기준선은 배치 때 기록한 글 원점(로컬)으로 잰다(창 좌표 차이는 배율이 곱해져 있다).
- 원하는 크기: `ComputeDesiredSize`는 마지막으로 배치한 폭 기준의 높이(TextLabel 규칙 — 처음에는 줄바꿈 없는 크기), `MeasureForWidth(width)`는 그 폭으로 블록을 줄바꿈한 높이다. 그래서 `GetDesiredSize`만 보는 세로 `ScrollView` 안에서도 다음 배치부터 줄바꿈 높이가 스크롤 범위가 된다(배치 폭이 바뀌면 `InvalidateLayout`). RichText도 `MeasureForWidth`를 레이블에 넘기도록 더한다(27.5절 보강).

### 28.4 API

- `MarkdownView(Allocator&, SharedPtr<TextShaper>)`, `Initialize(const TextStyle&)`(기본 글꼴·색), `SetMarkdown(const Text&)`(원문 — `Element::ResolveDisplayText`로 그 창의 언어로 푼다, 언어가 바뀌면 다시 풀어 글자가 바뀌었을 때만 다시 만든다(Localization 9.2b절), 입력 검사·파싱·블록 Element를 모두 새로 만든 뒤 바꿔 끼운다 — 실패하면 앞 문서·화면을 그대로 둔다), `GetMarkdown`, `Refresh()`, `Document()`(마지막 문서 — 시험·진단).
- `SetTextStyle(const TextStyle&)`(기본 글꼴·색을 바꾸고 다시 만든다), `SetStyle(const MarkdownStyle&)`(제목 비율·인용 글자색이 바뀌면 블록을 다시 만든다 — 앱 스타일 "Markdown"이 바뀔 때도 Prepass의 `ApplyStyles`에서 같다), `AddDecorator`(블록 RichText마다 단다 — `mdimage` 등 앱 객체), `SetImageResolver`, `SetOnLinkClicked`(RichText와 같은 모양 — 참이면 처리), `SetSelectable`·`SetPlatform`(블록마다 같은 값 — 28.6절).
- `SetMarkdown`은 앞 원문과 같은 앞쪽 블록의 요소를 그대로 둔다. 뒤에 덧붙이며 부르면(흘러오는 답) 고른 글과 초점이 남고, 바뀐 블록만 다시 만든다. 스타일이나 데코레이터가 바뀐 뒤에는 모두 다시 만든다.
- `SetCopiesCode(bool)`: 코드 블록마다 오른쪽 위에 내용을 복사하는 단추를 둔다. 플랫폼에 클립보드가 있어야 한다.
- `MarkdownStyle`의 `lineHeightScale`(글줄 간격의 배수), `codeRadius`(코드 바탕의 모서리), `tableRows`(칸의 선 대신 줄마다 바탕. 줄들이 한 덩어리로 보이게 첫 줄의 위와 마지막 줄의 아래 모서리만 둥글다. `tableRow`·`tableRowRadius`·`tableRowGap`이 모양을 정하고 표는 줄 끝까지 넓힌다). 기본값은 앞의 모양 그대로다.
- `SetTableFooter(TableFooter&&)`: 표마다 그 아래에 앱의 요소를 둔다(예: 표가 가리키는 것을 한꺼번에 고르는 단추). 표 안 링크의 주소를 적힌 순서로 주고, 빈 포인터를 받으면 두지 않는다. 표와는 `itemSpacing`만큼 떨어지고 뒤 블록을 민다. 글이 덧붙어 표에 줄이 늘면 그 표의 것만 다시 만든다. 주소는 `MarkdownDocument::Links()`에 있다.
- 시험 접근: `TableFooterElement(i)`, `BlockCount()`, `BlockKind(i)`, `BlockElement(i)`(그 블록의 RichText — 없으면 빈 포인터), `BlockBounds(i)`, `MarkerBounds(i)`, `HeadingSlug(i)`, `Document()`(Initialize 전 null). `ScrollToHeading(slug)`는 `#조각` 링크와 같다.
- 뷰는 자기 경계로 잘라 그린다(넘친 표 — `SetClipToBounds`). 블록 마크업 Text 상한은 16 MiB다(이스케이프로 원문보다 커진다 — Text 기본 1 MiB). 원문을 바꿀 때 새 블록을 모두 붙인 뒤 앞 블록을 뗀다(붙이다 실패하면 새로 붙인 것만 뗀다).

### 28.4a 구문 색, 문장 안 코드, 표(2026-12-31)

- `SetCodeColorizer(MarkdownCodeColorizer)`: 코드 블록을 만들 때 `(언어, 코드, 색 구간 out)`으로 부른다. 돌려준 구간을 `RichText::SetColorRanges`로 입힌다. UiFramework는 언어를 모른다. 토큰기는 ToolElements에 있고(53.13.3a절) 쓰는 쪽이 잇는다. 정하지 않았거나 구간이 비면 지금처럼 한 색이다. 마크다운이 흘러오는 동안 바뀐 블록만 다시 부른다.
- 언어가 없는 코드 블록에는 부르지 않는다. 색을 못 만들면 경고를 남기고 한 색으로 보인다.
- 문장 안 코드(`` ` ``)는 27.8c절의 둥근 바탕이다. `MarkdownStyle`의 `inlineCode`(바탕)·`inlineCodeRadius`·`inlineCodeText`(글자색, 없으면 둘레 글의 색)로 정한다.
- 표의 머리 칸은 `tableHeaderBold`(기본 참)와 `tableHeaderText`(없으면 본문의 색)로 정하고, 나머지 칸의 색은 `tableText`(없으면 본문의 색)로 정한다. Assistant는 UE처럼 굵지 않은 회색을 쓴다. 이미 있는 `tableHeader`는 머리 줄의 바탕이다.
- 글은 모두 `centersLines`(27.5a절)다. 글머리표와 체크 상자는 첫 줄의 글자 가운데에 맞춘다.
- 표 아래 요소(`SetTableFooter`)와 다음 블록 사이에도 블록 간격을 둔다.

### 28.5 링크

- 블록 RichText의 링크 클릭은 `MarkdownView`의 콜백이 먼저 받는다(참이면 끝).
- href가 `#조각`이면 percent-decode해 같은 문서의 제목 slug를 찾아 그 제목을 보이게 한다(조상 `ScrollView::ScrollIntoView` — Start 정렬, 키보드 초점은 옮기지 않는다). 못 찾으면 경고 로그를 남기고 처리한 것으로 끝낸다(LinkService의 NoScheme 경고가 겹치지 않게).
- 그 밖은 RichText 규칙대로 `LinkService`로 연다(27.10절 — 정책은 서비스가 판정, 상대 경로는 `NoScheme`으로 거부되고 경고).
- 링크 툴팁·키보드 초점·hover는 블록 RichText 그대로다. Tab은 블록 순서대로 링크를 돈다.

### 28.6 선택

- `SetSelectable(true)`면 블록 RichText마다 선택·복사가 켜진다(27.8절 — 블록 안에서 끌기·두 번·세 번 누름, Ctrl+A는 그 블록 전체). 선택 가능한 RichText는 Tab 정지라(27.8절) 문단 수백 개가 Tab에 걸리므로, RichText에 `SetSelectionTabStop(bool)`(기본 참 — 끄면 누름으로만 초점을 얻고 Tab 수집에서는 빠진다, 링크 초점 자식은 그대로)을 더하고 MarkdownView는 끈다. 블록을 건너는 선택(문서 전체 끌기·Ctrl+A로 전부 복사)은 UW4m 후속(블록 사이 선택 좌표·복사 평문 규칙 — 9.1절 후속 표).

### 28.7 Widget 층

- `MarkdownWidget`(UiWidget — UE에 없음): 속성 text(`Text`), selectable, 기본 글꼴 크기(fontSize — 살아 있는 요소는 `MarkdownView::SetTextStyle`로 다시 만든다). 이벤트 `linkClicked`는 RichTextBlockWidget과 같이 위젯 이벤트 결정 뒤(27.11절).

### 28.8 갤러리·self-test

- Text 탭 "MARKDOWN" 묶음: 한 견본 문서에 제목 H1–H3, 강조·굵게·취소선·인라인 코드, 코드 블록(탭 포함), 중첩 목록(순서·순서 없음, 빽빽·느슨), 작업 목록, 인용(중첩), 표(정렬 세 가지), 구분선, https 링크, `#조각` 링크, `icon:` 이미지, 모르는 그림(대체 글), 엔티티(`&copy;`), HTML 주석·`<br>`를 담는다. 견본은 높이 제한 ScrollView 안이다.
- self-test(16.8절 표, 220–229 다음): 230 블록 종류·수(문서 모델), 231 표 열 정렬·머리 줄, 232 `#조각` 링크 → 제목이 보이는 자리로 스크롤, 233 코드 블록 바탕 상자, 234 작업 목록 체크 상자 자리, 235 ScrollView 안 줄바꿈 높이(스크롤 범위가 줄바꿈 높이).

### 28.9 시험

- 문서 모델: 각 블록 종류, 중첩 목록·인용 부모, 느슨한·빽빽한 목록(빽빽 항목의 글 → 코드 → 글), 순서 목록 시작 번호(0·999999999)·`)` 구분자, 작업 항목 체크(순서 목록 포함), 표 정렬·머리 줄·셀 부족·초과·`||`·코드 span 속 `\|`·열 129개 억제 경고, 코드 블록 언어(lang)·끝 줄바꿈·탭, 이스케이프·주입(`&lt;Bold&gt;`·`&lt;a id=…&gt;`·`&lt;icon …/&gt;`가 글자), 엔티티(이름·두 code point·숫자·0·D800·110000 → U+FFFD·8자리는 글자·모르는 이름), 속성 안 엔티티·백슬래시(href·title·src), soft·hard break·연속 공백, 자동 링크(URL·www·전자우편), HTML(주석 숨김·`<br>`·그 밖 글자), 이미지(`icon:`·잘못된 경로·다른 그림 대체 글·해석기·alt 안 강조·중첩 이미지·줄바꿈·링크 속 이미지), 빈 href, 비ASCII·공백 href percent-encoding, slug(대문자 비ASCII·`·`·이모지·중복·접미사 충돌), BOM·CRLF, 빈 문서, 잘못된 UTF-8, 크기·블록·셀·깊이 상한, 기울인 인라인 코드 경고 없음, 콜백 음수 중단의 오류 전달, 할당 실패 카운트다운(OutOfMemory·앞 문서 유지·`LibraryHeapLiveBlocks` 누수 0).
- 배치: 블록 간격, 들여쓰기(인용·목록 깊이·상한), 표 열 폭(최대·비례·최소·넘침), `MeasureForWidth` 줄바꿈 높이, ScrollView 안 높이, 표지 폭·기준선, 코드 바탕·인용 막대·구분선·표지 도형 그리기 상자, 긴 토큰 줄바꿈.
- 링크: 콜백 우선, `#조각` 스크롤·percent-decode·못 찾음, 서비스로 열기. 선택: Tab 정지 끔.

### 28.10 파일

- ThirdParty `Engine/Source/ThirdParty/Md4c/`(28.1절).
- UiFramework `Public/UiFramework/Text/Markdown/`: `MarkdownDocument.h`, `MarkdownBlock.h`, `MarkdownBlockKind.h`, `MarkdownAlignment.h`, `MarkdownView.h`. UiCore `Styles/MarkdownStyle.h`(앱 스타일 키 "Markdown"). `Private/Text/Markdown/`에 같은 이름 cpp와 `RocksMd4c.h`(glue 선언), `Md4cHooks.cpp`(할당 hook), `MarkdownTestAccess.h`(할당 실패 카운트다운), `MarkdownParse.cpp`(md4c 콜백 → 문서), `MarkdownInline.cpp`(글·엔티티·속성·이스케이프·percent-encoding·slug), `MarkdownLayout.cpp`(배치·그리기).
- UiWidget `Text/MarkdownWidget.h/.cpp`. UiDemo `Gallery/Markdown/MarkdownSection.h/.cpp`.

### 28.11 단계

- **UW4m1 반입·문서 모델**: md4c 반입(ThirdParty.json·glue·hook·시험 카운트다운), `MarkdownDocument`(콜백 → 블록·마크업·엔티티·속성·slug·상한), 시험.
- **UW4m2 MarkdownView**: 배치·장식 그리기·스타일, RichText `MeasureForWidth`·`SetSelectionTabStop`, 링크(`#조각` 스크롤), 그림 해석기, 선택 전달, 갤러리 묶음, self-test 230–235.
- **UW4m3 Widget**: `MarkdownWidget`, 시험.
- 진행(2026-12-02): UW4m1 2e991af27(md4c 0.5.2 반입·`MarkdownDocument`·인라인 처리·할당 hook과 시험 주입 `Md4cFaults.h`, 정책 예외: md4c.h의 쓰지 않는 Windows 분기·`Md4cFaults.h` export), UW4m2(이 커밋 — `MarkdownView`·`MarkdownStyle`(UiCore 스타일 "Markdown")·`Element::IsTabStop`·RichText `MeasureForWidth`·`SetSelectionTabStop`, 갤러리 MARKDOWN 견본, self-test 230–235), UW4m3(이 커밋 — `MarkdownWidget`(text·fontSize·selectable, 안정 ID 등록), `MarkdownView::SetTextStyle`). UW4m 리뷰 반영(이 커밋 — 개정 3, 방향 탐색도 `IsTabStop`을 본다, 회귀 시험: 배율 2 표지·측정 뒤 줄 유지·표 비례·넘침·깊이 상한·긴 낱말·조각 percent 풀이·LinkService·크기·셀 상한·할당 실패).
- 리뷰어 한 명이 UW4m 끝에 교차 검증한다. 사람 확인(견본 모양 — 제목 크기·코드 바탕·표 선·표지 도형)은 끝에 모아서 묻는다.
