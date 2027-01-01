## 16. FT5 세부 설계 — 미리 구운 글꼴 임포터

글꼴 파일 하나에서 미리 구운 `Font`와 페이지 텍스처를 만든다(UE `UTrueTypeFontFactory` — `TTFontImport.cpp`). 5.2절과 4.3.2절을 이 장이 구체화하고, 다르면 이 장을 따른다. 정한 것은 16.9절에 모았다. 독립 설계, 반례, 사실 확인의 세 검증을 반영했다.

UE는 Windows에서 GDI로, 그 밖에서 FreeType으로 굽는다. 아래에서 "GDI 경로", "FreeType 경로"가 이 둘이다. 두 경로는 결과도 결함도 다르다.

### 16.1 범위와 나누기

| 단계 | 내용 | 모듈 |
|---|---|---|
| FT5a | 에셋 형식: 글자 위치와 폭, 페이지 크기, 거리장 반경, 옵션 정리, `Font::importOptions` 제거, 검사 | Font |
| FT5b | 글리프 굽기 함수(계약은 TextLayout, 구현은 TextLayoutBackend) | TextLayout·TextLayoutBackend |
| FT5c | 문자 고르기, 칸 만들기, 페이지 배치, 화소 합성, 임포터 | FontTools |
| FT5d | 제품 임포터 묶음과 호스트 연결, 사라진 페이지의 재임포트(16.8절), 문서 | ProductAssetImporters·호스트·AssetDatabase |

쓰는 곳(`TextRenderComponent` CM5, Canvas FP5, 머티리얼 `FontSample`)은 이 단계에 없다. 편집기 화면은 UT4다. 이 단계의 사용법은 명령이다.

```text
asset-import /Game/Fonts/Title Raw/Fonts/Roboto-Bold.ttf --importer=prebaked_font --height=48
asset-import /Game/Fonts/Hud --source.source=Raw/Fonts/Noto.otf --source.characters:ui=Raw/Text/Hud.txt
             --importer=prebaked_font --height=24 --distanceFieldAlpha=true
asset-reimport /Game/Fonts/Title --height=64
asset-reimport /Game/Fonts/Hud --source.source=Raw/Fonts/NotoBold.otf        (글꼴만 바꿈)
asset-reimport /Game/Fonts/Hud --replace-sources --source.source=Raw/Fonts/Noto.otf
             --source.characters:ui=Raw/Text/Hud.txt --source.characters:shop=Raw/Text/Shop.txt
                                                                            (문자 파일을 더하거나 뺌)
```

### 16.2 입력과 설정이 있는 곳

- **입력은 글꼴 파일이다.** 임포트 원본(역할 `source`)으로 받는다. 경로, 해시, 재임포트 판정을 임포트 기록이 맡는다. 그래서 옵션의 `face`와 `sourceFile`은 없앤다. 임포터는 다른 에셋의 bulk를 읽을 수 없고, FontFace도 파일 byte를 그대로 담을 뿐이라 결과가 같다. 편집기가 FontFace에서 바로 굽는 명령(UT4)은 그 에셋의 임포트 원본을 쓰고, 원본 파일이 없으면 내보낸 파일을 쓴다.
- **문자 파일도 임포트 원본이다.** 접두 역할 `characters:<이름>`으로 여러 개를 받는다(UE는 폴더와 와일드카드). 옵션의 `charactersFile`은 없앤다. 문자 파일이 바뀌면 재임포트가 안다. 형식은 UTF-8이고 BOM이 있어도 된다. UTF-8이 아니면 `InvalidSource`다. 기록에 있는 문자 파일이 사라졌으면 재임포트는 `MissingSource`로 멈춘다(기존 규칙). 빼려면 `--replace-sources`로 원본을 다시 준다.
- **설정은 임포트 기록 하나에만 있다.** `PrebakedFontImportOptions`는 임포터의 옵션 형식이고, 재임포트는 기록의 옵션 위에 준 값만 바꾼다. `Font::importOptions`는 없앤다. 두 곳에 있으면 에디터에서 고친 값과 기록의 값 가운데 어느 것이 맞는지 정할 수 없다. 텍스처 등 다른 임포터와 같은 방식이다. UE는 Font에 저장한다.
- 기록에는 사용자가 준 값을 그대로 남긴다. UE는 거리장이 켜지면 강제로 바꾼 값(안티앨리어싱 끔 등)을 저장해, 거리장을 다시 끄면 원래 설정이 사라져 있다.
- 임포터 이름은 `prebaked_font`다. 기본 확장자는 두지 않는다. `ttf` 등은 `font_face`가 맡고, 이 임포터는 이름으로 고른다. `readableExtensions`에 네 확장자를 적는다. `fillsExistingAsset`은 끈다. 켜면 조합 글꼴로 만든 Font에 원본을 넣는 순간 미리 구운 글꼴로 바뀐다.
- 파일 형식은 `text::ReadFontFileInfo`로 판정한다. `FontFileInspector`는 쓰지 않는다. 그 검사는 유니코드 문자 맵이 없는 face가 하나라도 있으면 파일을 거부하므로 기호 글꼴을 구울 수 없다.

### 16.3 에셋 형식(FT5a)

`FontCharacter`에 두 칸을 더한다.

