## 13. FT3 세부 설계

상태: 확정(2026-12-29, 개정 4 — 사실 확인·반례·독립 설계 교차 검증을 반영했다. 13.10절). FT3a–FT3f를 모두 구현했다(FT3e는 UiToolkit 53.21절, FT3f는 13.5절). 빌드와 시험 실행은 FT3 묶음을 병합할 때 한 번에 한다. 4장의 에셋 필드는 그대로 두고, 지금 코드(TextLayout FT2, 에셋 시스템 20.6·22절)에 맞춰 로딩과 연결을 정한다.

### 13.1 지금 상태

| 항목 | 지금 | FT3에 주는 뜻 |
|---|---|---|
| 지연 bulk(FP1) | sidecar로 있다. `AssetManager::OpenStreamedBulk`가 lease **자기 패키지**의 sidecar bulk를 열고 `StreamedBulk::Read`가 범위를 읽는다. sidecar는 압축하지 않는다(codec None만) | LazyLoad·Stream을 막던 조건이 풀렸다. face마다 자기 패키지의 lease가 필요하다(13.6절) |
| 읽기 | 비동기뿐이다. 읽은 byte는 sidecar 파일 시작부터 센 해시 블록(쓰는 쪽 기본 64 KiB, 읽는 쪽은 4 KiB–1 MiB) 단위로 넓혀 검증한다 | 동기인 FreeType 콜백과 이을 다리가 필요하고, cache는 해시 블록 경계에 맞춰야 한다(13.4절) |
| 손잡이 수명 | lease를 반납해도 산다. 그러나 AssetManager를 부술 때 하나라도 남으면 `platform::Fatal`이다 | 먼저 닫는 절차가 필요하다(13.6절) |
| Tryout | 쿠킹된 패키지를 읽는다(에셋 시스템 22.3절). 게임 UI는 에디터 셸의 `FontText`를 함께 쓴다 | 읽는 방법은 실행 종류가 아니라 패키지로 정한다. 셸의 글꼴 서비스가 Tryout의 AssetManager보다 오래 산다 |
| face 열기 | 조합 글꼴을 만들 때 모든 face를 연다. 하나라도 실패하면 조합 전체가 실패한다. face는 조합 글꼴마다 따로 연다 | LazyLoad의 뜻이 없다. face cache를 따로 둔다(13.3절) |
| face 참조 | 글리프 cache 키, 거리장 작업, 레이블의 `PaintGlyphSource::face`가 모두 날 포인터다. cache 전체 비움(`RequestFlush`·`AdvanceFrame`)을 부르는 호스트가 없다 | 글꼴을 바꾸면 해제된 face를 가리킨다. 번호로 바꾸고 비움을 잇는다(13.3절) |
| UI의 글꼴 | `FontText` 하나가 조합 글꼴 하나를 쓰고 `FontStyle`은 `Typeface` 열거형으로만 고른다 | 조합 글꼴이 여럿이어야 한다(13.7절) |

### 13.2 나누기

| 단계 | 내용 | 끝나는 조건 |
|---|---|---|
| FT3a | TextLayout·UiWindowHost: face 번호와 face cache, 처음 쓸 때 열기, UE와 다른 속성 비교 고침, cache 비움을 호스트에 잇기 | 13.8절 A. 도구 글꼴의 측정과 스냅샷은 고르는 규칙이 바뀐 글자 말고는 그대로다(아래) |
| FT3b | TextLayout: `FontFaceSource`, 상태, FreeType 스트림 열기와 오류 검사 | 13.8절 B |
| FT3c | `Font` 모듈: 열거형 미러, `FontFace`·`Font`, 저장 기술, 검사 | FV8 |
| FT3d | 에셋 → TextLayout: face 공급자, Resolve, 로딩 방식 셋, 종료 순서 | FV9(동기)·FV10 |
| FT3e | UI가 글꼴 에셋을 가리킨다(`FontStyle`·run마다 다른 조합 글꼴·Widget 필드) | 13.7절. 세부는 UiToolkit 문서에 먼저 쓴다 |
| FT3f | 비동기 LazyLoad | FV9(비동기) |

FT3a를 먼저 하는 까닭: 에셋이 들어오면 글꼴이 실행 중에 바뀌는데, 지금은 바꾸는 길이 안전하지 않다. 쿠킹 처리기는 FT4다.

FT3a에서 바뀌는 글자: 이름이 맞는 face에 없는 글자는 UE처럼 기본 typeface의 첫 face를 먼저 본다. 도구 글꼴에서는 Mono에 없는 247자(₩·● 등)가 DroidSansFallback이 아니라 Roboto Regular로 나온다. FT3d의 쿠킹 경로 시험은 `PackageWriter`로 만든 패키지와 sidecar를 쓴다.

### 13.3 face 번호와 face cache(FT3a)

