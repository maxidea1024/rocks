## 14. FT4 세부 설계(임포트와 쿠킹)

기준: UE 5.8 `UFontFileImportFactory`·`UFontFactory`(`EF` 5108–5300행), 이 문서의 5장. 5장과 다르게 정한 것은 14.9절에 모았다. 상태: FT4a–FT4d 구현(빌드·시험 실행 전), FT4e·FT4f 남음.

### 14.1 지금 상태

- FT3이 끝나 `Font`와 `FontFace`를 저장하고, 실행 중에 세 로딩 방식으로 읽는다. 그런데 글꼴 파일을 에셋으로 만드는 길이 없다. 시험은 객체를 손으로 채운다.
- 쿠킹은 기본 처리기가 한다. 원본 byte가 늘 패키지 안에 들어가므로 LazyLoad와 Stream도 Inline처럼 통째로 올라온다. 잘못된 Font도 그대로 쿠킹된다.
- FP6(빈 `BulkDataRef`)은 풀렸다. 지금 writer와 로더는 빈 참조(id 0)를 그대로 받는다. 사운드의 `streamedPayload`와 서버용 메시가 이미 그렇게 쓴다. 서버 쿠킹은 처리기가 참조를 비우면 된다.
- 거리장 geometry는 실행 중에 글자마다 face에서 뽑는다(`GlyphCache`). 쿠킹하지 않는다(14.8절).

### 14.2 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| FT4a | 임포트 서비스의 독립 에셋(14.3절) | AssetDatabase |
| FT4b | `FontTools` 모듈, 글꼴 파일 판정, `FontFaceImporter`, 재임포트, 제품 묶음 등록(14.4절) | FV11·FV12 |
| FT4c | 쿠킹 처리기 둘, 서버 쿠킹(14.5절) | FV13 |
| FT4d | 에디터: 임포트 옵션 창의 "나머지에도 적용", 새 Font 만들기(14.6절) | EditorTests |
| FT4e | UiDemo 갤러리의 글꼴 에셋(14.7절) | self-test, 스냅샷 |
| FT4f | 윤곽의 자기 교차 풀기(FT2f, 14.8절) | FV6의 윤곽 풀기 |

### 14.3 임포트가 만드는 독립 에셋(FT4a)

UE는 FontFace를 임포트하면서 Font를 새로 만든다. 그 Font는 그 뒤로 임포트와 상관없는 사용자의 에셋이다. 재임포트는 Font를 만들지도 고치지도 않는다.

지금 임포트 서비스의 둘째 출력(`Output(key, type)`)은 이 관계가 아니다. 둘째 출력은 임포트 기록에 묶이고(ImportOwner), 재임포트가 그 출력을 청하지 않으면 고아 경고가 난다. 사용자가 Font의 face를 다른 것으로 바꿔도 처음 FontFace를 지울 수 없다. 그래서 기록에 묶이지 않는 에셋을 만드는 함수를 더한다.

```cpp
// 이미 그 이름이 있을 때다.
enum class AssetImportCompanionName : uint8 {
    // 다음 빈 이름으로 만든다(`_Font`, `_Font1`, …).
    Unique,
    // 만들지 않는다.
    SkipExisting,
};

// 이번 임포트와 함께 처음 한 번 만드는 독립 에셋이다. 경로는 `<주 출력 경로><suffix>`다.
virtual Result<ObjectHandle> CreateCompanion(StringView suffix, TypeId type,
                                             AssetImportCompanionName naming) noexcept;
```

1. **소유.** 임포트 기록도 ImportOwner 의존도 없다. 새로 만들기로 만든 에셋과 같다. 재임포트와 삭제에서 주 출력과 묶이지 않는다.
2. **부를 수 있는 때.** 새 임포트에서 주 출력을 받은 뒤다. 재임포트(열린 채 재임포트 포함)와 주 출력 전에는 `InvalidArgument`다. 한 임포트에 `MaxImporterCompanions`(8)개까지다.
3. **이름.** `SkipExisting`이고 그 경로가 차 있으면 null handle로 성공한다. `Unique`는 콘텐츠 브라우저의 복제와 같은 이름 규칙을 쓴다. 그 규칙(`DuplicateNameSequence`)은 EditorBackend에 있었으므로 AssetDatabase로 옮기고(네임스페이스 `rocks`) EditorBackend와 AssetBrowser가 그것을 쓴다. 차 있는지는 색인, 별칭, 열린 패키지, 디스크, 이번 묶음의 출력을 모두 본다(`NewPathFree`와 같은 검사). 호스트가 `Import`의 `reservedKeys`(묶음은 `AssetImportGroupMember::reservedKeys`)로 넘긴 경로 키도 찬 것으로 본다. 콘텐츠 브라우저는 함께 놓은 나머지 파일의 계획 경로를 넣는다. 그러지 않으면 `Foo.ttf`가 만든 `Foo_Font`가 뒤따르는 `Foo_Font.ttf`의 자리를 차지한다.
   - 이름의 구성 요소는 64 byte까지다. 접미사와 번호가 들어갈 만큼 주 출력 이름을 code point 경계에서 줄인다. 긴 이름의 글꼴도 임포트된다. 깊은 폴더라 번호 자리가 없으면 첫 이름만 쓰고, 그것도 차 있으면 거부한다.
   - 이름은 임포터가 부를 때 정하고, 엔진 콘텐츠의 쓰기 구간은 저장할 때 연다. 그 사이 다른 프로세스가 같은 이름을 만들면 임포트 전체가 `AlreadyExists`로 되돌려진다. 다시 하면 된다.
