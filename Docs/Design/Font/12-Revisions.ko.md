## 12. 다른 문서 개정·범위 밖·개정 이력

### 12.1 다른 문서 개정

개정 1에서 반영한 것:

| 문서 | 바꾼 곳 | 내용 |
|---|---|---|
| [UI 툴킷](../UiToolkit/README.ko.md) | 2절 모듈 표 TextLayout 행, 3.12절 표 앞, UT2 행, UD3 | TextLayout의 라이브러리 의존을 ClientOnly `TextLayoutBackend`로 옮김, 글꼴 상세의 소유 문서, 글꼴 단계 연결, UD3 버전 문구에 FD14(사용자 결정으로 확정) 연결 |
| [컴포넌트 목록](../ComponentCatalog/04-Prerequisites.ko.md) | CR18 행 | 선행 문서를 이 문서 7.3절로, 단계 FT5·FT7 |
| [머티리얼](../MaterialSystem/README.ko.md) | 파라미터 종류 "font — 후속" 행 | `FontSampleParameter`, 노드 단계 FT7 |
| [압축](../Compression.ko.md) | 13절 "WOFF2 글꼴 importer는 글꼴 모듈의 몫" | FD10·FT8 연결 |
| [렌더 기반](../RenderBase/README.ko.md) | "UI 글꼴" 행 | 7.5절 내장 UI 글꼴 연결 |

해당 단계 착수 전에 고칠 것(그 문서 소유 세션이 반영):

| 문서 | 바꿀 곳 | 내용 | 막는 단계 |
|---|---|---|---|
| [에셋 시스템](../AssetSystem/README.ko.md) 3장 | 모듈 의존 그래프 | `Font`·`FontTools`·`TextLayoutBackend` 행 | FT3 |
| 에셋 시스템 5·10·11장 | 패키지 형식·쿠커·로더 | 지연 bulk entry와 범위 읽기 handle(FP1), 타깃별 payload 제외·빈 `BulkDataRef`(FP6) | FT3·FT4 |
| 에셋 시스템 4장 | 마운트 | `/Engine` 마운트(FP7) | FT7 |
| [빌드 타깃](../BuildTargets/README.ko.md) 3.1절 | "Server 기능 축소" 문단 | 글꼴(`TextLayoutBackend` ClientOnly, 서버 쿠킹 글리프 제외)을 오디오와 나란히 적음 | FT2 |
| [전체 계획](../EngineImplementationPlan.ko.md) 9.6절 | 내장 자원 | 내장 UI 글꼴은 에셋을 거치지 않는 원본 byte 등록(7.5절, FD6 예외) | FT7 |

### 12.2 범위 밖

- 변수 글꼴(variable font) 축 지정·명명 인스턴스 선택, COLRv1·OT-SVG 컬러 글꼴: UE도 지원하지 않는다(1.9절). 요구가 생기면 FreeType `FT_Set_Var_*`·`FT_Get_Color_Glyph_Paint`로 후속 개정한다.
- OS 설치 글꼴 열거·시스템 fallback(플랫폼 글꼴 API): UE 런타임도 쓰지 않는다.
- Canvas 자체 설계(7.2절은 계약만).
- 지역화 글꼴 패키지(UE `FontFace.cpp` 370–377행 — 지역화 패키지 경로를 따르는 쿠킹 파일 이름): Rocks 지역화 에셋 체계가 정해질 때 그 설계에서 다룬다.
- 글꼴 서브셋 생성(쿠킹 때 쓰는 글리프만 남기기): UE에 없다. 필요하면 HarfBuzz subset으로 후속.

### 12.3 개정 이력