- **`FontFaceId`** 는 칸 번호와 세대다(0 = 없음). 글리프 cache 키, 거리장 작업, `PaintGlyphSource`, 셰이핑 결과가 포인터 대신 이것을 든다. 칸을 다시 쓰면 세대가 오르므로 옛 번호는 찾지 못할 뿐 다른 face로 읽히지 않는다. 못 찾은 글리프는 그리지 않는다(다시 셰이핑하면 바뀐다).
- **`FontFaceCache`**(TextLayout)는 `FontFaceDesc` → face다. backend와 연 face를 소유하고, `FontText` 하나가 cache 하나를 둔다. 조합 글꼴이 여럿이어도 기술이 같으면 face와 글리프를 함께 쓴다(6.2절이 FT3에 맡긴 face cache다).
- 조합 글꼴은 이름·구간·culture와 face 칸만 안다. 만들 때 검사하는 것은 이름·구간·배율·거리장 설정이고 face는 열지 않는다. `Select`가 face를 필요로 하는 자리에서 cache가 연다.
- 거리장 설정은 칸에 두고 값으로 돌려준다(지금의 포인터 반환은 표가 늘면 무효가 된다).
- **고르는 규칙을 UE에 맞춘다.** 지금 구현은 이름이 없으면 요청한 굵기·기울임과 비교한다. UE(`FontCacheCompositeFont.cpp` 614–650행)는 다르다:
  1. 이름이 맞는 entry에 글리프가 있으면 그것이다.
  2. 기본 typeface가 아니고 기본 typeface에 같은 이름의 entry가 있으면, 그 face의 속성과 가장 많이 맞는 entry를 본다.
  3. 첫 entry를 본다.
  - 지금은 고른 entry 하나에 글리프가 없으면 바로 다음 typeface로 간다. UE처럼 2·3도 본다. `FontStyleRequest`를 넘기는 코드는 셰이핑 옵션뿐이고 값을 채우는 곳이 없으므로 없앤다. entry가 하나면 비교하지 않는다(face를 더 열지 않는다).
- **실패.** 열지 못한 face는 글리프가 없는 것으로 보고 다음으로 간다. 모두 실패하면 `Select`가 "없음"과 마지막 오류 코드를 주고, 셰이핑은 그 코드로 실패한다. 공백류가 앞 run의 face를 물려받는 규칙은 물려받을 face가 있을 때만 쓴다.
- 파일·형식 오류는 칸이 기억하고 Error 로그를 한 번 남긴다. UE는 동기 LazyLoad에서 파일을 읽지 못하면 결과를 남기지 않아 찾을 때마다 다시 읽는다(694–795행). 분명한 결함이라 따르지 않는다. `OutOfMemory`·`Cancelled`·`ShuttingDown`은 기억하지 않는다(그 셰이핑만 실패하고 다음 셰이핑이 다시 시도한다).
- `OpenAll(font)`은 조합의 모든 face를 열고 첫 오류를 준다. 도구 글꼴을 쓰는 호스트(에디터·UiDemo·Sandbox)가 시작할 때 불러, 지금처럼 글꼴 파일 오류를 시작할 때 안다.
- **비움을 잇는다.** `UiWindowSet`이 프레임 앞(모든 창의 배치 전)에서 한 번 `FontText::BeginFrame`을 부른다. 비움이 요청돼 있으면 순서는 이렇다: 글리프 cache를 비운다 → GPU 텍스처 표를 비운다 → `ui.font.unload_face_data_on_flush`(기본 참)면 쓰지 않는 face를 닫는다 → `ShapingGeneration`을 올린다 → 모든 창의 글자를 다시 셰이핑하고 다시 그린다. Sandbox의 글꼴 서비스도 같은 함수를 쓴다.
- `BindText`가 아니라 `SetText`로만 글자를 넣은 레이블은 세대를 보지 않아 다시 셰이핑하지 않는다. 그런 곳을 하나씩 고치는 대신 글리프가 자기를 만든 때의 비움 횟수(`PaintGlyphSource::resourceRevision`)를 든다. 그릴 때 `GlyphResolver::ResourceRevision()`과 다르면 배율 1이어도 cache에서 다시 찾는다. 찾지 못한 글리프는 그리지 않고, `PaintList::GlyphResolveFailures()`에 세고, 프로세스의 첫 실패만 Warning으로 남긴다.

**구현하며 정한 것(FT3a).**

- `FontFaceId`는 `SlotHandle`의 다른 이름이다. UiCore가 TextLayout을 모르고도 `PaintGlyphSource::face`로 든다.
- 칸은 조합 글꼴이 참조로 붙잡는다. 참조가 없어진 칸은 다음 비움에서 없앤다. 이미 셰이핑한 글리프가 그 번호를 들 수 있기 때문이다.
- 비울 때 닫는 "쓰지 않는 face"는 앞 비움 뒤로 한 번도 열어 쓰지 않은 face다. 첫 비움에서는 시작 때 `OpenAll`로 연 face도 쓴 것으로 친다.
- 다시 시도할 수 있는 오류(`OutOfMemory`·`Cancelled`·`ShuttingDown`)를 받은 셰이핑은 다른 face로 넘어가지 않고 실패한다. 잠깐 다른 글꼴로 보이지 않게 하려는 것이다.
- 속성 비교는 style 이름의 낱말로 한다(UE와 같다).
- 비움은 `UiWindowSet::Step`에서만 한다. 창 크기를 끄는 동안의 그리기(OS 루프 안의 기록)는 비우지 않는다. 그 바깥 Step이 쌓은 그리기 목록이 텍스처를 쥐고 있어서다. 비운 뒤 아직 그리지 않은 창은 `CaptureWindow`가 `NotReady`다.
- 월드 위젯은 화면마다 Application이 따로다. 비운 프레임에 World를 얻지 못한 호스트(Sandbox·Tryout)는 알림을 기억했다가 World를 얻은 프레임에 전한다.
- 거리장 일정(`PumpDistanceFields`)이 실패한 프레임도 비움과 설정 변화는 알린다.
- 에디터의 atlas는 UE 편집기와 같이 Alpha 2048, 거리장 1024다. 다른 호스트는 1024·512다.
- 콘솔 명령 `ui.font.flush_cache`·`ui.font.dump_cache_stats`는 프로세스의 모든 `FontText`에 닿는다. 명령은 요청 횟수만 올리고, `FontText`가 다음 `BeginFrame`에서 자기가 본 횟수와 견준다. UE는 전역 bool을 처음 본 cache가 꺼서 cache가 둘이면 하나만 비운다. 분명한 결함이라 따르지 않는다.
- `ui.font.dump_cache_stats`는 UE와 같이 전체 줄 하나(글리프 수, 쓴 화소와 전체 화소, 페이지 수, 연 face 수)와 (face, 방식, 크기, 배율, 외곽선, 기울임)마다 글리프 수 한 줄을 Info 로그로 남긴다.