| 칸 | 뜻 | UE |
|---|---|---|
| `horizontalOffset: int32` | 펜 자리에서 글자 칸 왼쪽까지의 거리(오른쪽이 양수) | 없음 |
| `advance: float` | 다음 글자까지 펜이 나아가는 거리(화소, `kerning` 전). 마스크 글꼴은 늘 정수다 | 없음 — `USize`를 씀 |

UE는 칸의 폭을 그대로 나아가는 거리로 쓴다. GDI 경로의 안티앨리어싱한 글자는 칸이 잉크 폭 + 1이라 글자 사이가 글꼴의 값과 다르다. FreeType 경로는 나아가는 거리만큼만 칸을 잡고 왼쪽 여백을 버려, 넘친 획이 옆 칸에 들어간다. UE 소스에도 "글리프 원점과 나아가는 거리를 제대로 지원할 것"이라는 할 일이 적혀 있다. 칸은 잉크만 담고 위치와 폭은 따로 적는다. UE 형식의 글꼴을 들일 때는 `horizontalOffset` = 0, `advance` = `USize`로 옮기면 같은 결과다.

`PrebakedFontData`에 두 칸을 더한다. 쿠킹한 게임에도 남는다.

| 칸 | 뜻 | UE |
|---|---|---|
| `pageInfos: Array<FontPageInfo>` | `pages`와 같은 순서의 `{ width, height, sourceHash(EditorOnly) }`. 구운 페이지의 크기(화소)와 원본 화소의 해시다 | 텍스처의 `GetImportedSize` |
| `distanceFieldRadius: float` | 거리장이 0이나 1에 닿는 거리(화소). 0이면 페이지는 마스크다 | 실행 중에 `ImportOptions`를 읽음 |

- **UV는 `pageInfos`의 크기로 나눈다.** 쿠킹한 텍스처의 크기로 나누지 않는다. 최대 크기나 LOD 설정이 페이지를 줄이면 모든 글자가 어긋난다.
- 쿠킹한 게임이 페이지가 거리장인지 알아야 셰이더를 고른다. 텍스처 압축 설정으로는 가릴 수 없다. `alphaOnly` 마스크도 같은 설정을 쓴다. 반경을 알면 외곽선과 광채의 두께를 화소로 정할 수 있다.

**그리는 규칙.** `penX`와 줄 위쪽 `lineTop`에서, 칸의 왼쪽 위는 `(penX + horizontalOffset, lineTop + verticalOffset)`이고 크기는 `(sizeU, sizeV)`다. 그린 뒤 `penX += advance`이고, 다음 문자가 있고 공백류가 아니면 `kerning`을 더한다(UE와 같다). 배율은 모든 값에 곱한다. 칸이 비었으면(`sizeU` = 0) 그리지 않고 나아가기만 한다.

**없는 문자.** `codePointMap`은 늘 채우고 구운 문자만 넣는다. 표에 없는 문자는 U+007F의 칸으로 그린다. 범주가 Cc·Cf인 문자(줄바꿈, 폭 없는 문자)는 표에 없으면 그리지 않고 지나간다. 임포터는 U+007F의 칸을 늘 만든다. 다음 가운데 **잉크가 있는** 첫째다.

1. 글꼴의 U+007F 글리프
2. `.notdef`(글리프 0)
3. 임포터가 그리는 빈 네모: 폭 `max(3, round(height / 2))`, 높이 `max(3, round(height × 0.7))`, 선 두께 `max(1, round(height / 16))`, 기준선 위에 서고 좌우 여백은 선 두께다.

셋째가 필요한 까닭은 흔한 글꼴이 앞의 둘을 비워 두기 때문이다(나눔고딕, SimSun). UE는 경로와 글꼴에 따라 공백이나 네모가 되고, 공백이면 글자가 빠진 것을 화면에서 알 수 없다.

**그 밖의 칸.** `emScale` = 1024 / `height`. `ascent`·`descent`·`leading`은 em을 1024로 본 값이고 `descent`는 양수다(UE와 같다). `ascent`는 정수 화소로 반올림한 값에서 낸다. 칸의 `verticalOffset`이 그 줄 위쪽에서 잰 값이기 때문이다. 문자는 65,536개까지다(`codePointMap`의 값이 `uint16`).

**검사.** `ValidateFont`에 다음을 더한다.

| `FontIssue::Kind` | 조건 | 쿠킹 |
|---|---|---|
| `CharacterMetricNotFinite` | `advance`가 유한하지 않음 | 거부 |
| `PageInfoMismatch` | `pageInfos`와 `pages`의 수가 다름, 크기가 1 미만 | 거부 |
| `CharacterOutsidePage` | 칸이 `pageInfos`의 크기를 벗어남 | 거부 |
| `InvalidDistanceFieldRadius` | 음수이거나 유한하지 않음 | 거부 |
| `PageSizeChanged` | 페이지 텍스처의 원본 크기가 `pageInfos`와 다름(에디터) | 거부 |
| `PageContentChanged` | 크기는 같고 원본 화소의 해시가 다름(에디터) | 경고 로그 |

끝의 둘은 **복제한 Font** 때문이다. 페이지는 다른 패키지라서 Font를 복제하면 두 Font가 같은 페이지를 가리킨다. 원본을 다시 구우면 사본의 문자 표가 틀린 자리를 가리킨다(UE는 텍스처가 Font 안에 있어 생기지 않는다). `PageContentChanged`는 잘못이 아니라 알림이다. 사용자가 페이지를 내보내 손질한 뒤 다시 넣는 것은 정상 작업이다(5.5절).