4. **저장 차례.** 독립 에셋은 주 출력을 가리킨다. 그래서 새 주 출력 바로 뒤, 고친 다른 에셋 앞에 저장한다. 실패하면 이번에 쓴 다른 새 파일과 함께 지운다. 되돌리기 목록의 자리(파일·id·마운트·이름)는 독립 에셋까지 세어 저장 전에 잡고, 결과를 비우는 곳은 `companions`도 비운다.
5. **결과.** `AssetImportResult::companions`(id와 경로)에 담는다. 명령줄은 만든 경로를 출력하고, 콘텐츠 브라우저는 주 출력과 함께 고른다. 에디터의 실행 취소 기록에도 주 출력과 같은 단계로 넣는다. 빠지면 Font가 FontFace를 가리켜 임포트를 실행 취소할 수 없다.
6. 묶음 임포트는 구성원마다 자기 독립 에셋을 만든다.

### 14.4 글꼴 파일 임포터(FT4b)

**모듈.** 새 Developer 모듈 `FontTools`. 의존: AssetDatabase, AssetCooker, Font, TextLayout, Localization. `TextLayoutBackend`에는 의존하지 않는다(ClientOnly다).

**파일 판정.** `TextLayout`에 라이브러리 없이 쓰는 함수를 둔다. 임포터와 쿠킹이 함께 쓴다.

```cpp
enum class FontFileKind : uint8 { TrueType, OpenType, TrueTypeCollection, OpenTypeCollection };
struct FontFileInfo { FontFileKind kind; uint32 faceCount; };
// 파일 전체에서 종류와 하위 face 수를 읽는다. 글꼴이 아니면 Unsupported, 잘렸거나 모순이면 CorruptData.
Result<FontFileInfo> ReadFontFileInfo(Span<const uint8> bytes) noexcept;
```

- 단일 글꼴의 태그는 `0x00010000`과 `true`(TrueType), `OTTO`(OpenType)다. collection은 `ttcf`이고 첫 face의 태그로 종류를 나눈다. WOFF와 WOFF2는 `Unsupported`다(FT8). 하위 face를 다른 목록에 적는 collection 1.1과 2.1도 `Unsupported`다. FreeType은 그 목록을 읽으므로 앞의 목록만 보면 수가 달라진다.
- face 수와 face마다의 offset이 파일 안인지 본다. face 수가 0이거나 `MaxFontSubFaces`(256)를 넘으면 `CorruptData`다.
- 글자에 쓰는 테이블(`cmap`·`head`·`hhea`·`maxp`, 윤곽 `glyf`·`loca`·`CFF `·`CFF2`, 비트맵 `CBDT`·`CBLC`·`EBDT`·`EBLC`·`sbix`, 글리프가 65535개를 넘는 글꼴의 대문자 테이블, `VARC`·`hvgl`)이 파일 끝을 넘으면 `CorruptData`다. FreeType은 끝을 넘는 테이블을 조용히 버린다. 그래서 뒤가 잘린 파일도 열리고, 글자만 비어 나온다. 그 밖의 테이블은 FreeType처럼 봐준다.

**파일을 여는 검사.** 실행과 같은 라이브러리로 하위 face를 모두 열어 본다. 계약은 TextLayout에, 구현은 TextLayoutBackend에 두고 호스트가 잇는다.

```cpp
// bytes의 하위 face를 모두 연다. 어느 스레드에서나 부른다. 열지 못하거나 유니코드 문자 맵, 글리프,
// 필수 테이블이 없는 face가 있으면 CorruptData이고 out에는 그 앞의 face까지 있다. FontFaceInfo는 이미 있는
// 형식(family, style, scalable, unitsPerEm …)이다.
using FontFileInspector = Result<void> (*)(Allocator& allocator, Span<const uint8> bytes,
                                           Array<FontFaceInfo>& out) noexcept;
```

- `TextBackend`를 쓰지 않는다. 그것은 ICU 데이터를 먼저 읽어야 만들 수 있고(없으면 `NotReady`), 그 byte가 프로세스 끝까지 살아야 하며, 한 스레드 것이다. 검사는 FreeType만 있으면 된다. `InspectFontFile`은 부를 때마다 라이브러리를 만들고 부순다. 그래서 상태가 없고, 명령줄이 ICU 데이터를 읽을 일도 없다.
- 필수 테이블은 `head`(비트맵 글꼴은 `bhed`)·`hhea`·`maxp`다. FreeType은 CFF 글꼴의 `head`나 TrueType 글꼴의 `maxp`가 없어도 열고, 그런 글꼴은 글자나 줄 높이가 비어 나온다. 그래서 연 뒤에 테이블과 글리프 수를 따로 본다.
- `ProductImporterSet`에 `FontFaceImporter font`를 더하고, 호스트가 등록 전에 `font.SetInspector(&text::InspectFontFile)`을 부른다. 에디터 셸과 Commandlet이 한다. Commandlet에 `TextLayoutBackend` 의존을 더한다.
- 넘기지 않은 호스트에서는 임포트와 옵션 미리 보기가 `Unsupported`와 이유 로그로 실패한다. 검사를 빼고 만들지 않는다.

**임포트 차례.**