### 13.4 원본의 소스와 스트림(FT3b)

```cpp
// 글꼴 원본을 읽는 쪽이다. 구현은 Font 모듈(에셋)과 시험이 한다.
class FontFaceSource {
public:
    virtual ~FontFaceSource() = default;
    // 원본 byte 수다.
    virtual uint64 Bytes() const noexcept = 0;
    // offset을 담은, 한 번에 읽기 좋은 범위다(sidecar면 해시 블록을 bulk 안으로 자른 것).
    virtual FontByteRange Block(uint64 offset) const noexcept = 0;
    // [offset, offset + destination.Size())를 채우고 돌아온다(동기).
    virtual Result<void> Read(uint64 offset, Span<uint8> destination) noexcept = 0;
    // 진행 중인 읽기를 끝내고 손잡이를 놓는다. 뒤의 Read는 ShuttingDown이다.
    virtual void Close() noexcept = 0;
};
```

- `FontFaceData`의 종류는 넷이다: 메모리(지금 것), 지연(처음 쓸 때 전체를 읽고 곧바로 소스를 닫는다), 스트림(범위만 읽는다), **없음**(서버 쿠킹 — 만들기는 성공하고 열면 `Unsupported`다).
- `StreamedBulk`에 해시 블록 범위를 주는 함수를 더한다(에셋 시스템 20.6절 개정). bulk는 sidecar 머리 뒤에서 시작하므로 bulk 시작부터 64 KiB씩 읽으면 매번 블록 둘을 읽고 검증한다.
- 지연 읽기는 해시 블록에 맞춘 약 1 MiB 조각으로 나눈다. 한 번에 읽으면 `StreamedBulk`가 같은 크기의 임시 버퍼를 하나 더 잡는다.
- 스트림 자료는 블록 cache(처음 값 16블록, 오래 안 쓴 것부터)를 둔다. `hmtx`는 글자마다 몇 byte씩 읽힌다. 값은 Roboto와 DroidSansFallback으로 읽기 횟수를 재어 확정한다.
- **동기 다리**는 `AssetManager::ReadStreamedBlocking`이다(에셋 시스템 20.6절 14 — `BulkReadPriority::Critical`로 읽고 기다린다). callback은 `Read` 안에서, 로더 worker에서, IO 완료 스레드에서 올 수 있다. `Read`가 오류를 돌려주면 callback이 없으므로 기다리지 않는다.
- **스레드.** 소스와 face cache는 만든 스레드(게임 lane)를 적어 두고 다른 스레드의 호출을 `WrongThread`로 거절한다. 거리장 Task는 뽑아 둔 윤곽만 쓰므로 걸리지 않는다. 종료도 게임 lane에서 하므로 기다리는 중에 종료가 겹치지 않는다.
- 게임 스레드 동기 IO는 에셋 시스템 11.7절의 규칙에서 벗어난다. UE의 기본 동작이라 이름 있는 예외로 적고, 기다린 시간과 글꼴 이름을 11장의 동기 대기 기록에 남긴다.
- **스트림 오류 검사.** FreeType과 HarfBuzz는 읽기 오류를 다 알리지 않는다: `hmtx`를 못 읽으면 폭 0으로 성공하고, HarfBuzz는 못 읽은 표를 빈 표로 기억한다. 그래서 backend는 face를 쓰는 모든 호출(열기·하위 face 수·metric·글리프 번호·shaping·래스터·윤곽) 앞에서 자료의 오류를 지우고 뒤에서 다시 본다. 오류가 있으면 그 호출을 원래 코드로 실패시키고, HarfBuzz 글꼴을 버리고, face를 실패로 둔다. `GlyphIndex`는 오류를 돌려줄 수 있게 `Result`로 바꾼다. 글리프 cache는 IO 오류로 실패한 글리프를 기억하지 않는다.
- FreeType 스트림은 `FT_Open_Face`로 연다. 읽기 길이 0은 자리 옮기기이고 0이 아닌 값이 오류다. 스트림 구조체는 face가 소유하고 `FT_Done_Face` 뒤에 없앤다.
- HarfBuzz는 메모리 face면 원본을 그대로 가리키고, 스트림 face면 건드린 표를 통째로 복사해 쥔다. 스트림 글꼴의 메모리에는 이 표가 들어간다.