**옵션의 범위.** 텍스트 대입과 기록은 `Min`·`Max`를 지키지 않으므로 임포터가 모두 본다. 벗어나거나 유한하지 않으면 `InvalidImportOption`이고 로그가 옵션 이름과 범위를 적는다. 거리장을 껐으면 거리장의 칸은 보지 않는다.

| 칸 | 범위 | 바뀜 |
|---|---|---|
| `face`·`sourceFile`·`charactersFile` | — | 없앰(16.2절) |
| `subFaceIndex` | 0–65,535 | FreeType은 위 16 bit를 가변 글꼴의 인스턴스 번호로 읽는다 |
| `height` | 1–1024 | `float` → `int32`. UE는 실수로 받아 정수로 반올림한다. 같은 결과에 다른 값을 적을 수 있게 두지 않는다 |
| `foregroundColor` | 0–1 | |
| `pageWidth`·`pageMaxHeight` | 4–8192 | 4의 배수로 올려 쓴다(UE) |
| `padding` | 0–256 | |
| `extendBox` | 0–1024 | 음수를 받지 않는다. 줄이면 잉크가 잘린다 |
| `kerning` | -1024–1024 | |
| `distanceFieldScale` | 2–64 | 2의 거듭제곱으로 올려 쓴다(UE) |
| `distanceFieldScanRadiusScale` | 0–4 | 5.2절의 0–8은 UE 코드가 자르는 값이고, UE 편집 화면의 상한이 4다 |

### 16.4 문자 고르기

굽는 문자는 아래의 합집합이다. code point 순으로 정렬하고 겹치면 하나다.

| 소스 | 문자 |
|---|---|
| `characters` | 글에 든 문자 |
| `characters:` 원본 | 파일에 든 문자. BOM은 뺀다 |
| `unicodeRanges` | 구간 |
| 기본 구간 | 위의 셋이 모두 비었거나, `includeAsciiRange`가 켜졌고 `characters`가 비었을 때 넣는다. `Default` U+0000–U+00FF, `Ansi` Windows-1252에 정의된 문자(U+0000–U+007F, U+00A0–U+00FF, 0x80–0x9F 자리의 27자), `Symbol` U+0020–U+00FF |

- **`characters`는 명시한 목록이다.** 주면 기본 구간을 넣지 않는다. `0123456789`를 주면 숫자만 굽는다. UE도 `Chars`를 주면 0–255 가운데 거기 없는 문자를 굽지 않는다. 다만 UE는 `Chars`와 파일을 함께 주면 `Chars`의 U+0100 이상을 굽지 않고, 굽지 않은 0–255도 문자 표에 넣어 빈 칸을 가리킨다. 이 둘은 따르지 않는다.
- 뒤집힌 구간과 U+10FFFF를 넘는 구간은 `InvalidImportOption`이다. UE는 뒤집힌 구간을 말없이 버린다. 대리 code point(U+D800–U+DFFF)는 구간 안에 있어도 건너뛴다.
- `printableOnly`면 유니코드 범주가 Cc, Cf, Cs, Cn, Zl, Zp인 문자를 뺀다(Core `GetGeneralCategory`). 사용자 정의 영역(Co)은 남긴다. 아이콘 글꼴이 쓴다. UE의 `iswprint`는 OS마다 판정이 다르다.
- U+007F는 위의 규칙과 관계없이 늘 굽는다(16.3절). 아래의 수를 셀 때는 넣지 않는다.
- 글꼴에 없는 문자는 칸을 만들지 않는다. 이름을 대고 고른 문자(`characters`와 문자 파일)가 없으면 경고 `FontCharactersMissing`(detail = 수)과 앞의 여덟 개를 적은 로그를 남긴다. 범주가 Cc·Cf인 문자는 세지 않는다. 구간에서 빠진 것은 로그(Info)에 수만 적는다. 구간에는 글꼴이 갖지 않는 문자가 늘 있다. UE의 FreeType 경로는 공백을 구워 넣고, GDI 경로는 글꼴의 기본 글리프를 굽는다. 어느 쪽도 알리지 않는다.
- 글리프는 있지만 잉크가 없는 문자 가운데 공백류(Zs, Zl, Zp)와 Cc·Cf가 아닌 것은 로그(Info)에 수를 적는다. FreeType이 그리지 못하는 컬러 글꼴(COLRv1)에서 생긴다.
- 구운 문자가 하나도 없으면 `InvalidSource`(오류 `NotFound`), 65,536개(U+007F 포함)를 넘으면 `InvalidImportOption`(오류 `CapacityExceeded`)이다. 구운 칸으로 센다.

**기호 글꼴.** Wingdings처럼 유니코드 문자 맵이 없는 글꼴은 문자를 U+F020–U+F0FF에 둔다. `Symbol`이면 기호 문자 맵(플랫폼 3, 인코딩 0)을 고르고, U+0100 아래의 문자는 0xF000을 더한 자리를 먼저, 없으면 그 자리를 찾는다. 문자 표의 키는 사용자가 고른 문자(U+0100 아래)다.