1. `ReadFontFileInfo`. 실패하면 `UnsupportedSourceFormat` 또는 `InvalidSource`.
2. 확장자가 내용과 다르면 내용을 따르고 경고 `FontExtensionMismatch`(detail = `FontFileKind` 값)를 남긴다. 단일 글꼴과 collection이 어긋나거나 `ttf`에 CFF 윤곽이 든 때다. OpenType 규격은 `otf`에 TrueType 윤곽도 허용하고, CFF collection은 `ttc`로도 널리 쓰므로(Noto Sans CJK) 그것들은 어긋난 것이 아니다.
3. 하위 face를 모두 연다. 하나라도 열리지 않으면 `InvalidSource`이고 face 번호를 detail에 둔다. 연 수가 1항의 수와 달라도 같다. 여기까지의 검사는 출력을 만들기 전에 끝낸다. 재임포트가 실패해도 기존 에셋은 그대로다.
4. 주 출력 `FontFace`의 `sourceData`에 파일 byte를 그대로 넣는다. `subFaceCount`에 하위 face 수를 적는다. 임포트가 정하는 칸은 이 둘뿐이다. hinting, 로딩 방식 같은 설정은 새 에셋이면 기본값, 재임포트면 사용자가 고친 값이다.
5. 새 임포트이고 `createFont`가 No가 아니면 독립 에셋 `<이름>_Font`를 만든다. `cacheType`은 OnDemand, 기본 typeface에 entry 하나(이름 `Default`, 하위 face 0)다. `entryPerSubFace`이고 face가 둘 이상이면 face마다 entry 하나씩이고, 이름은 face의 style 이름이다. style이 서로 겹치는 collection이 흔하므로(family만 다르다) 겹치면 모든 entry를 "family style"로 짓는다. 그래도 겹치면 뒤의 것에 ` 2`처럼 번호를 붙이고, 빈 이름은 `Default`로 한다.

**옵션** `FontFaceImportOptions`(Font 모듈의 `ROCKS_STRUCT`):

| 칸 | 기본값 | UE |
|---|---|---|
| `createFont: FontCreateMode` | Yes | `EBatchCreateFontAsset` Yes·No·CreateIfNoFontExists |
| `entryPerSubFace: bool` | false | 없음 |

UE의 자동 임포트(명령줄)는 묻지 않고, 스크립트가 `BatchCreateFontAsset`을 따로 주지 않으면 Font를 만들지 않는다. Rocks 명령줄은 옵션 기본값을 쓰므로 만든다. 원하지 않으면 `createFont=No`로 부른다. 명령줄과 에디터의 같은 옵션이 같은 결과를 내는 것이 Rocks의 규칙이다.

**재임포트.** 같은 경로의 새 byte로 `sourceData`를 바꾼다. Font는 만들지도 고치지도 않는다. 하위 face가 줄었으면 경고 `FontFaceCountReduced`(detail = 새 face 수)를 남긴다. 옛 수는 `subFaceCount`에 적힌 값이다. 옛 원본을 읽지 않으므로 손상된 에셋도 재임포트로 고칠 수 있다. 없어진 face를 가리키는 Font는 쿠킹이 거부한다. 쿠킹하지 않은 실행(에디터)은 그 face를 열지 못해 다른 face로 넘어가고, 로그에 하위 face 번호와 byte 수를 남긴다.

**진단 코드.** `AssetDiagnosticCode`에 새로 더한다: 오류 `InvalidFontAsset`(14.5절), 경고 `FontExtensionMismatch`·`FontFaceCountReduced`·`FontFaceNotScalable`(경고는 `AssetDiagnosticIsWarning`에도 넣는다). `MaxFontSubFaces`는 TextLayout의 새 상수다.

**거리장을 만들 수 없는 face.** 비트맵으로 그리는 face도 받는다. FreeType은 컬러 비트맵이 있으면 윤곽이 함께 있어도 비트맵을 쓴다. 크기가 정해져 있어 거리장을 만들 수 없으므로 임포트가 경고 `FontFaceNotScalable`(detail = face 번호)을 남긴다.

**필수 테이블.** 5.1절의 `maxp`·`head`·`hhea`·`cmap` 검사는 임포터가 아니라 위의 검사 함수 `InspectFontFile`이 한다. face를 연 뒤에 앞의 셋이 있는지와 글리프 수를 보고, `cmap`은 유니코드 문자 맵이 있는지로 본다. 하나라도 없으면 글자를 제대로 그리지 못하므로 `InvalidSource`다. 기호 문자 맵만 있는 옛 기호 글꼴도 거부한다. 실행의 backend는 유니코드 문자 맵만 고르므로(UE도 다른 것을 고르지 않는다) 임포트해도 글자가 하나도 나오지 않는다. 글리프 이름이 있는 글꼴은 FreeType이 유니코드 문자 맵을 만들어 준다.

**`subFaceCount`를 저장한다.** 지금은 저장하지 않는 칸(Transient)이라 다시 열면 0이고, Font 검사는 번호의 위쪽 범위를 보지 못한다. 원본을 열어 세려면 쿠킹마다 큰 CJK 파일을 통째로 읽고 풀어야 한다. bulk의 앞부분만 읽는 길은 없다. 그래서 `EditorOnly`로 저장하고 임포트가 채운다. 쿠킹한 패키지에는 없고, 실행 중의 검사는 지금처럼 "검사하지 못함"이다.

### 14.5 쿠킹(FT4c)

**`FontFaceCookProcessor`**