**구현하며 정한 것(FT3b).**

- `FontFaceData`는 `Load()`(메모리·지연 — 전체 byte)와 `Read(offset, …)`(스트림 — 범위)로 읽는다. 전체를 늘 준다고 약속하던 `Bytes()`는 없애고 크기만 `ByteCount()`로 준다. 종류에 맞지 않는 호출은 `Unsupported`다.
- 원본은 2^31 − 1 byte까지다(FreeType의 `FT_Long`이 Windows에서 32 bit다). 넘으면 만들 때 `CapacityExceeded`다.
- 다시 시도할 수 있는 오류의 판정(`OutOfMemory`·`Cancelled`·`ShuttingDown`)은 `IsRetryableFontError` 하나다. 자료·face·face cache·글리프 cache가 같이 쓴다.
- 지연 자료는 다시 시도할 수 없는 실패를 기억하고 소스를 닫는다. 다시 시도할 수 있는 실패는 읽던 것을 버리고 다음 `Load`가 처음부터 읽는다.
- 스트림 cache는 블록 하나를 다 덮지 않는 부분에만 쓴다. 다 덮는 이웃 블록은 약 1 MiB까지 묶어 받는 쪽에 바로 읽는다. 큰 표(HarfBuzz가 복사하는 `GSUB`·`GPOS`·`glyf`)가 cache를 밀어내지 않고 읽기 횟수도 준다.
- 소스가 `NotReady`를 주면 계약 위반이라 `InvalidArgument`로 바꿔 기억한다. `NotReady`는 face cache가 "비동기로 읽는 중"이라는 뜻으로만 쓴다. 그대로 두면 읽는 것이 없는데도 매 프레임 다시 셰이핑한다.
- 자료의 오류는 한 호출 안에서 처음 것을 기억하고, 그 뒤의 읽기는 소스를 부르지 않고 같은 오류로 실패한다. 파일 끝을 넘는 읽기는 손상된 글꼴이 부른 것이라 자료 오류로 치지 않고 짧게 돌려준다(메모리 face와 같은 결과가 나온다).
- **face를 잃음.** 읽기 오류가 난 호출은 `FT_Face`와 HarfBuzz 글꼴을 버린다. 다시 시도할 수 있는 오류면 다음 호출이 다시 열고, 아니면 face가 그 오류를 기억한다(`BackendFace::Failure`). `FontFaceCache`는 그것을 열기 실패와 같이 칸에 기억하고 Error 로그를 한 번 남긴다. face 객체는 다음 비움이 닫는다. 이미 돌려준 포인터가 그 프레임에 무효가 되지 않게 하려는 것이다.
- **잃은 뒤 다시 고르기.** 셰이핑·줄 metric·레이블 만들기(셰이핑과 래스터)는 도중에 face를 새로 잃었으면 성공했어도 처음부터 다시 고른다(`RetryLostFaces` — 앞에서 고른 글리프가 잃은 face의 것일 수 있다). 한 번에 face가 하나 이상 빠지므로 face 수만큼만 되풀이한다. 이미 셰이핑한 글자는 잃은 face를 가리키므로 `FontText::BeginFrame`이 `FontFaceCache::LostFaceCount`를 보고 `ShapingGeneration`을 올린다. 글리프 cache는 비우지 않는다(그 전에 만든 글리프는 맞다). `SetText`로만 글자를 넣은 레이블은 세대를 보지 않으므로 이미 만든 글리프를 그대로 그리고, 배율이 바뀌거나 cache를 비우면 다시 `SetText`할 때까지 그 글자를 그리지 않는다.
- 글리프 cache는 다시 시도할 수 있는 오류나 face를 잃은 오류를 받은 글리프를 기억하지 않는다. face를 잃은 것을 칸이 기억한 뒤에는 열지 못한 face와 같이 그리지 않는 글리프로 기억한다.
- FreeType의 메모리 부족은 `OutOfMemory`로 옮긴다. 전에는 열기에서 `InvalidArgument`, 래스터·윤곽에서 `Unsupported`가 되어 잠깐의 실패를 영구 실패로 기억했다. FreeType은 할당 실패를 다른 오류로 바꾸거나 일부를 뺀 채 성공하기도 하므로, 오류 번호가 아니라 library 할당기가 센 실패 수로 판정한다. 그런 호출의 face는 버리고 다음에 다시 연다.
- HarfBuzz의 메모리 부족은 글꼴 만들기(빈 글꼴을 준다)와 버퍼에서만 안다. 표 하나를 준비하다가 부족해서 빈 표로 기억하는 경우는 알 방법이 없다. 메모리 face도 같다.

### 13.5 비동기 LazyLoad(FT3f)