### 16.5 글리프 굽기(FT5b)

계약은 `TextLayout/FontGlyphBaker.h`에, 구현 `BakeFontGlyphs`는 TextLayoutBackend에 둔다. `FontFileInspector`처럼 호스트가 함수를 넘긴다. ICU 데이터가 필요 없고 상태가 없다.

```cpp
struct FontBakeRequest {
    int32 subFaceIndex = 0;
    uint32 pixelHeight = 16;       // em의 화소 수(1–4096)
    bool antialiasing = true;
    bool hinting = true;           // 거리장은 끈다
    bool bold = false;             // 굵은 face면 그대로, 아니면 합성한다
    bool italic = false;
    bool symbolCharacters = false;
    Span<const uint32> codePoints; // 오름차순, 겹치지 않음
};

// 화소. ascender는 위가, descender는 아래가 양수다. underlineCenter는 기준선에서 밑줄의 가운데까지로
// 아래가 양수다.
struct FontBakeMetrics {
    float ascender, descender, lineGap, underlineCenter, underlineThickness;
};

struct BakedGlyph {
    uint32 codePoint = 0;
    usize index = 0;               // codePoints 안의 번호(.notdef는 codePoints의 수)
    bool isMissingGlyph = false;   // .notdef다. codePoint는 U+007F이고 맨 끝에 한 번 온다
    float advance = 0;
};

class FontBakeSink {
public:
    virtual Result<void> Begin(const FontBakeMetrics& metrics) noexcept = 0;
    // bitmap은 Alpha이고, 옮겨 가도(Move) 된다.
    virtual Result<void> Add(const BakedGlyph& glyph, GlyphBitmap& bitmap) noexcept = 0;
};

// 굽지 못한 까닭이다. sink의 오류와 할당 실패면 problem이 None이다.
struct FontBakeFailure { FontBakeProblem problem; uint32 codePoint; };

using FontGlyphBaker = Result<void> (*)(Allocator& allocator, Span<const uint8> bytes,
                                        const FontBakeRequest& request, FontBakeSink& sink,
                                        FontBakeFailure& failure) noexcept;
```

| `FontBakeProblem` | 오류 | 임포트 진단 |
|---|---|---|
| `UnreadableFont`(열리지 않음) | `CorruptData` | `InvalidSource` |
| `UnreadableGlyph` | `CorruptData` | `InvalidSource` |
| `NoUnicodeCharacterMap` | `Unsupported` | `InvalidSource`(기호 문자 맵이 있으면 로그가 `Symbol`을 쓰라고 알린다) |
| `SubFaceOutOfRange` | `InvalidArgument` | `InvalidImportOption` |
| `NoSymbolCharacterMap` | `Unsupported` | `InvalidImportOption` |
| `NeedsOutlines`(윤곽 없는 글꼴의 합성 기울임) | `Unsupported` | `InvalidImportOption` |
| `StrikesTooSmall` | `Unsupported` | `InvalidImportOption` |
| `GlyphTooLarge` | `CapacityExceeded` | `InvalidImportOption` |

- 글리프를 하나씩 넘긴다. 거리장은 크게 그린 글리프를 받자마자 줄이므로, 글자가 수만 개여도 큰 비트맵은 하나만 산다. 없는 문자는 넘기지 않는다. sink의 오류는 그대로 돌아온다(취소 포함).
- 크기는 em의 화소 수다. UE와 같이 72 DPI로 본다. 실행 중의 글자 크기(`ComputeFontPixelSize`)는 96 DPI의 포인트라 다르다.
- hinting은 `FontHinting::Default`와 같은 플래그(6.2절 표)다. 끄면 윤곽을 그대로 그린다. 안티앨리어싱을 끄면 MONO다.
- 합성 굵게는 `FT_GlyphSlot_Embolden`, 기울임은 `FT_GlyphSlot_Oblique`다. face의 style이 이미 굵거나 기울었으면 합성하지 않는다. `advance`는 합성 뒤의 값이다. UE의 FreeType 경로는 굵게와 기울임을 무시한다.
- **윤곽이 없는 글꼴**은 정해진 크기(strike)만 있다. 높이가 `pixelHeight`와 같은 strike, 없으면 그보다 큰 것 가운데 가장 작은 것을 `FT_Select_Size`로 골라 줄여 쓴다. 더 작은 것뿐이면 `StrikesTooSmall`이고 로그가 있는 크기를 적는다. 실행 중의 글자는 작은 strike를 키워 쓰지만, 구운 글꼴은 흐린 글자를 배포하게 되므로 하지 않는다. strike에는 `antialiasing`이 듣지 않는다.
- **컬러 글꼴.** 윤곽이 있으면 컬러를 읽지 않는다(`FT_LOAD_COLOR`를 뺀다). 윤곽이 없으면 컬러로 읽어 A만 옮긴다. 컬러를 빼고 읽으면 FreeType이 BGRA를 알파가 아니라 어두운 정도로 바꾸므로, 흰 이모지가 투명해진다.
- **큰 글리프.** 그리기 전에 윤곽의 상자로 크기를 본다. 한 변이 16,384이거나 화소가 32M을 넘으면 `GlyphTooLarge`다. FreeType의 래스터는 폭 32,767, 겹친 윤곽이면 8,191에서 실패하므로 그 오류(`Raster_Overflow`)도 같은 까닭으로 옮긴다. 옵션의 잘못을 글꼴 손상으로 알리지 않기 위해서다.
- 가변 글꼴은 기본 인스턴스를 굽는다. 로그(Info)로 알린다.
- `FontRaster.cpp`에서 읽은 글리프를 비트맵으로 바꾸는 부분(`RasterizeLoaded`)을 내부 헤더로 꺼내 함께 쓴다. 실행 중의 글자 래스터는 바뀌지 않는다.