- **개정 1(2026-11-24, 초안).** 사용자 지시로 작성. UE 5.8.4 소스(FontFace·Font·CompositeFont·SlateFontInfo·FontCache·FontCacheCompositeFont·SlateTextShaper·SlateFontRenderer·FontImportOptions·임포트 팩토리·TTFontImport·TextRenderComponent·CanvasItem·머티리얼 글꼴 표현식·SlateRHIRendererModule·서드파티 Build.cs)를 대조했다. 사용자 확인으로 FT1(서드파티 도입)은 고정 순서와 무관하게 지금 착수한다. 초안 뒤 서브에이전트 1개로 교차 검증하고 반영했다: 필수 16건(FontInfo 기본값 `All`·크기 단위 96 DPI 포인트, hinting 플래그 표, 조합 탐색 순서(작은 구간 우선·보조 하나만·속성 best match·U+FFFD 재탐색·grapheme 단위), Auto shaping 판정, `_Font` 이름, LazyLoad 기본 동기 표 정리, 서버 분리를 타깃 매크로에서 ClientOnly backend로(BD2·BD3·BD25), CVar 이름 snake_case, `hb-icu.cc` 별도 번역 단위, 할당 hook 한계, 미리 굽기 페이지를 별도 패키지로(FD18), 미리 굽기 시점을 임포트로·문자 파일을 임포트 입력으로, FT1 완료 조건(Linux·서버 검사 시점), 내장 UI 글꼴 FD6 예외)과 권장·참고 다수(SDF 자리표시·spread·MTSDF, 컬러 strike, atlas 밖 글리프·flush 기본값, 자간 예외, 거리장 CVar 기본값, 거리장 alpha 강제값, 페이지 채널, msdfgen 하한 1.12·FreeType 윤곽 연결·STL 예외, ICU 빌드 정의·stubdata·데이터 위치·전역 상태, 서버 ICU 제외, 서버 쿠킹 빈 참조, geometry를 로딩 방식에 따름, 결정성 범위, UE 덤프 미사용, 다른 문서 개정 목록 보강). 결정 FD1–FD19(FD9·FD14는 사용자 확인 뒤 확정 — 2026-11-24), 단계 FT1–FT8, 선행 FP1–FP7, 시험 FV1–FV17.
- **개정 2(2026-12-08).** 6.3절 5항: fallback typeface에 글리프가 없어도 `fallback` ≥ LastResort이면 마지막 fallback을 본다(UE `SlateFontRenderer.cpp` 390–403행). 구현이 fallback typeface에서 멈춰 도구 글꼴의 이모지가 마지막 수단에 닿지 않던 차이를 고친다(UiToolkit 33.14절 CJK 대체 글꼴과 함께). 6.4절: 비트맵 strike 글꼴의 shaping advance·kerning에 strike 배율을 곱한다(UE `FontCacheFreeType.cpp` 817–823·878–885행 — 이모지가 strike 크기 advance로 넓게 벌어지던 것). HarfBuzz offset은 곱하지 않는다(UE와 같다). 6.2절 표: 비트맵 strike face는 load 플래그를 `TARGET_NORMAL`로 고정한다(UE와 다름 — LIGHT·NO_HINTING 빠른 advance 경로가 틀린 값을 준다, 리뷰 반영).
- **개정 3(2026-12-24).** 거리장 글자 `e`의 홈이 윤곽의 자기 교차 때문임을 확인하고, UE의 윤곽 풀기에 대응하는 단계 FT2f를 더했다(6.8절·10장). 구현은 하지 않았다.
- **개정 4(2026-12-29).** FT3 세부 설계(13장, FD20–FD27)를 더하고 교차 검증을 반영했다. 지연 bulk(FP1)는 sidecar로 이미 있다. face 번호와 face cache, 처음 쓸 때 열기, 스트림 오류 검사, 소스를 먼저 닫는 종료 순서를 정했다. 4.4절의 LazyLoad 압축 허용을 바로잡고, 6.3절의 고르는 규칙이 UE와 다른 것을 FT3a가 고치기로 했다. 구현은 하지 않았다.
- **개정 5(2026-12-29).** FT3c에서 둘을 바꿨다. 잘못된 글꼴의 저장을 막지 않고 쿠킹과 실행이 거부한다(FD28). 보조 typeface는 struct 배열이 아니라 Font 안의 객체다(FD29). 4.3.1절과 13장에 반영했다.
- **개정 6(2026-12-30).** 거리장 geometry를 쿠킹하지 않기로 했다. 자기 교차 풀기를 자체 함수로 만들어 실행 중에 부르므로 저장할 까닭이 없다(14.8절). 독립 설계와 반례 검증을 반영해 정수 좌표, 가로 길이 검사를 버렸다. 관련된 2·4·5·6·9·10·11장을 고쳤다.
- **개정 7(2026-12-30).** FT7 세부 설계(15장)를 더하고 교차 검증을 반영했다. ICU 자료는 낱개 파일이 아니라 엔진 에셋으로 배포한다. 엔진 글꼴 설정은 `SoftObjectRef<Font>`가 아니라 패키지 경로 문자열이다. 프로젝트의 기본 글꼴은 바탕 조합이 아니라 위젯이 고른 글꼴과 같은 길로 푼다. 제품에 라이선스 원문을 넣는 단계를 더했다. 7.5절과 8.3–8.5절을 고쳤다. 구현은 하지 않았다.
- **개정 8(2026-12-30).** FT7a–FT7d를 구현했다. FT7d는 리뷰에서 둘을 바꿨다. 헤더 라이브러리(VulkanHeaders)도 모듈이므로 고지 대상에 넣고, 순서는 폴더 이름이 아니라 고지 파일에 적는 이름을 따른다. 15.8–15.9절과 8.4절을 고쳤다. 엔진 글꼴 에셋은 새 Commandlet을 빌드한 뒤에 쓴다.
- **개정 9(2026-12-30).** 엔진 글꼴과 갤러리 글꼴 에셋을 만들어 저장소에 넣고 화면으로 확인했다. UiDemo의 거리장 글자에서 `R`·`e` 획의 홈이 없어져 FT2f·FT4f의 완료 조건을 채웠다. 그래서 픽셀 기준 그림 셋(`DistanceFieldModes`, `DistanceFieldTransforms`, `BitmapBesideDistanceField`)을 새로 썼다. 나머지 열두 장은 그대로다.
- **개정 10(2026-12-30).** FT5 세부 설계(16장)를 더하고 독립 설계, 반례, 사실 확인의 세 검증을 반영했다. 마스크는 R이 아니라 A 채널이다. 글자의 폭과 위치, 페이지 크기, 거리장 반경을 에셋에 더했다. 굽기 설정은 임포트 기록에만 둔다. 거리장은 공용 함수로 재고 정한 반경으로 나눈다. 4.3절, 5.2절, 7장, 9–11장을 맞췄다. 구현은 하지 않았다.
- **개정 11(2026-12-31).** FT5a–FT5d를 구현했다(16장). 시험과 명령으로 확인했고, 구운 페이지를 화면에 그리는 곳은 아직 없다.
- **개정 12(2026-12-31).** 글꼴 편집기의 세부 설계(17장)를 더하고 독립 설계, 반례, 사실 확인의 세 검증을 반영했다. 유니코드 블록 표는 TextLayout이 아니라 Core에 둔다. 4장, 5.5절, 10.2절, 11장을 맞췄다. 편집기는 아직 구현하지 않았다.
- **개정 13(2027-01-01).** 글꼴 편집기를 구현했다(17장 개정 8, UT4f1–UT4f7). 문법 검사만 했고 빌드·시험·화면 확인은 남았다. 비트맵만 가진 글꼴이 strike보다 큰 크기에서 작게 그려지던 것을 고쳤다(6장).
- **개정 14(2027-01-01).** `TextRenderComponent`의 세부 설계(18장, FD48–FD55)를 더하고 독립 설계, 반례, 사실 확인의 세 검증을 반영했다. 머티리얼은 슬롯 0 하나에만 저장한다. 줄 높이는 글의 내용과 상관없이 같다. 언어는 구독하지 않고 매 프레임 묻는다. 7.3절, 11장과 컴포넌트 목록, 엔진 셰이더의 낡은 줄을 맞췄다. 글자 배치(TX1)를 Font 모듈에 구현하고 편집기의 `PrebakedTextLine`을 없앴다.
- **개정 15(2027-01-01).** 월드 글자 컴포넌트의 TX1(글 배치)과 TX2(모듈 `WorldText`, 컴포넌트와 Actor, 글꼴 읽기, 읽기 전의 경계)를 썼다. 빌드와 시험은 남았다. `Font`를 Sparks 타입으로 열었다(`SetFont`). 미리 구운 글꼴을 읽는 판단은 `ReadPrebakedFontMetrics` 하나로 모았다. 레벨 저장은 `AssetBoundsData`로 글꼴의 문자 표를 받아 상자를 셈한다([월드 스트리밍](../WorldStreaming/README.ko.md) 2.5.1절).
- **개정 16(2027-01-01).** 월드 글자의 페이지 머티리얼을 나눠 주는 TX3a를 썼다(18.5절). 런타임 머티리얼 저장소에 글꼴 페이지 값(`SetFontPage`)을 두고, `TextRenderSubsystem`이 (부모 머티리얼, 페이지 텍스처)마다 머티리얼 하나를 나눠 준다. 글꼴의 판은 열쇠에서 뺐다. 글꼴 파라미터를 정하는 목록 함수 대신 파라미터 테이블의 `isFont`를 읽는다. 화면에 페이지가 보이는 것은 그 표시가 든 머티리얼 노드를 합친 뒤의 TX3b다. 빌드와 시험은 남았다.
- **개정 17(2027-01-01).** 월드 글자의 편집기 몫(TX4의 18.9절)을 썼다. 그릴 수 없는 글꼴을 고르면 Details의 글꼴 칸 아래에 까닭을 보이고, 클래스 아이콘과 뷰포트 아이콘을 더했다. 컴포넌트에 `FontState()`를, 에디터 빌드의 `TextRenderSubsystem`에 그 상태의 알림을 두었다. 빌드와 시험은 남았다.
- **개정 18(2027-01-01).** 월드 글자의 기본 글꼴을 `/Engine/Fonts/RobotoDistanceField`로 정하고 엔진의 필수 목록에 넣었다. 글자 Actor는 컴포넌트를 선언 subobject로 가지므로, 그 기본값이 null이 아닌 Soft 참조를 담도록 먼저 엔진을 고쳤다([AssetSystem 5.8절](../AssetSystem/05.8-DeclaredSubobjects.ko.md) 4). 필수 목록이 바뀌어 쿠킹 루트마다 다시 쿠킹한다. 빌드와 시험은 남았다.
- **개정 19(2027-01-01).** 머티리얼의 글꼴 노드가 트렁크에 들어와 TX3b를 썼다(18.5절). 런타임 머티리얼의 렌더 쪽 사본이 글꼴 페이지를 이름이나 키로 짚은 값이 없는 글꼴 파라미터 모두에 넣고, `AppliedValue`도 그 값을 준다. 글자 머티리얼 `M_TextOpaque`·`M_TextTranslucent`의 소스를 쓰고, 머티리얼을 정하지 않은 글자는 `M_TextOpaque`로 그리게 했다(18.8절). 에셋 임포트, 빌드, 시험은 남았다.