- `ui.font.async_lazy_load`(기본 거짓)와 호스트의 허락이 모두 참일 때만이다. 에디터 셸은 허락하지 않으므로 셸의 글꼴 서비스를 쓰는 Tryout도 동기다.
- 글자 하나라도 읽는 중인 face가 필요하면 그 글의 셰이핑 결과는 **준비 중**이다. 오류가 아니고 로그를 남기지 않는다. 레이블은 크기 0으로 배치하고 아무것도 그리지 않는다. 편집 글자는 내용을 그대로 두고 누른 자리로 caret을 옮기지 않는다.
- 준비 중에는 fallback을 찾지 않는다. 찾으면 필요 없는 큰 CJK 글꼴까지 읽기 시작한다. UE는 읽는 중인 face를 빼고 U+FFFD나 공백의 글꼴을 다시 골라, 이미 읽은 글꼴이 있으면 그것으로 대신 그린다(`SlateTextShaper.cpp` 390–395·599–604행). 잠깐 다른 글자가 보이는 것이라 따르지 않는다.
- callback은 결과를 두고 게임 lane을 깨우기만 한다(`platform::WakeMessageWait`). 다음 `BeginFrame`이 끝난 face를 한꺼번에 반영하고 `ShapingGeneration`을 한 번 올린다. 실패도 올린다. `UiWindowSet`은 `BeginFrame` 앞뒤의 세대를 비교해 모든 글자를 다시 셰이핑한다.
- 캡처·시험용으로 읽기를 모두 끝내는 `FinishPendingFaces`를 둔다.

**세부(FT3f).**

- **어디서 켜나.** `FontText::SetAsyncFaceLoading(bool)`이 켠다(기본 거짓). 호스트가 `ui.font.async_lazy_load`와 자기의 허락을 합쳐 프레임마다 넣는다. `SetUnloadFacesOnFlush`와 같은 자리다. Sandbox만 허락하고 에디터 셸과 도구는 부르지 않는다.
- **대상.** 지연 자료(`Deferred`)만이다. 메모리 자료는 읽을 것이 없고, 스트림은 글리프마다 필요한 범위를 바로 읽어야 한다.
- **소스.** `FontFaceSource::BeginRead(offset, destination, done, context)`를 더한다. `done`은 성공한 호출마다 정확히 한 번, 아무 스레드에서나 온다(호출 안에서 와도 된다). 기본 구현은 `Read`로 읽고 바로 `done`을 부른다. 메모리에서 읽는 소스에 맞는다. `done`이 돌아오기 전에 소스와 버퍼가 없어질 수 있으므로, 소스는 `done`을 부른 뒤 그 읽기의 것을 만지지 않는다. `FontAssetSource`는 `StreamedBulk::Read`를 High로 부른다.
- **한꺼번에 부탁한다.** `FontFaceData::BeginLoad`가 버퍼를 잡고 약 1 MiB 조각을 모두 부탁한다. 한 조각이 끝난 뒤 다음을 부탁하면 프레임마다 한 조각이라 큰 CJK 글꼴이 오래 걸린다. 동시에 나가는 읽기의 수는 `StreamedBulk`가 제한한다. 남은 조각 수는 원자 값이고 처음 오류 하나를 남긴다. 마지막 `done`이 게임 lane을 깨운다. TextLayout은 창 모듈을 모르므로 깨우는 함수는 `FontText`가 넘긴다.
- **거두기.** 결과는 만든 스레드가 거둔다(다음 `BeginLoad`나 `Load`). 성공이면 버퍼를 자료로 옮기고 소스를 닫는다. 실패의 처리는 동기 읽기와 같다: 다시 시도할 수 있으면 그 오류를 한 번 주고 다음에 처음부터, 아니면 기억하고 소스를 닫는다. 한 번 주는 까닭은, 조용히 다시 읽기만 하면 메모리가 계속 모자랄 때 글자가 로그도 없이 비어 있기 때문이다.
- **동기와 섞임.** 읽는 중에 동기 `Load`가 오면(설정을 끔, `OpenAll`, 같은 자료를 쓰는 동기 서비스) 진행 중인 읽기가 끝나기를 기다린다. 두 번 읽지 않는다. `OpenAll`은 비동기가 켜져 있어도 `FontFaceCache::OpenBlocking`으로 연다(오류를 그 자리에서 알려는 함수다). 이때 기다린 시간은 에셋의 동기 대기 기록(`FontAssetSource::Read`)에 남지 않는다. 읽기를 부탁한 쪽이 이미 비동기 IO로 세었고, 게임이 이 길로 오는 것은 설정을 끈 순간뿐이다. 자료 하나를 face 여럿(TTC, 힌팅이 다른 face)과 `FontText` 여럿이 써도 읽기는 한 번이다.
- **face cache.** 비동기가 켜졌고 자료가 아직 없으면 `Open`은 읽기를 시작하고 칸에 표시한 뒤 `NotReady`를 준다. `IsRetryableFontError`에 `NotReady`를 더한다. 그래서 고르기는 지금의 규칙대로 그 자리에서 멈추고(다른 face를 열지 않는다), 칸과 글리프 cache는 아무것도 기억하지 않는다.
- **셰이핑.** `FontText`는 셰이핑이 `NotReady`로 끝나고 읽는 중인 칸이 있으면 `SetPendingText`를 부르고 성공을 준다. 글꼴 에셋을 읽는 동안(53.21.4절)과 같은 상태다. 빈 줄 높이도 같은 길이다. 읽기를 시작조차 못 하면(할당 실패 등) 그 오류로 실패하고 지금의 다시 하기 규칙을 따른다.
- **에셋 글꼴을 끝내 열지 못함.** 조합의 face를 하나도 열지 못해 다시 시도할 수 없는 오류로 실패하면 그 글(문단이면 문단 전체)을 호스트 기본 글꼴로 셰이핑한다. 에셋을 읽지 못한 것과 같은 규칙이다(UiToolkit 53.21.5절 12항). 그러지 않으면 준비 중이던 편집 글자가 풀리지 않아 입력이 막힌다. 호스트 기본 글꼴도 열지 못하면 그 오류로 실패한다.
- **반영.** `BeginFrame`이 읽기가 끝난 칸을 모아(`CollectLoadedFaces`) 공통 세대를 한 번 올린다. 성공과 실패를 가리지 않는다. 여는 일은 다음 셰이핑이 한다. 실패한 face는 그때 칸이 기억하고 로그를 남기며 다른 face로 넘어간다.
- **닫기.** 읽는 중인 자료를 닫거나 부수면 소스의 `Close`가 취소를 부탁하고, 자료가 남은 `done`이 모두 돌아올 때까지 기다린 뒤 소스를 부순다. 기다리는 곳을 자료 하나에 두어 소스마다 다시 만들지 않는다. 기다리는 시간은 이미 나간 조각의 IO까지다. 닫힌 뒤의 셰이핑은 `ShuttingDown`이다.
- **모두 끝내기.** `FontText::FinishPendingFaces()`가 읽는 중인 자료를 모두 기다린다. 다시 셰이핑하면 다른 face의 읽기가 시작될 수 있으므로 캡처하는 쪽은 `IsLoadingFaces()`가 거짓일 때까지 프레임을 돌린다. 잠깐의 실패로 다음 `BeginFrame`에 다시 셰이핑할 글자가 남아 있어도 `IsLoadingFaces()`는 참이다. Sandbox의 HUD 준비 판정(`IsLoadingFonts`)에도 넣는다.