### 16.6 칸 만들기와 페이지 배치(FT5c)

**칸.** 글리프마다 잉크 상자를 구하고 아래 순서로 넓힌다. 좌표는 펜과 기준선에서 잰 화소다. 크기는 `int64`로 셈하고 할당 전에 상한을 본다.

1. 잉크 상자: 비트맵의 위치와 크기.
2. `underline`이면 가로 `[0, ceil(advance + max(kerning, 0)))`의 띠를 합친다. 두께 `t`는 `max(1, round(underlineThickness))`, 위쪽은 기준선 아래로 `round(underlineCenter - t / 2)`다. 이웃 글자의 밑줄이 이어지고, 공백에도 밑줄이 생긴다. UE는 GDI 경로의 안티앨리어싱한 글자와 FreeType 경로에서 밑줄이 나오지 않는다.
3. `dropShadow`면 오른쪽과 아래로 1 넓힌다.
4. `extendBox`만큼 넓힌다. 칸의 위치도 함께 옮겨 글자가 밀리지 않는다. UE는 위치를 옮기지 않아 위로 넓히면 글자가 아래로 내려간다.

칸의 `sizeU`·`sizeV`는 4까지의 크기, `horizontalOffset`은 왼쪽, `verticalOffset`은 `round(ascender)`에서 위쪽을 뺀 값이다. 둘 다 음수일 수 있다. 1과 2에서 잉크도 밑줄도 없으면(공백) 칸은 0×0이고 페이지에 자리를 쓰지 않는다. 이때 3과 4는 하지 않는다.

`advance`는 정수로 반올림한다. 합성 굵게는 소수를 더하는데, 그대로 두면 둘째 글자부터 화소 사이에 놓여 배율 1에서도 흐려진다. 거리장은 반올림하지 않는다(16.7절).

**배치.** 모든 칸을 만든 뒤 code point 순으로 왼쪽에서 오른쪽, 위에서 아래의 줄로 채운다(UE와 같은 선반 방식). 페이지 가장자리와 칸 사이에 `padding`을 둔다.

- 칸이 오른쪽에 들어가지 않으면 다음 줄, 아래에 들어가지 않으면 다음 페이지다. 새 페이지의 첫 줄 높이는 그 칸의 높이에서 시작한다. UE는 0에서 시작해, 그 칸이 줄에서 가장 크면 다음 줄과 겹친다.
- 페이지 높이는 쓴 만큼(아래 `padding` 포함)을 4의 배수로 올린다. UE는 아래 `padding`을 빼고 올린다.
- 칸 하나가 `padding`을 더해 페이지보다 크면 `InvalidImportOption`이다. 로그가 문자와 필요한 `pageWidth`와 `pageMaxHeight`를 함께 적는다. UE는 하나만 알려 두 번 고치게 한다.
- 페이지는 256까지(`pageIndex`가 `uint8`), 모든 페이지의 화소 합은 256M(1GB)까지다. 넘으면 `InvalidImportOption`(오류 `CapacityExceeded`)이고 화소를 만들기 전에 끝낸다. UE는 번호가 넘쳐 다른 페이지를 가리킨다.
- 구운 문자가 모두 빈 칸이어도 U+007F의 칸이 있으므로 페이지는 늘 하나 이상이다.

배치는 정수 계산뿐이라 같은 비트맵이면 어디서나 같다.

### 16.7 거리장

`distanceFieldAlpha`면 `height × distanceFieldScale` 크기로 그려 부호 거리를 재고 `height` 크기로 줄인다. 거리는 공용 함수 `raster::BuildSignedDistanceField`(RasterCodec — UI 유리와 텍스처 거리장이 쓴다)로 잰다. 새로 만들지 않는다.