1. `ValidateFontFace`의 잘못은 로그에 모두 남기고 `InvalidFontAsset`으로 실패한다.
2. 원본이 비었으면 `InvalidSource`(NotReady), `ReadFontFileInfo`가 실패하면 `InvalidSource`(CorruptData)다. 하위 face 수가 `subFaceCount`와 다르면 `InvalidFontAsset`이다(다시 임포트하라고 로그에 적는다). 원본 검사는 서버 프로파일에서도 한다.
3. 장치 없는 프로파일(`graphicsBackends`가 빔 — 메시와 같은 서버 판정)이면 `sourceData`를 빈 참조로 바꿔 쓴다. 실행 쪽은 이미 `FontFaceDataKind::Absent`로 읽고, 글자를 재거나 그리려 하면 `Unsupported`다.
4. 그 밖은 로딩 방식대로 둔다.

| `loadingPolicy` | 배치 |
|---|---|
| Inline | `PackageBulkPlacement::Package`(프로파일 압축) |
| LazyLoad·Stream | `PackageBulkPlacement::Sidecar`(압축 없음) |

- 새 자리에 두면 해시를 다시 계산한다. 그 값이 에셋의 ref와 다르면 `InvalidSource`(CorruptData)다. 손상된 원본이 새 해시로 통과하지 않게 한다.
- byte는 바꾸지 않으므로 에셋 너겟을 쓰지 않는다. 쿠킹 재사용은 패키지 cookKey가 맡는다.
- 에디터 객체의 `sourceData`는 쓰는 동안만 바꾸고, 성공과 실패 모두 되돌린다(사운드 처리기와 같다).

**`FontCookProcessor`**

1. 참조한 FontFace는 Hard 의존이라 이미 열려 있다. 하위 face 번호는 그 `subFaceCount`로 검사하고 원본은 읽지 않는다. 수를 모르면(0) 쿠킹에서는 잘못으로 다룬다.
2. `ValidateFont`의 잘못을 모두 로그에 남긴다. 줄마다 에셋 경로, 부분(기본·대체·보조 몇 번째), 번호, 설명이 든다. 하나라도 있으면(알림인 `SubFaceCountUnknown`도 포함) `InvalidFontAsset`(detail = 첫 잘못의 종류)으로 실패한다.
3. 값은 그대로 쓴다. Prebaked의 페이지는 텍스처 처리기가 쿠킹한다.

FontFace의 원본이 바뀌면 그것을 가리키는 Font도 다시 검사해야 한다. Hard 의존의 cookKey가 참조하는 쪽으로 퍼지므로 따로 할 일이 없다.

두 처리기는 `ProductCookProcessors`에 등록한다. backend가 필요 없으므로 어느 호스트에서나 돈다.

### 14.6 에디터(FT4d)

1. **임포트 옵션 창.** `FontFaceImporter`가 `PreviewOptions`로 답하고 Asset Browser의 창(RocksStrata 23.10절)이 그린다. 제목은 "Font Face Import Options", 칸은 "Create Font Asset"(Yes·No·Only If Missing)이다. collection이면 "One Typeface Entry per Face"(No·Yes)를 더한다. 표에는 face마다 번호, family, style을 보인다. 창은 이름이 겹치는지 묻기 전에 뜬다. 겹쳐서 Overwrite를 고르면 재임포트라 Font를 만들지 않으므로, "Create Font Asset" 아래에 "Only new font faces get a Font asset. Overwriting keeps existing Font assets."를 늘 보인다. 칸 아래의 안내는 새 칸 `AssetImportOptionRow::note`다. 창은 비지 않은 안내를 폭에 맞춰 줄을 나누어 보인다. 파일을 읽고 고르는 검사는 임포트와 같은 함수를 쓴다. 그래서 열 수 없는 파일은 창 없이 같은 까닭으로 실패한다.
2. **나머지에도 적용.** UE의 창에는 Yes All과 No All이 있다. 글꼴 여러 개를 한 번에 놓는 일이 흔하므로 창에 확인란 "Apply to All Font Files"를 둔다. `AssetImportOptionPreview::applyToAllLabel`이 비지 않은 임포터이고 그 임포터의 뒤 파일이 있을 때만 단추 줄 위에 보인다(이름 충돌 창의 "Apply to all remaining"과 같은 자리와 규칙). 켜고 [Import]를 누르면 같은 임포터의 나머지 파일은 묻지 않고 같은 답을 쓴다. 답은 (칸 경로, 값)의 사본으로 임포터마다 두고(창의 글을 빌리지 않는다) 묶음의 처음과 끝에 비운다. 그 파일에 없는 칸의 답은 버린다. 거꾸로 앞에서 묻지 않은 칸이 있는 파일(단일 글꼴 뒤의 collection)은 창을 다시 띄우고, 앞의 답을 고른 채로 둔다. 확인란도 켜져 있다. [Reset to Default]는 앞의 답이 아니라 임포터의 처음 값으로 되돌린다. 끄고 [Import]를 누르면 기억한 답을 버리고 다음 파일부터 다시 묻는다. 기억한 값이 그 파일의 후보에 없어도 다시 묻는다.
3. **새로 만들기.** Asset Browser의 새로 만들기 메뉴 UI 갈래에 "Font"를 둔다(UE `UFontFactory`). 빈 OnDemand Font다. FontFace는 파일 없이 만들 수 없으므로 메뉴에 두지 않는다(UE와 같다).
4. **열린 Font가 가리키는 face의 재임포트.** Font를 열면 FontFace도 함께 열린다. 콘텐츠 브라우저의 Overwrite와 Reimport는 주 출력을 닫고 하므로 그때마다 `Busy`로 거부된다. 다른 열린 패키지가 가리키는 주 출력은 에셋 창의 재임포트처럼 열린 채 재임포트(`ReimportOpen`)한다. 그 함수가 실행 취소 기록도 남긴다. 고른 옵션을 받는 `ReimportOpen(path, newSource, options, editing, report)`을 더한다.
   - 판정은 세션 `Reimport`가 한다. 닫을 패키지(주 출력과 같은 기록의 출력) 밖의 열린 패키지가 그 가운데 하나라도 가리키면 닫을 수 없으므로 열린 채 한다. 그 밖에는 지금처럼 닫고 저장까지 한다. 글꼴만의 규칙이 아니다. 열린 머티리얼이 쓰는 텍스처, 열린 레벨이 쓰는 메시도 같다.
   - 편집 기반은 셸이 `SetReimportEditing`으로 건다(`ShellAssetEditing`의 시작과 끝). 걸지 않은 세션(명령 도구)은 지금처럼 `ReferencedBy`로 거부한다.
   - 열린 채 한 재임포트는 저장하지 않는다(UE와 같다). 보고의 `keptOpen`이 참이고 로그가 저장할 것이 남았다고 적는다. 저장하지 않은 편집을 버리지 않으므로 버릴지 묻지 않는다.
   - 끌기나 열린 편집 때문에 시작하지 못하면 `editInProgress`다. 다른 프로세스의 잠금과 같은 `Busy`라서 갈라야 까닭을 바르게 보인다.
   - 열린 채 하는지는 파일의 기록을 보는 검사보다 먼저 가른다. 새 파일로 바꾼 재임포트를 저장하지 않았으면 원본은 메모리의 기록에 있고, 파일에 적힌 옛 원본은 없어도 되기 때문이다.
   - 한계: 한 묶음에서 열린 채 고친 뒤에 다른 파일이 패키지를 닫고 임포트하면, 닫을 때 에셋 편집 기록을 모두 비우는 규칙 때문에 앞의 것도 실행 취소할 수 없다. 고친 값은 저장하지 않은 채로 남는다.