### 13.6 에셋과 Resolve(FT3c·FT3d)

- `Font` 모듈은 `AssetRuntime`·`Texture`·`TextLayout`에 의존한다. 등록과 `Font.rocksids.json`은 `AudioAssets`와 같은 모양이다.
- **`FontAssetProvider`** 가 AssetManager 하나에 하나다. FontFace 에셋마다 `FontFaceData`를 하나 두고, 연 소스를 모두 안다. 자료를 에셋 객체에 두지 않는 까닭은 소스를 닫을 주인이 AssetManager보다 먼저 끝나야 하기 때문이다.
- `Resolve(lease)`는 Font의 lease에서 `AppendLoadedHardDependencies`로 FontFace마다 lease를 얻는다. 언어별 판이 실제로 이어진 그대로 나온다. 로드한 뒤 바꾼 face는 다음 `Pump`부터 이 목록에 있고, 그 전에는 `AcquireResidentLease`로 얻는다. 조합 기술을 검사하고 이름·구간·culture와 자료를 소유한 `ResolvedFontSpec`을 준다. backend를 모르므로 서버에서도 성공한다.
- **읽는 방법은 패키지가 정한다**(위에서부터):

| FontFace 패키지 | 읽기 |
|---|---|
| `sourceData`가 비었다(서버 쿠킹) | 없음 자료 |
| bulk 저장소가 있다(에디터 패키지) | 저장소에서 읽어 복사한 메모리 자료 |
| sidecar bulk | `loadingPolicy`가 Stream이면 스트림, 아니면 지연 |
| 패키지 안 bulk(Inline, 또는 sidecar 출력이 없는 쿠킹) | 복사한 메모리 자료 |

- 복사하는 까닭은 패키지가 내려가도 글꼴이 살아야 해서다. Inline 글꼴은 패키지의 byte와 복사본이 함께 산다. 그래서 Inline은 작은 글꼴에만 맞는다.
- **종료.** `Shutdown()`은 모든 소스를 닫는다. 호스트가 AssetManager를 끝내기 전에 부른다(`UiAssetBrushes::Shutdown`과 같은 자리). 닫힌 뒤에도 이미 메모리에 있는 자료는 그대로 쓴다. 스트림 자료는 `ShuttingDown`으로 실패한다. 4.5절의 "객체가 사라져도 source가 산다"는 AssetManager가 사는 동안만 맞다.
- **바뀜.** 자료는 고치지 않고 새로 만든다. 실행 쪽은 Font의 `AssetVersionWatch`로 새 판을 알고, 새 판이 준비될 때까지 옛것을 쓴다. 에디터에서 객체를 바로 고치면 Font와 그 FontFace의 개정 번호를 합쳐 본다. 언어를 바꾸면 다시 요청한다. 바꾸기는 `BeginFrame`에서 비움과 같은 순서로 한다. 옛 자료는 옛 조합 글꼴이 놓을 때까지 읽을 수 있다.
- `runtimeSource`가 `DefaultStyle`이면 `ResolvedFontSpec::UsesHostDefault()`가 참이고 조합이 비어 있다. 쓰는 쪽이 호스트의 기본 글꼴로 바꾸고, 호스트에 없으면 `NotReady`다(FT3e). 엔진 기본 글꼴 콘텐츠는 FT7이 채운다.
- 검사는 4.3.1절과 같다. 하위 face 수를 모르면(backend 없음) `subFaceIndex`의 위쪽 범위는 "검사하지 못함"으로 알린다. 통과로 치지 않는다.