- 안티앨리어싱을 켜고 hinting을 끄고 그린다. 이 함수는 부분 덮임에서 경계의 자리를 찾는다. UE의 GDI 경로는 1 bit 그림을 쓰고, FreeType 경로는 조금이라도 덮인 화소를 모두 안쪽으로 보아 획이 굵어진다.
- `dropShadow`와 `foregroundColor`는 결과에 쓰이지 않는다(UE와 같다 — 거리장은 셰이더가 그림자와 색을 만든다). `dropShadow`가 켜져 있으면 로그(Info)로 알린다.
- `padding`은 4 이상으로 올려 쓴다(UE와 같다).
- **칸은 잉크보다 1화소씩 넓다.** 큰 그림에서 기준선과 펜을 원점으로 잰 상자를 배율의 배수로 바깥쪽으로 넓히고, 줄인 화소로 1을 네 변에 더한 것이 칸이다. 위치도 함께 옮긴다. 넓히지 않으면 `E`처럼 아래가 기준선에 딱 맞는 글자의 칸이 값 0.5에서 끝나, 가장자리의 매끄러운 바깥 절반이 사라진다. UE는 가까운 쪽으로 반올림해 획이 잘릴 수 있다. 이 뒤에 `extendBox`를 더한다.
- 글리프마다 따로 잰다. 칸의 둘레로 `padding`의 절반(내림)까지 거리를 더 적는다. 칸 가장자리의 화소를 보간할 때 값이 끊기지 않고, 이웃 글자의 거리가 섞이지도 않는다. 이 여백은 `sizeU`에 들지 않는다. 외곽선이나 광채처럼 먼 거리가 필요하면 `extendBox`로 칸을 넓힌다.
- 밑줄은 줄인 화소로 셈한 자리와 두께(16.6절, 두께 1 이상)에 배율을 곱해 큰 그림에 그린다. 띠는 여백 끝을 지나 `min(두께 / 2, 반경)`을 올린 수에 1을 더한 화소만큼 더 그려서 재고, 더 그린 부분은 버린다. 거리 함수는 격자 밖을 빈 곳으로 보므로, 여백 끝에서 멈추면 굵은 띠의 깊이가 칸마다 양끝에서 얕아져 이음매가 보인다.
- 줄인 화소의 거리는 그 화소의 중심에 닿는 큰 화소 넷의 평균이다. 배율이 짝수라 중심은 늘 네 화소가 만나는 점이다. UE는 오른쪽 아래의 하나만 봐서 반 화소 치우친다.
- 값은 `0.5 - 0.5 × 거리 / 반경`(거리는 안쪽이 음수)을 0–1로 자르고 0–255로 반올림한다. 0.5가 경계, 1이 안쪽이다. 반경은 줄인 화소로 `clamp(height / 2 × distanceFieldScanRadiusScale, 1, 32)`이고 `distanceFieldRadius`에 적는다. 8 bit의 한 단계가 `2 × 반경 / 255`이므로 상한 32에서 1/4 화소다. 상한이 없으면 `height` 512에서 한 단계가 2화소라 획이 흔들린다. 상한에 걸리면 로그(Info)로 알린다.
- UE는 페이지마다 나온 최소와 최대로 나눈다. 같은 글꼴의 페이지끼리도 같은 값이 다른 거리를 뜻하고, 문자를 하나 더하면 모든 글자의 기울기가 바뀐다. 식은 모든 페이지에서 같아야 한다.
- 큰 그림의 em은 4,096 화소까지다. 넘으면 `InvalidImportOption`이고 로그가 쓸 수 있는 가장 큰 배율을 적는다. 글리프 하나의 격자(여백 포함)는 화소 32M까지다. 거리 계산이 화소당 24 byte를 쓰므로 가장 클 때 약 800MB다.
- `emScale`은 `height`로 낸다. `advance`와 metric은 큰 그림의 값을 배율로 나눠 쓴다. `advance`는 정수로 만들지 않는다.

거리장은 float 계산이라 플랫폼 사이의 bit 일치를 약속하지 않는다. 결과를 에셋에 저장하고 쿠킹은 다시 굽지 않으므로 쿠킹의 결정성에는 영향이 없다.

### 16.8 페이지 텍스처와 임포트 차례

페이지는 출력 key `Page0`, `Page1`…의 `Texture2D`다. 경로는 `<Font 경로>_Page0`이다. 원본 형식은 RGBA8이고 **마스크나 거리장은 A 채널**이다.

| | 색 페이지 | `alphaOnly`(그림자 없음) 또는 거리장 |
|---|---|---|
| RGB | `foregroundColor`(sRGB 8 bit), 그림자는 검정 | 흰색 |
| `compressionSettings` | Default | DistanceFieldFont(쿠킹 결과는 A를 담은 단일 채널) |
| `srgb` | 켬 | 끔(켜면 단일 채널이 되지 않는다) |

- 5.2절은 마스크를 R에 두기로 했다. 그때의 텍스처 설계가 `DistanceFieldFont`를 R로 읽었기 때문이다. 지금은 UE처럼 A를 읽는다([압축 단계](../AssetSystem/12-Textures/12.17-CompressionStage.ko.md) TD6). 머티리얼 `FontSample`의 A 출력은 두 경우 모두 샘플의 A다.
- **그림자**는 글자 마스크를 (1, 1) 옮긴 검정이고, 글자를 그 위에 덮는다(over). 글자의 덮임을 `c`, 그림자를 `s`라 하면 알파는 `c + (1 - c) × s`, 색은 `foregroundColor × c / 알파`다. 색은 선형에서 셈한 뒤 sRGB로 바꾼다. 셰이더가 선형에서 섞기 때문이다. UE의 두 식은 틀렸다. 안티앨리어싱을 끄면 화소 대신 배열 번호를 읽어 글자 밖이 거의 모두 검정이 되고, 켜면 글자와 그림자가 겹친 자리의 알파가 넘친다.
- **알파가 0인 화소의 색.** 둘레 여덟 화소에 알파가 있으면 알파로 가중한 평균, 없으면 `foregroundColor`다. 텍스처를 보간할 때 가장자리에 다른 색의 테가 생기지 않게 한다. 밉이 없으므로 한 겹이면 된다.
- 그림자가 있으면 `alphaOnly`는 효과가 없다(UE와 같다). 그림자의 검정을 담을 채널이 없기 때문이다. 로그(Info)로 알린다.
- `foregroundColor`의 알파는 쓰지 않는다(UE와 같다).
- 밉은 없다(`NoMipmaps`). 새 페이지의 `lodGroup`은 UI, `neverStream`은 켬(UE와 같다), 주소 방식은 Clamp다.