5. 글꼴 편집기 화면은 UT4다. 그 전에는 일반 에셋 창에서 고친다.

### 14.7 UiDemo(FT4e)

1. `GalleryContent`에 글꼴 셋을 임포트하고 조합 글꼴 하나를 만든다. 원본은 저장소에 있는 파일을 엔진 원본 루트로 가리키고 복사하지 않는다. 보조 typeface는 Font 패키지 안의 객체라 `asset-new`·`asset-set`으로 만들 수 없다. 그래서 다른 견본처럼 명령 하나가 넷을 고정 id로 쓴다: `ui-gallery-content [--project=<dir>] [--replace] [--wait=<초>]`(UiSampleContent 모듈, 잠금·휴지통·되돌리기는 `RunSampleContentCommand`). 임포트는 `createFont=No`다. `Config/CookSettings.json5`의 `alwaysCook`에 `/Game/Fonts/`를 더한다. 참조하는 에셋이 없어 그러지 않으면 쿠킹에서 빠진다.

| 에셋 | 원본 | 로딩 |
|---|---|---|
| `/Game/Fonts/RobotoCondensed_BoldItalic` | TestFontRoboto | LazyLoad |
| `/Game/Fonts/NanumGothic_ExtraBold` | TestFontNanumGothic | Stream |
| `/Game/Fonts/RobotoArabic` | TestFontGenerated의 `ttc` | Inline |

2. 조합 글꼴 `/Game/Fonts/GalleryFont`: 기본은 RobotoCondensed, 한글 구간은 NanumGothic, 아랍 구간은 ttc의 두 번째 face다. 라틴은 좁은 굵은 기울임이고 한글은 굵기가 달라 기본 UI 글꼴과 눈으로 구별된다. 아랍 face는 기본 UI 글꼴의 것과 자료가 같아 눈으로는 구별되지 않는다. 그래서 self-test가 face의 출처를 본다.
3. `GalleryMaterials`가 `UiAssetFonts`를 만들어 창의 `FontText`에 단다. Font 에셋은 텍스처처럼 미리 읽어 둔다(캡처가 시간에 기대지 않게). `Tick`과 `SettleAssets`가 글꼴 갱신도 기다린다. 쿠킹이 없으면 지금처럼 그 줄을 빼고 안내 글을 둔다. 새 판이 준비되면 창 묶음은 스스로 다시 셰이핑하고, 창 없이 그리는 캡처는 `FontText::BeginFrame`과 `Application::InvalidateTextShaping`을 직접 부른다.
4. 갤러리 Text 탭에 "Font Asset" 줄을 둔다: 라틴·한글·아랍을 섞은 글, 두 크기, 외곽선 하나.
5. self-test: 세 문자의 family·style이 에셋의 것인지, 레이블의 글리프가 기본 글꼴의 face를 하나도 쓰지 않는지, 라틴의 폭이 기본 글꼴과 다른지, 쿠킹의 배치(패키지·sidecar)가 로딩 방식과 맞는지 본다. 한글의 폭은 보지 않는다. NanumGothic은 Regular와 ExtraBold의 한글 폭이 같다(0.94 em).

### 14.8 자기 교차 풀기(FT4f, FT2f를 합침)