**구현하며 정한 것(FT3c).**

- 저장을 막지 않고 쿠킹과 Resolve가 거부한다(FD28). 첫 설계의 "저장 거부"는 채우는 중인 글꼴을 저장할 수 없게 만든다.
- 보조 typeface는 객체 `FontSubTypeface`다(FD29). 첫 설계의 struct 배열은 참조 배열이 겹쳐 선언할 수 없다.
- `Min`·`Max`는 편집기 쓰기만 자른다. 파일에서 읽은 값과 코드가 쓴 값은 검사 함수가 본다.
- 미리 구운 글꼴의 문자 수와 최대 높이(4.3.2절의 로드 뒤 계산)는 그리는 쪽이 생길 때 함께 만든다.
- `Font`는 에셋 타입 모듈 목록에 든다. 그래야 명령과 에디터가 이 에셋을 연다. 임포터와 쿠킹 처리기는 FT4다.

**구현하며 정한 것(FT3d).**

- `FontAssetProvider::Resolve(lease)`는 다음 차례로 한다: 의존 lease → `ValidateFont`(잘못이면 자리와 까닭을 Error 로그로 남기고 `InvalidArgument`) → FontFace마다 `ValidateFontFace`와 자료 → 값 복사. 결과는 에셋과 패키지를 가리키지 않으므로 lease를 놓아도 된다. 미리 구운 글꼴은 `Unsupported`다.
- 공급자는 자료를 붙잡지 않는다. 쓰는 곳이 모두 놓으면 자료가 사라지고, 기록은 다음 `Resolve`가 치운다. 공급자는 소스가 있는 자료(지연·스트림)를 종료 때 닫으려고 안다.
- **자료를 함께 쓰는 조건**: 같은 FontFace이고 원본의 내용(`BulkDataRef::SameContent`)과 읽는 방법이 같을 때다. 소스가 있는 자료는 패키지 객체까지 같아야 한다. 그래서 에셋을 다시 읽으면(새 판) 실패를 기억한 자료를 물려받지 않는다. 메모리 자료는 새 판이어도 같은 것을 쓴다(힌팅만 고쳐 저장하면 원본을 다시 복사하지 않는다).
- FontFace의 패키지는 face 객체의 바깥 패키지로 찾는다. 의존 lease 가운데 그 패키지의 것이고, Font 패키지 안의 face면 Font의 lease다. 로드한 뒤 바꿔 넣은 face는 의존 목록에 없으므로 상주한 패키지에서 lease를 따로 얻는다.
- `enableAscentDescentOverride`가 꺼져 있으면 재정의를 넘기지 않는다.
- **이름 비교.** 에셋의 entry 이름은 `Name`이라 대소문자를 가리지 않는다. 조합 글꼴은 가렸으므로 "bold" entry가 `Typeface::Bold`에 맞지 않았다. `NameTextEquals`로 바꾸고, 언어 비교도 ASCII 대소문자를 가리지 않게 한다.
- sidecar 안의 bulk인데 호스트가 범위 IO를 주지 않았으면 `Unsupported`다(전체를 대신 읽지 않는다).
- 작업 큐가 차서(`CapacityExceeded`) 읽지 못한 것과 로더 callback 안이라(`WrongContext`) 읽지 못한 것은 다시 시도할 수 있는 `Cancelled`로 바꾼다.
- 기다린 자리의 이름은 `FontAssetSource::Read`이고 에셋은 FontFace다. 블록마다 한 번 남는다.

### 13.7 UI에서 고르기(FT3e — 방향)

세부 설계는 [UiToolkit 53.21절](../UiToolkit/53-Ut6Completion/53.21-FontAssets.ko.md)이다.

- `FontStyle`에 `UiAssetKey font`를 더한다(0 = 호스트 기본 글꼴). brush가 텍스처·머티리얼 에셋을 가리키는 방법과 같고, 값 형식이라 `constexpr` 스타일이 그대로다. `SameShaping`에 넣는다.
- 에셋의 typeface 이름은 자유롭다. `Typeface` 열거형 밖의 이름을 고르는 값을 더한다.
- UiWorld의 `UiAssetBrushes` 옆에서 키 → lease → `ResolvedFontSpec` → 조합 글꼴을 잇는다. 실패는 키마다 Warning 한 번이다.
- 에디터와 Tryout은 같은 에셋 번호를 서로 다른 판으로 읽을 수 있으므로 기록은 (공급자, 키)로 나눈다.
- 문단 셰이핑(`ShapeParagraphRuns`)은 지금 호출마다 조합 글꼴 하나를 받는다. run마다 받게 바꾼다.

### 13.8 시험