**재임포트.**

- 페이지에 매번 쓰는 칸: 원본 화소, `compressionSettings`, `srgb`, `mipGenSettings`. 옵션이 정하므로 옛 값이 남으면 마스크가 틀리게 나온다. 나머지 텍스처 설정은 새로 생긴 페이지에만 쓰고 사용자가 고친 값을 둔다.
- Font에 매번 쓰는 칸은 `prebaked` 전부다. `cacheType`은 새 Font에만 쓴다. 사용자가 OnDemand로 바꾼 Font의 재임포트는 거부한다(UE와 같다 — 진단 `FontNotPrebaked`, [17.6절](17-FontEditor.ko.md)). `scalingFactor`와 조합 글꼴 칸은 고치지 않는다.
- **페이지가 줄면** 남는 패키지는 기존 규칙(에셋 시스템 16.1절)대로 고아 출력 경고를 남기고 지우지 않는다. `asset-orphans-delete`로 지운다. **다시 늘면** 서비스가 같은 이름의 고아를 이 Font의 출력으로 다시 받아 쓴다. AssetId와 사용자의 텍스처 설정이 그대로다.
- **사라진 페이지는 재임포트가 다시 만든다.** 지금은 페이지 파일을 잃으면 Font의 hard 참조가 풀리지 않아 서비스가 재임포트를 `MissingDependency`로 막는다. 고칠 방법이 재임포트뿐인데 막히는 것이므로 서비스를 고친다. 이 기록의 출력을 가리키는 끊긴 참조는 막지 않는다(`FirstUnresolved`의 승인 목록). 임포트가 참조를 다시 쓴 뒤에도 남았으면 저장의 기존 검사가 막는다. 여러 출력을 만드는 모든 임포터에 해당한다.

**차례.** ① 옵션 범위 ② 문자 고르기 ③ 글리프를 굽고 칸을 만듦 ④ 배치와 상한 ⑤ 출력을 모두 청한 뒤 페이지마다 화소를 합성해 bulk로 넘김 ⑥ 에셋의 칸 쓰기. 열린 채 하는 재임포트는 실패해도 이미 쓴 값을 서비스가 되돌리지 않는다. 그래서 틀린 경로, 찬 이름, 화소의 저장, 취소로 멈추는 일은 모두 ⑤까지 끝내고, 칸을 쓰기 시작한 뒤의 실패를 할당 실패로만 줄인다. 화소는 한 번에 한 페이지만 쥔다.

진행은 `ReportProgress`로 알린다(`reportsProgress`). 전체는 처음부터 정해져 있어야 하는데 페이지 수는 ④에서야 안다. 그래서 고른 문자마다 1, 페이지 전체에 문자 수의 1/8(+1)을 준다. 끝난 문자는 `BakedGlyph::index`로 센다. 글꼴에 없는 문자는 sink에 오지 않는다. ③과 ⑤에서 취소할 수 있다.

칸의 화소는 배치 전까지 쥔다. 마스크 1 byte이고 줄인 뒤의 크기라, 32 화소 한글 11,172자가 약 12MB다.

**코드 나누기**(FontTools `Private/Prebaked/`): `PrebakedOptions`(범위 확인과 실제로 쓸 값), `PrebakedCharacterSet`(16.4절), `PrebakedGlyphCells`(16.6절 칸과 16.7절 거리장, `FontBakeSink` 구현), `PrebakedPageLayout`(배치 — 화소를 모르는 순수 정수 계산), `PrebakedPagePixels`(합성), `PrebakedFontImporter`(공개 헤더 `FontTools/PrebakedFontImporter.h`).

**진단.** 새 코드는 경고 `FontCharactersMissing`과 오류 `FontNotPrebaked`(위 재임포트 거부) 둘이다(경고 목록 `AssetDiagnosticIsWarning`에도 넣는다). 그 밖은 있는 코드를 쓴다: 옵션이 틀리면 `InvalidImportOption`, 글꼴이나 문자 파일이 틀리면 `InvalidSource`, 글꼴이 아니면 `UnsupportedSourceFormat`. 까닭은 로그(영어)에 적는다.

**호스트.** `ProductImporterSet`에 `PrebakedFontImporter prebakedFont`를 더한다. 에디터 셸과 Commandlet이 `SetBaker(&text::BakeFontGlyphs)`를 부른다. 넘기지 않은 호스트의 임포트는 `Unsupported`이고 로그가 까닭을 적는다.

### 16.9 결정