**문제.** 윤곽 하나가 자기 자신과 교차하는 글리프는 거리장에서 교차 자리에 홈이 생긴다. msdfgen의 `overlapSupport`는 서로 다른 윤곽의 겹침만 다룬다. Roboto Regular의 단순 글리프 1,972개 가운데 198개가 이렇고, 영문자·숫자에서는 `e B P R 6 9`다. 모든 글리프에 `OVERLAP_SIMPLE`이 켜져 있어 그 표시로는 가릴 수 없다.

**쿠킹하지 않고, 윤곽을 뽑은 뒤 푼다.** UE가 윤곽을 쿠킹 데이터에 담는 까닭은 푸는 도구(Skia)가 에디터에만 있기 때문이다. Rocks는 푸는 함수를 `TextLayout`에 자체로 만들고 `GlyphCache::GeometryOf`가 뽑은 바로 뒤에 한 번 부른다. 에디터·Tryout·쿠킹 게임이 같은 결과를 내고, `FontFace`의 geometry bulk와 너겟 키가 필요 없다. 글자 배치에 글꼴 파일이 늘 필요하므로 geometry를 담아도 원본 byte를 뺄 수 없다. UE 프로젝트 설정 `bEnableDistanceFieldFontRasterization`에 대응하는 설정도 두지 않는다. 거리장을 쓸지는 face의 `distanceField.enabled`와 `ui.font.distance_field_enable`·`ui.font.distance_field_mode`가 정한다.

생성 작업 안에서 풀지 않는다. 자리표시와 최종 거리장의 상자가 달라지면 교체가 버려져 자리표시가 남는다. backend의 `ExtractGeometry`는 글꼴 단위 그대로를 준다는 계약을 지킨다.

**형식.** 저장하지 않으므로 `GeometryPoint`를 실수(`float`)로 바꾼다. 교점을 정수로 반올림하면 거의 수평인 획(Roboto Italic `e`)이 크게 어긋나고 만나지 않던 꼭짓점이 뚫고 나온다. 쓰는 곳이 시험뿐인 `WriteGlyphGeometry`·`ReadGlyphGeometry`와 형식 버전은 지운다.

**함수.** `Result<GeometryResolution> ResolveGlyphGeometry(GlyphGeometry& geometry) noexcept`(`TextLayout/GlyphGeometryResolve.h`). 값은 셋이다.

| 값 | 뜻 |
|---|---|
| `Unchanged` | 풀 것이 없다. 점이 하나도 바뀌지 않았다 |
| `Resolved` | 푼 윤곽으로 바꿨다 |
| `Unresolved` | 풀지 못해 원본을 그대로 두었다 |

실패는 `OutOfMemory`뿐이고 입력은 그대로다. `GeometryOf`는 그때 cache에 넣지 않아 다음에 다시 한다. `Unresolved`는 `GlyphCacheStats::unresolvedOutlines`에 세고 cache마다 한 번 영어 경고(face·글리프 번호)를 남긴다. 화면은 지금과 같다.

**채움 규칙은 nonzero다.** 비트맵 글자(FreeType)와 같고, UE의 최종 결과도 같다(Skia `Simplify`를 원본 방향과 기본 채움 규칙으로 부른다). 서로 다른 윤곽끼리의 교차도 UE처럼 함께 푼다.

**순서.** 계산은 double이다.

1. edge마다 곡선을 만든다. 제어점이 한 직선 위에 있으면 선분으로 본다. x·y 극값에서 단조 조각으로 나눈다(계산용이며 결과에 남지 않는다).
2. 상자가 겹치는 조각 쌍의 교점을 찾는다. 같은 edge의 조각끼리도 본다(3차 곡선의 고리). 선분끼리는 바로 풀고 서로의 끝점이 상대 위에 있는지도 본다(T자, 같은 선 위의 겹침). 곡선은 평평해질 때까지 반으로 나눠 선분으로 풀고 Newton으로 다듬는다. 점이 모두 같거나 뒤집어 같은 edge는 건너뛴다(4가 묶는다).
3. 교점은 꼭짓점 번호가 된다. 1/64 단위 안의 점은 같은 꼭짓점이고 원본 끝점의 좌표가 이긴다. 두 곡선이 함께 쓰는 끝점은 자르지 않는다. 그 밖에서 다시 만나는 이웃 edge는 자른다. 되돌아간 가시도 여기서 겹친 구간으로 잘린다.
4. edge를 자른 조각 가운데 두 꼭짓점과 지나는 자리가 같은 것을 한 묶음으로 합치고 방향의 합을 센다. 한 점으로 줄어든 조각만 버린다. 시작과 끝이 같아도 고리는 남긴다.
5. 조각의 양쪽 회전수를 센다. 접선과 더 직각인 축으로 광선을 쏘고, 단조 조각을 반열린 구간으로 센다. 같은 묶음은 광선에서 빼고 방향의 합으로 더한다. 갈림이 없는 꼭짓점으로 이어진 조각은 결과가 같으므로 가장 긴 조각에서 한 번만 센다.
6. 한쪽만 채워진 조각을 남기고 채움이 오른쪽에 오게 방향을 맞춘다. 자른 것도 합친 것도 없고 방향이 이미 한결같으면 `Unchanged`다. 전체가 뒤집힌 글리프는 여기 든다(생성이 뒤집는다).
7. 꼭짓점 번호로 이어 닫는다. 꼭짓점마다 들어온 수와 나간 수가 같아야 한다. 나갈 조각이 여럿이면 채움 쪽으로 가장 급히 도는 것을 고른다. 이어진 조각이 같은 edge면 다시 합치고, 자르지 않은 edge는 원래 점을 그대로 쓴다. 두께가 거의 없는 윤곽은 버린다.
8. 검사: 원본·결과·교점의 꼭짓점 높이 사이마다 가로 줄을 긋고 원본과 결과의 채움이 다른 구간을 찾는다. 줄은 128개까지이고 더 많으면 고르게 건너뛴다. 높이 차이가 1/16 단위 이하인 사이는 보지 않는다. 1/64 단위보다 좁은 구간은 넘어간다. 그 구간의 가운데가 원본 경계에서 1/16 단위 안이면 넘어가고, 아니면 `Unresolved`다. 가로 길이로 재지 않는 까닭은 거의 수평인 변에서 작은 높이 차이가 긴 구간이 되기 때문이다.