| 묶음 | 시험 |
|---|---|
| A(FT3a) | 만든 직후 연 face 0개, 이름이 맞는 글자는 그 face만 열림, UE 고르기 규칙 셋과 entry 하나인 typeface, 조합 둘이 face 하나를 공유, 옛 번호는 새 face로 읽히지 않음, 실패는 한 번만 읽음과 기억하지 않는 코드 셋, 실패한 face 뒤의 공백, `OpenAll`의 오류, 비운 뒤 모든 레이블이 다시 그려짐(`SetText`만 쓴 것 포함), 비울 때 face를 닫는 설정, 창 크기를 끄는 동안 비우지 않음, 콘솔 명령 둘 |
| B(FT3b) | 스트림과 메모리의 metric·글리프 번호·shaping·래스터·윤곽이 같음(TTF·CFF·TTC·컬러), N번째 읽기 실패를 모든 N에 대해 넣고 성공으로 끝난 호출의 결과가 정상과 같은지, 원래 오류 코드, 실패 뒤 cache에 남은 것 없음, 읽기 횟수, 다른 스레드 거절, 닫은 뒤 읽기, 다시 시도할 수 있는 실패 뒤의 다시 열기, 잃은 face 뒤의 셰이핑·줄 metric·`ShapingGeneration`, 글리프 cache가 기억하지 않음 |
| C(FT3d) | 위 표의 네 경우, FontFace가 다른 패키지에 있음, 첫 사용 전 읽기 0회, lease 반납 뒤 읽기, `Shutdown` 뒤 AssetManager를 부숴도 됨(글꼴 서비스는 살아 있음), 새 판·언어 변경·바로 고침, 서버 쿠킹 |
| D(FT3f) | 준비 중 셰이핑은 오류·로그가 없음, 준비 중 fallback을 읽지 않음, 끝나면 세대가 한 번 오르고 모든 창이 다시 셰이핑함, 읽는 중에 버리기·종료, 실패(기억하는 것과 다시 하는 것), 조각이 뒤바뀐 차례로 끝남, 일부 조각만 부탁됨, face 여럿이 읽기 하나를 씀, 읽는 중의 동기 `Load`와 `OpenAll`, 에셋 글꼴의 face가 모두 실패하면 호스트 기본 글꼴, 소스가 준 `NotReady`, `Memory`·`Stream`은 그대로 동기, 꺼짐이 기본 |

동기 읽기 시험은 스스로 완료하는 IO를 쓴다(손으로 여는 gate를 쓰면 기다리는 스레드가 gate를 열 수 없다). 비동기 시험은 gate를 쓴다. 시간을 기다리지 않는다.

### 13.9 결정

| ID | 사안 | 결정 | 버린 대안 |
|---|---|---|---|
| FD20 | face를 여는 때 | 처음 쓸 때(UE). 시작 때 오류를 알아야 하면 `OpenAll` | 만들 때 모두 열기 |
| FD21 | 읽기 실패 | 파일·형식 오류는 기억하고 한 번만 알린다(UE 결함을 고침) | UE처럼 다시 읽기 |
| FD22 | Stream의 동기 읽기 | 비동기 읽기를 기다리는 다리 + 해시 블록 cache | sidecar를 따로 동기로 열기(검증과 수명을 다시 만들어야 한다) |
| FD23 | 준비 중인 글자 | 글 전체를 크기 0으로 두고 끝나면 다시 셰이핑 | UE처럼 다른 글꼴로 먼저 그리기 / 임시 metric |
| FD24 | UI가 글꼴을 가리키는 방법 | `UiAssetKey` | 등록 번호 / 공유 포인터 |
| FD25 | face 참조 | 칸 번호와 세대(`FontFaceId`) | 포인터를 두고 옛 face를 늦게 해제(레이블이 모두 갱신됐는지 알 방법이 없다) |
| FD26 | 소스의 주인 | AssetManager마다 `FontAssetProvider` | 에셋 객체 / 글꼴 서비스(AssetManager보다 오래 산다) |
| FD27 | 고르는 규칙 | UE대로 고침(`FontStyleRequest` 제거) | 지금 규칙 유지 |
| FD28 | 잘못된 글꼴의 저장 | 막지 않고 쿠킹과 Resolve가 거부(UE도 저장을 막지 않는다) | 저장 거부(작업을 잃는다) |
| FD29 | 보조 typeface | Font 안의 객체 | 평평한 entry 배열과 typeface 번호(편집이 어렵다) / Soft 참조(face가 함께 로드되지 않는다) |

### 13.10 교차 검증에서 바뀐 것

첫 초안에서 틀렸거나 빠졌던 것이다.

- Font의 lease로 FontFace의 bulk를 열 수 있다고 보았다 → face마다 lease를 얻는다.
- Tryout이 에디터 bulk 저장소를 읽는다고 보았다 → 패키지로 정한다.
- 종료 순서가 없었다 → 공급자가 먼저 닫는다.
- 글꼴을 바꿀 때 face의 글리프만 비운다고 했으나 그런 기능이 없다 → 번호로 바꾸고 전체 비움을 잇는다.
- 읽기 오류를 열기·래스터 실패에서만 보았다 → 모든 호출 뒤에 본다.
- 준비 중인 글자를 폭 0으로 셰이핑한다고 했으나 줄 metric이 없어 실패한다 → 준비 중 결과를 따로 둔다.
- 여러 Font가 face를 함께 쓴다고 했으나 조합 글꼴 안에서만 그랬다 → face cache를 둔다.
- 속성 비교와 준비 중 동작이 UE와 같다고 적었으나 다르다 → 비교는 UE대로 고치고, 준비 중은 다르게 정한 까닭을 적었다.