| ID | 사안 | 결정 | 버린 대안 |
|---|---|---|---|
| FD30 | 굽는 입력 | 글꼴 파일과 문자 파일(임포트 원본). FD11의 "FontFace 또는 파일"에서 줄임 | FontFace 에셋을 임포트 입력으로 받기(임포터가 다른 에셋의 bulk를 읽는 새 길이 필요하다. 결과는 파일과 같다) |
| FD31 | 굽기 설정이 있는 곳 | 임포트 기록의 옵션 | UE처럼 Font에 저장(서비스가 에셋의 칸을 옵션으로 읽는 새 길이 필요하고, 다른 임포터와 다르다) / 둘 다 |
| FD32 | 글자 폭과 위치 | `advance`와 `horizontalOffset`을 따로 저장 | UE처럼 칸의 폭 = 나아가는 거리 |
| FD33 | 없는 문자 | U+007F에 잉크가 있는 글리프를 늘 굽고, 이름을 대고 고른 문자가 없으면 경고 | UE처럼 알리지 않음 |
| FD34 | 거리장 | 공용 거리 함수, 글리프마다 재고 정한 반경(최대 32화소)으로 나눔 | UE의 탐색과 페이지마다의 정규화 |
| FD35 | 마스크 채널 | 늘 A(UE와 같다) | R(5.2절의 첫 설계 — 텍스처 규칙이 바뀌어 틀림) |
| FD36 | 그리는 쪽이 알 것 | 페이지 크기와 거리장 반경을 쿠킹한 Font에 둠 | 쿠킹한 텍스처의 크기와 압축 설정으로 짐작 |
| FD37 | 복제한 Font | 페이지를 함께 쓰고, 페이지가 바뀌면 `ValidateFont`가 알림 | 복제가 페이지도 복제(다중 출력 에셋 전체의 규칙을 바꾼다) |

### 16.10 시험(FV14)

글꼴은 저장소의 고정 시험 파일만 쓴다. OS 글꼴을 읽지 않는다. 문자 고르기, 칸, 배치, 화소, 거리장은 가짜 굽기 함수로 FreeType 없이 본다.

| 대상 | 확인 |
|---|---|
| 에셋 형식 | 새 검사마다 양성과 음성, 복제 뒤 원본을 다시 구웠을 때의 알림, 쿠킹이 `pageInfos`와 반경을 남기고 해시를 뺌 |
| 옵션 | 표의 칸마다 경계와 바로 밖, NaN·무한, 거리장을 끈 채 틀린 거리장 칸, 기록에서 온 틀린 값 |
| 문자 고르기 | 표의 행마다 양성과 음성, 합집합과 겹침, `characters`가 기본 구간을 끔, 구간의 경계(U+10FFFF, 뒤집힘, 대리 code point), 보조 평면, 문자 파일의 BOM·잘못된 UTF-8·여러 파일, Windows-1252의 정의되지 않은 자리, `printableOnly`가 Co를 남기고 Cc를 뺌, 65,536개와 그 다음 |
| 없는 문자 | U+007F에 잉크가 있음·없음, `.notdef`도 비었음(네모), `printableOnly`와 함께, 사용자가 U+007F를 고름, 경고의 수 |
| 굽기 함수 | 16이 16화소임, 폭과 위치가 실행 중의 래스터와 같음, 합성 굵게·기울임이 잉크를 넓힘과 이미 굵은 face는 그대로임, 윤곽 글꼴의 MONO는 0과 255뿐, 까닭의 표 전부, 기호 문자 맵, strike(같은 크기·줄임·작은 것뿐), 흰 컬러 이모지의 A, `.notdef`는 한 번, sink 오류 전달, 손상 글꼴, 할당 실패 주입 |
| 칸 | 밑줄이 이웃과 이어짐(`kerning` 양수·합성 굵게 포함), 공백의 밑줄, 그림자 넓힘, `extendBox`가 글자 자리를 바꾸지 않음(그린 결과로 비교), 왼쪽으로 넘친 획의 음수 위치 |
| 배치 | 줄바꿈·새 페이지, 딱 맞는 폭과 높이, 새 페이지의 첫 글자가 가장 클 때 겹치지 않음, 칸끼리·가장자리와 `padding` 유지(모든 칸 쌍), 높이 올림, 너무 큰 글자, 256페이지와 257페이지, 화소 합의 상한, 두 번 돌려 같음 |
| 화소 | A 채널, 두 형식의 설정, 그림자(켬·끔 × 안티앨리어싱)의 화소 값, 알파 0 화소의 색 |
| 거리장 | 사각형 글리프에서 경계 0.5와 거리에 비례하는 값, 반 화소 치우침 없음, 칸 끝의 값이 0.5보다 작음, 페이지가 달라도 같은 식, 문자를 더해도 기존 칸의 byte가 같음, 이웃이 섞이지 않음, 밑줄의 이음매 없음, 배율 올림, 반경 0과 상한, em 상한, 안티앨리어싱 옵션과 무관함 |
| 임포트 | 새 임포트의 Font·페이지·소유자·경로, `ValidateFont`가 깨끗함, 재임포트의 옵션 유지와 하나만 바꾸기, 문자 파일 바꾸기·더하기·빼기·사라짐, 거리장을 껐을 때 텍스처 설정이 돌아옴, 사용자가 고친 `lodGroup`과 `cacheType` 유지, 페이지가 줄고(고아 경고) 다시 늘 때 같은 AssetId, 페이지 파일을 지운 뒤의 재임포트, 실패와 취소가 에셋을 바꾸지 않음(열린 채 포함), 긴 이름, 굽기 함수 없음, 쿠킹까지 통과 |
| 그림 | 구운 글꼴로 한 줄을 그려(시험용 CPU 합성) 실행 중 래스터로 그린 같은 줄과 화소가 같음(기본 설정) |