좌표가 int16 범위를 넘거나, 7에서 수가 맞지 않아도 `Unresolved`다.

**일의 상한.** 글자를 그리는 스레드가 cache 잠금 안에서 부르므로 글리프 하나의 일을 묶는다. 하나라도 넘으면 `Unresolved`다. 상한이 구간 쌍마다만 있으면 망가진 글꼴이 쌍의 수로 초 단위를 잡을 수 있다.

| 상한 | 값 | 막는 것 |
|---|---|---|
| 단조 구간 수 | 8,192 | 쌍 검사와 회전수 세기(구간 수의 제곱) |
| 나누는 횟수의 합(건너뛴 같은 edge 쌍 포함) | 262,144 | 나란히 가는 곡선, 같은 선을 오가는 edge |
| 교점 수 | edge 수 + 2,048 | 촘촘한 격자. 이웃 edge가 함께 쓰는 끝점은 edge 수로 친다 |
| 8항에서 원본 채움을 다시 세는 횟수 | 1,024 | 채움이 다른 좁은 구간이 많은 윤곽 |

일부러 만든 글리프 21개(오가는 선분 32,000개, 나란한 곡선 1,000개, 한 점을 지나는 고리 2,700개, 무작위 곡선 2,000개 등)에서 가장 오래 걸린 것이 약 21 ms다(최적화한 작은 실행 파일).

**완료 조건.** `Gallery-DistanceFieldText`의 `e`에 홈이 없음. 저장소 글꼴 전체의 풀지 못한 글리프가 0이거나 번호와 까닭을 적음. 글리프마다 푸는 시간의 평균과 최댓값(Development)을 재고 적음. 부르는 곳이 글자를 그리는 스레드이고 cache 잠금 안이므로 생성 시간의 비율이 아니라 절대 시간으로 본다.

**잰 값(2026-12-30, 작은 시험 실행 파일).** 시험 글꼴 14개의 글리프 52,000여 개를 모두 풀었고 채움이 달라진 것은 없다. 무작위 윤곽 20,000개에서도 채움이 틀린 것은 없고, 접힌 곡선 149개가 상한에 걸려 원본으로 남았다. 아래는 글리프마다의 평균(ms)이다. 푸는 코드만 최적화했고 나머지는 Debug라 서로의 비율은 참고만 한다. Development의 값과 갤러리 화면은 묶음 빌드 뒤에 적는다.

| 글꼴 | 추출 | 풀기(최댓값) | 자리표시 | MTSDF 생성 |
|---|---|---|---|---|
| Roboto Regular | 0.08 | 0.11 (2.7) | 0.28 | 3.6 |
| Roboto Italic | 0.07 | 0.12 (0.7) | 0.27 | 3.8 |
| NanumGothic ExtraBold(한글) | 0.16 | 0.21 (1.1) | 0.82 | 17.6 |

### 14.9 5장과 다르게 정한 것

| 5장 | 여기 | 까닭 |
|---|---|---|
| Font를 임포트가 만든 출력으로 봄 | 임포트 기록에 묶이지 않는 독립 에셋 | UE와 같다. 묶으면 재임포트의 고아 경고와 삭제 거부가 생긴다 |
| 하위 face가 줄면 그 Font들에 진단 | FontFace 재임포트가 경고하고, 쿠킹이 그 Font를 거부한다. 에디터 실행은 다른 face로 넘어간다 | 임포트가 참조자를 모두 열어 고치지 않는다 |
| `subFaceCount`는 저장하지 않고 로드 뒤 센다(4장) | `EditorOnly`로 저장하고 임포트가 채운다 | 14.4절 |
| backend로 검사(쿠킹도) | 상태 없는 `FontFileInspector`를 임포트에만 | ICU 초기화와 스레드 제약이 없다. 쿠킹은 임포트가 검사한 byte를 옮기기만 한다 |
| 쿠킹이 빈 참조 규칙(FP6)을 기다림 | 지금 규칙으로 됨 | 로더가 이미 빈 참조를 받는다 |
| 쿠킹 때 거리장 geometry를 만들어 담음 | 담지 않고 실행 중에 풀어 씀 | 14.8절 |
| 열지 못한 파일은 `InvalidFormat` | `InvalidSource` | 다른 임포터와 같은 진단이다 |
| 필수 테이블 넷을 검사 | 연 뒤에 `head`·`hhea`·`maxp`와 글리프 수, 유니코드 문자 맵을 봄. 글자에 쓰는 테이블이 파일 끝을 넘는지는 직접 봄 | 14.4절 |
| 기호 글꼴을 말하지 않음 | 기호 문자 맵만 있는 글꼴은 거부 | 실행에서 글자가 나오지 않는다 |
| 두 처리기의 에셋 너겟 키 | 너겟을 쓰지 않음 | byte를 옮기기만 하므로 패키지 cookKey로 충분하다 |
| 같은 SHA-256이면 재임포트가 아무것도 하지 않음 | 임포트 서비스의 공용 규칙을 따름(다시 넣고 저장) | 옵션이나 임포터 판이 달라졌을 수 있고, 다른 에셋과 같다 |
| 하위 face별 entry 이름은 style | 겹치면 "family style", 그래도 겹치면 번호 | 14.4절 |

### 14.10 결정한 것과 남긴 것

- 서버 판정은 `graphicsBackends`가 비었는지로 한다(메시와 같다). `TargetProfile`에 소리·그림 데이터 칸을 따로 두는 안은 칸 하나가 모든 에셋의 cookKey를 바꾸고, 지금 두 값이 갈리는 프로파일이 없어 고르지 않았다.
- Font의 저장 뒤 검사 결과를 FontFace 재임포트가 고치지 않는다. 그 Font는 쿠킹이 이름을 들어 거부하고, 편집기(UT4)가 보인다.
- 교차 검증(독립 설계, 반례)을 반영했다: 실행 취소 기록, 예약 경로, 긴 이름, 앞부분 읽기를 버리고 수를 저장, 검사 함수의 상태 없애기, 묻지 않은 칸, 갤러리 쿠킹 목록.

### 14.11 시험

- **FT4a**: 새 임포트의 독립 에셋에 기록과 ImportOwner가 없음, 저장 차례와 실패마다의 되돌리기(할당·파일 쓰기), 이름 규칙(차 있음·별칭·열린 새 패키지·디스크에만 있음·예약 경로·64 byte에 가까운 이름), `SkipExisting`, 재임포트에서 거부, 상한, 묶음 임포트, 재임포트에 고아 경고가 없음, Font가 다른 face를 가리키면 처음 FontFace를 지울 수 있음, 임포트 → 실행 취소 → 다시 하기(Replace 묶음 포함, EditorTests).
- **FT4b**: 확장자 넷과 내용 판정, 어긋난 확장자의 경고, 잘린 파일을 byte마다, WOFF 거부, 글꼴이 아닌 파일, 검사 함수 없음, 다른 스레드의 검사, face의 offset이 큰 collection, 옵션 셋, `entryPerSubFace`의 이름 겹침, 재임포트가 설정과 Font를 건드리지 않음(지운 Font가 되살아나지 않음), face 수 줄어듦, 손상된 새 원본이면 기존 에셋 그대로, 검사 중 할당 실패는 손상이 아니라 `OutOfMemory`.
- **FT4c**: 로딩 방식 셋의 배치와 압축 여부, 쿠킹 → 로드 → 글자 재기, 서버 쿠킹의 빈 참조와 로드, 검사의 거부와 로그, 번호 초과와 `subFaceCount` 0·불일치, 준비 스레드에서 쿠킹, 실패 뒤 에디터 객체 그대로, 두 번 쿠킹의 byte 같음, FontFace가 바뀌면 Font를 다시 쿠킹.
- **FT4d**: 창의 칸과 처음 값, 안내 글, 나머지에도 적용(다른 임포터가 섞임, 단일 뒤의 collection은 다시 물음, 고른 No가 뒤 파일에 적용됨, 끄면 다시 물음, 후보에 없는 값, 중간 취소, 다음 임포트에 남지 않음), 새 Font, 열린 패키지가 가리키는 주 출력의 재임포트(값·옵션·실행 취소·저장하지 않은 편집·끌기 중 거부, 편집 기반이 없으면 지금처럼 거부).
- **FT4e**: `ui-gallery-content`(에셋 넷과 임포트 기록, 로딩 방식, 조합 글꼴의 구간과 하위 face 번호, 다시 부르면 거부, `--replace`, 원본이 없을 때의 되돌리기), 14.7절 5항과 스냅샷 직접 확인.
- **FT4f**: 한 윤곽이 도는 8자, 같은 방향으로 두 번 감은 고리, 3차 곡선 하나의 고리, 겹친 두 상자(같은 방향·반대 방향), 같은 방향의 안쪽 윤곽은 채움, 반대 방향이면 구멍, 전체가 뒤집힌 글리프는 `Unchanged`, 꼭짓점만 닿음, T자, 변의 일부 겹침, 되돌아간 가시, 완전히 같은 두 윤곽(직선·곡선)과 반대 방향 둘(사라짐), 광선이 꼭짓점을 지나는 대칭 모양, 거의 수평인 획의 교차, 교차 없는 글리프는 점까지 그대로, 푼 결과를 다시 풀면 `Unchanged`, 상한(구간·나누는 횟수·교점)과 좌표 초과, 모르는 edge 종류는 원본 그대로와 `Unresolved`, 이웃 점이 많고 교차가 없는 윤곽은 `Unchanged`, 할당 실패마다 입력 그대로, 고정 seed의 무작위 다각형·곡선에서 채움이 같음. backend: Roboto Regular·Italic `e`의 교차 자리 안쪽 거리(풀지 않으면 실패하는 것도 확인), 시험 글꼴 넷(한글은 띄엄띄엄)의 `Unresolved` 0. 할당 하나가 실패하는 모든 경우에 결과가 `OutOfMemory`이거나 온전함(FreeType `fthash.c`의 결함을 찾아 고침). cache: 글리프마다 한 번만 풂, 메모리 부족 뒤 다시 시도, 풀지 못하면 센 값(`ui.font.dump_cache_stats`가 출력)과 경고 한 번.
