#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/Sync.h>
#include <TextLayout/FontAtlas.h>
#include <TextLayout/FontFaceCache.h>
#include <TextLayout/GlyphGeometry.h>
#include <TextLayout/GlyphRaster.h>

// 글리프 cache의 CPU 부분이다(Docs/Design/Font 6.6·6.8절 FT2d — UE FSlateFontCache의 atlas·flush
// 부분). 글리프를 래스터해 내용 종류별 atlas 페이지(또는 atlas 밖 텍스처)에 넣고, 페이지가 늘면
// UE와 같은 규칙으로 flush를 요청해 다음 프레임 경계에서 비운다. GPU 업로드는 소비자(UiToolkit
// Render lane)가 Texture·TakeDirtyRegion으로 한다.
//
// 사용 예:
//   auto cache = text::GlyphCache::TryCreate(allocator, faces, {});
//   auto glyph = cache.Value()->FindOrAdd({.face = shaped.face, .glyphIndex = shaped.glyphIndex,
//                                          .size = 24.0f, .scale = 1.0f});
//   // Task: cache.Value()->GenerateDistanceFields(budget);
//   // 게임 lane: if (cache.Value()->CommitDistanceFields() > 0) { /* 다시 그린다 */ }
//   // 프레임 끝: if (cache.Value()->AdvanceFrame()) { /* 텍스처를 다시 올린다 */ }
namespace rocks::text {

// atlas 크기 기본값·범위(화소)다(UE SlateRenderingManager 37–43행).
inline constexpr uint32 DefaultAlphaAtlasSize = 1024;
inline constexpr uint32 EditorAlphaAtlasSize = 2048;
inline constexpr uint32 DefaultColorAtlasSize = 512;
inline constexpr uint32 DefaultDistanceFieldAtlasSize = 512;
inline constexpr uint32 EditorDistanceFieldAtlasSize = 1024;
inline constexpr uint32 MinFontAtlasSize = 128;
inline constexpr uint32 MaxFontAtlasSize = 2048;

// flush 한도·성장 창 기본값이다(UE TextureAtlas.h 281–287행 — 모두 1).
inline constexpr int32 DefaultMaxAtlasPagesBeforeFlush = 1;
inline constexpr int32 DefaultMaxNonAtlasTexturesBeforeFlush = 1;
inline constexpr int32 DefaultGrowAtlasFrameWindow = 1;
inline constexpr int32 DefaultGrowNonAtlasFrameWindow = 1;

// 거리장 spread 규칙의 값이다(UE FontCache.cpp 1314–1323·1342–1349행): 안쪽 = clamp(2 화소,
// 0.05, 0.25 em), 바깥 = min(안쪽 + 외곽선, 8 em), 둘 다 거리장 ppem에서 2의 거듭제곱 화소로
// 올린다(최소 2 화소).
inline constexpr float DistanceFieldInnerSpreadPixels = 2.0f;
inline constexpr float MinDistanceFieldInnerSpread = 0.05f;
inline constexpr float MaxDistanceFieldInnerSpread = 0.25f;
inline constexpr float MaxDistanceFieldOuterSpread = 8.0f;
inline constexpr float MinDistanceFieldHalfSpreadPixels = 2.0f;

// 텍스처(페이지 + atlas 밖) 수 상한이다(UE uint8 텍스처 번호).
inline constexpr uint32 MaxFontTextures = 255;

struct GlyphCacheSettings {
    // 종류별 atlas 한 변이다(MinFontAtlasSize–MaxFontAtlasSize로 자른다).
    uint32 alphaAtlasSize = DefaultAlphaAtlasSize;
    uint32 colorAtlasSize = DefaultColorAtlasSize;
    uint32 distanceFieldAtlasSize = DefaultDistanceFieldAtlasSize;
    int32 maxAtlasPagesBeforeFlush = DefaultMaxAtlasPagesBeforeFlush;
    int32 maxNonAtlasTexturesBeforeFlush = DefaultMaxNonAtlasTexturesBeforeFlush;
    int32 growAtlasFrameWindow = DefaultGrowAtlasFrameWindow;
    int32 growNonAtlasFrameWindow = DefaultGrowNonAtlasFrameWindow;
    // 거짓이면 MONO로 래스터한다(ui.font.antialiasing).
    bool antialiasing = true;
    // UE Slate.OutlineFontRenderMethod = 1이다.
    bool spanRasterizer = false;
};

// cache 키다(6.6절). 거리장 모드면 크기·배율·외곽선은 spread를 정하는 데만 쓰고 글리프는 (face,
// 글리프, 채널, ppem, spread 범주 floor(ln(바깥 spread)))마다 하나다(UE FSdfGlyphEntryKey —
// 기울임은 쓰지 않는다). 같은 범주에 저장된 spread가 요청 이상이면 그대로 쓰고, 모자라면 둘의 큰
// spread로 새로 만들어 바꾼다(옛 칸은 flush까지 남는다 — UE GetSdfGlyphFontAtlasData).
struct GlyphKey {
    FontFaceId face = {};
    uint32 glyphIndex = 0;
    float size = 0.0f;
    float scale = 1.0f;
    float skew = 0.0f;
    GlyphOutline outline = {};
    FontRasterMode mode = FontRasterMode::Bitmap;
    // 거리장 해상도(face 설정에서 고른 msdfPpem 또는 sdfPpem — 6.5절)다. 거리장 모드에서만 쓴다.
    uint32 distanceFieldPpem = 0;

    friend constexpr bool operator==(const GlyphKey&, const GlyphKey&) noexcept = default;
};

struct CachedGlyph {
    // 거짓이면 래스터·배치에 실패한 글리프다(그리지 않는다 — UE Valid).
    bool valid = false;
    FontAtlasContent content = FontAtlasContent::Alpha;
    // Texture(index)의 번호다.
    uint32 texture = 0;
    // 텍스처 안의 사각형이다(atlas면 여백 포함 칸). 빈칸처럼 잉크가 없는 글리프는 비어 있고, 그때
    // texture는 뜻이 없다.
    AtlasRect rect = {};
    // 펜 위치에서 rect 왼쪽 위까지의 거리다(y는 위가 양수, 여백만큼 보정 — UE와 같다).
    int32 bearingX = 0;
    int32 bearingY = 0;
    float bitmapRenderScale = 1.0f;
    bool supportsOutline = false;
    // 거리장 글리프다. rect는 여백을 뺀 거리장 화소, bearing은 거리장 화소 경계 값이다.
    bool distanceField = false;
    // 자리표시(근사)가 들어 있고 생성 작업이 남았다(CommitDistanceFields가 바꾼다).
    bool pending = false;
    // 셰이더가 거리를 되돌리는 em 단위 spread다.
    float emOuterSpread = 0.0f;
    float emInnerSpread = 0.0f;
    // 목표 크기의 화소 단위 사각형이다(가장자리 반 화소를 뺀다 — UE FinalizeEntry).
    float quadBearingX = 0.0f;
    float quadBearingY = 0.0f;
    float quadWidth = 0.0f;
    float quadHeight = 0.0f;
};

struct FontTextureInfo {
    FontAtlasContent content = FontAtlasContent::Alpha;
    // 거짓이면 글리프 하나뿐인 atlas 밖 텍스처다.
    bool atlas = true;
    uint32 width = 0;
    uint32 height = 0;
    // 다음 FindOrAdd·AdvanceFrame·RequestFlush 전까지 유효하다.
    Span<const uint8> pixels = {};
};

struct GlyphCacheStats {
    usize glyphs = 0;
    uint32 alphaPages = 0;
    uint32 colorPages = 0;
    uint32 distanceFieldPages = 0;
    uint32 nonAtlasTextures = 0;
    usize textureBytes = 0;
    // 모든 텍스처의 화소 수와 그 가운데 글리프가 쓰는 화소 수다. 넓혀서 버린 거리장 칸과 거리장
    // 칸의 여백은 쓰는 것으로 치지 않는다.
    usize texturePixels = 0;
    usize glyphPixels = 0;
    // 교차를 풀지 못해 거리장에 홈이 남을 수 있는 글리프 수다(cache를 만든 뒤의 누계).
    uint32 unresolvedOutlines = 0;
};

// cache에 든 글리프를 face와 래스터 설정이 같은 것끼리 센 것이다(ui.font.dump_cache_stats).
struct GlyphCacheUsage {
    FontFaceId face = {};
    // 거리장 글리프면 참이다. 거리장은 크기·배율·기울임·외곽선이 달라도 하나를 함께 쓰므로 size만
    // 채운다.
    bool distanceField = false;
    // 비트맵이면 GlyphKey::size, 거리장이면 만든 해상도(ppem)다.
    float size = 0.0f;
    float scale = 1.0f;
    float skew = 0.0f;
    GlyphOutline outline = {};
    usize glyphs = 0;
};

class ROCKS_TEXTLAYOUT_API GlyphCache {
public:
    // faces에서 글리프의 face를 찾아 래스터하고, 그 backend로 거리장을 만든다. faces는 cache보다
    // 오래 살아야 한다.
    static Result<UniquePtr<GlyphCache>> TryCreate(Allocator& allocator, FontFaceCache& faces,
                                                   const GlyphCacheSettings& settings) noexcept;

    // 키의 글리프를 찾고, 없으면 face를 열어 래스터해 넣는다. 래스터·배치 실패(글리프 범위 밖,
    // FreeType 실패, 너무 큰 글리프, 텍스처 수 상한)와 face가 기억한 열기 실패는 valid = false로
    // 기억해 낸다. face가 비었거나 크기·배율이 0 이하면 InvalidArgument, 없어진 face(옛 번호)는
    // NotFound, 할당 실패와 다시 시도할 수 있는 열기 실패(FontFaceCache::IsRetryable)는 그
    // 오류(cache는 그대로)다.
    Result<CachedGlyph> FindOrAdd(const GlyphKey& key) noexcept;

    // 남은 거리장 생성 작업을 최대 maxJobs개 만들어 반영 대기 목록에 두고 만든 수를 낸다
    // (Docs/Design/UiToolkit 49.2절 UO1b4). 생성은 cache 잠금 밖에서 하고 페이지는 건드리지
    // 않으므로 어느 스레드에서나, 여러 생성기가 함께 불러도 된다(호스트 Task). 결과는 소유 스레드의
    // CommitDistanceFields가 칸에 쓴다. 할당 실패는 OutOfMemory다(그 작업은 대기 목록 앞으로
    // 돌아간다. 돌리지도 못하면 그 글리프는 자리표시로 남고 pending이 풀린다).
    //
    // 사용 예(Task):
    //   auto made = cache.GenerateDistanceFields(DistanceFieldJobBudget);
    Result<uint32> GenerateDistanceFields(uint32 maxJobs) noexcept;

    // 만든 거리장을 자리표시 칸에 쓰고(페이지 dirty — 다음 TakeDirtyRegion) 항목의 pending을 풀고
    // 반영한 수를 낸다. 소유 스레드(FindOrAdd·Texture를 부르는 스레드)에서 부른다. flush 전에 만든
    // 결과는 버린다(세지 않는다). 생성에 실패한 작업은 자리표시를 그대로 쓴다(pending은 푼다 —
    // UE처럼 다시 시도하지 않는다).
    uint32 CommitDistanceFields() noexcept;

    // 소유 스레드에서 GenerateDistanceFields(maxJobs)와 CommitDistanceFields를 차례로 부르고 만든
    // 수를 낸다(시험·명시 gate용).
    Result<uint32> RunPendingDistanceFields(uint32 maxJobs) noexcept;

    // 생성 대기·생성 중·반영 대기 작업 수의 합이다. 어느 스레드에서나 부를 수 있다.
    uint32 PendingDistanceFieldCount() const noexcept;

    // 만들어 반영(CommitDistanceFields)을 기다리는 결과 수다. 어느 스레드에서나 부를 수 있다 —
    // 생성이 중간에 실패해도 그 전에 만든 결과가 있으면 소유 스레드를 깨울 때 본다.
    uint32 GeneratedDistanceFieldCount() const noexcept;

    uint32 TextureCount() const noexcept;

    // 텍스처 정보다. 번호가 범위 밖이면 InvalidArgument다.
    Result<FontTextureInfo> Texture(uint32 index) const noexcept;

    // 텍스처의 마지막으로 가져간 뒤 바뀐 사각형이다(새 텍스처는 전체). 없으면 false다.
    bool TakeDirtyRegion(uint32 index, AtlasRect& out) noexcept;

    // TakeDirtyRegion으로 가져갈 사각형이 있는 텍스처가 있는지다.
    bool HasDirtyRegions() const noexcept;

    // 텍스처의 region에 거리장의 자리표시나 TakeDirtyRegion으로 가져가지 않은 화소가 있는지다.
    // 바뀐 사각형은 페이지마다 하나로 합쳐 두므로, 가까운 다른 글리프 때문에 참일 수 있다. 범위 밖
    // 번호는 거짓이다.
    bool IsPending(uint32 index, const AtlasRect& region) const noexcept;

    // TakeDirtyRegion이 준 사각형을 올리지 못했을 때 되돌린다(다음 TakeDirtyRegion이 그 뒤에 바뀐
    // 것과 함께 다시 준다). 비우기(AdvanceFrame) 전에 부른다. atlas 밖 텍스처는 전체를 되돌리고,
    // 범위 밖 번호는 무시한다.
    void RestoreDirtyRegion(uint32 index, const AtlasRect& region) noexcept;

    // 다음 AdvanceFrame에서 비우게 한다(ui.font.flush_cache — UE Slate.FlushFontCache).
    void RequestFlush() noexcept;

    // 프레임 경계다. 요청된 flush를 하고 했으면 true다. 소유자가 이어서 FontFaceCache::
    // ReleaseUnused를 부른다(쓰지 않는 face 정리).
    bool AdvanceFrame() noexcept;

    GlyphCacheStats Stats() const noexcept;

    // 든 글리프를 face와 래스터 설정마다 세어 out에 쓴다(앞 내용은 지운다). 순서는 face 번호 →
    // 비트맵·거리장 → 크기 → 배율 → 외곽선 → 기울임이다. 래스터하지 못해 invalid로 기억한 글리프는
    // 뺀다. 오류: 할당 실패 OutOfMemory(out은 비어 있다).
    //
    // 사용 예:
    //   Array<text::GlyphCacheUsage> usage(allocator);
    //   if (cache.CollectUsage(usage)) { for (const auto& row : usage) { ... } }
    Result<void> CollectUsage(Array<GlyphCacheUsage>& out) const noexcept;

    GlyphCache(Allocator& allocator, FontFaceCache& faces,
               const GlyphCacheSettings& settings) noexcept;

private:
    struct KeyHash {
        uint64 operator()(const GlyphKey& key) const noexcept;
    };

    struct DistanceFieldKey {
        FontFaceId face = {};
        uint32 glyphIndex = 0;
        bool multichannel = true;
        uint32 ppem = 0;
        // floor(ln(바깥 spread))다(UE FSdfGlyphEntryKey::GetSpreadCategory).
        int32 spreadCategory = 0;

        friend constexpr bool operator==(const DistanceFieldKey&,
                                         const DistanceFieldKey&) noexcept = default;
    };

    struct DistanceFieldKeyHash {
        uint64 operator()(const DistanceFieldKey& key) const noexcept;
    };

    struct GeometryKey {
        FontFaceId face = {};
        uint32 glyphIndex = 0;

        friend constexpr bool operator==(const GeometryKey&, const GeometryKey&) noexcept = default;
    };

    struct GeometryKeyHash {
        uint64 operator()(const GeometryKey& key) const noexcept;
    };

    // 넓힌 거리장을 만들지 못한 까닭이다(flush까지 다시 만들지 않는다 — 49.2절 UO1b3 리뷰 L1).
    enum class WidenFailure : uint8 {
        None,
        // 생성 실패: 넓히려는 요청은 비트맵으로 그린다.
        Unsupported,
        // 텍스처 수 상한: 넓히려는 요청은 invalid다.
        NoSpace,
    };

    struct DistanceFieldEntry {
        // 거짓이면 거리장을 만들 수 없는 글리프다(비트맵으로 그린다 — UE bSupportsSdf).
        bool supported = false;
        WidenFailure widenFailure = WidenFailure::None;
        CachedGlyph glyph = {};
    };

    struct DistanceFieldJob {
        DistanceFieldKey key = {};
        SharedPtr<const GlyphGeometry> geometry = {};
        DistanceFieldRequest request = {};
        uint32 texture = 0;
        AtlasRect inner = {};
        uint64 generation = 0;
    };

    struct FontTexture {
        explicit FontTexture(Allocator& allocator) noexcept : pixels(allocator) {
        }

        FontAtlasContent content = FontAtlasContent::Alpha;
        UniquePtr<FontAtlasPage> page = {};
        // atlas 밖 텍스처의 화소다.
        Array<uint8> pixels;
        uint32 width = 0;
        uint32 height = 0;
        bool dirty = false;
    };

    // 한 종류의 flush 계수다(UE FSlateFlushableAtlasCache).
    struct FlushCounter {
        int32 currentMax = 0;
    };

    Result<CachedGlyph> FindOrAddBitmap(const GlyphKey& key) noexcept;
    Result<CachedGlyph> FindOrAddDistanceField(const GlyphKey& key) noexcept;
    Result<SharedPtr<const GlyphGeometry>> GeometryOf(FontFaceId face, uint32 glyphIndex) noexcept;
    Result<CachedGlyph> Place(const GlyphBitmap& bitmap) noexcept;
    // 텍스처를 하나 더 둘 수 없으면 참이다(새 페이지를 만들기 전에 본다). 경고는 flush마다 처음
    // 한 번만 남긴다.
    bool TextureLimitReached() noexcept;
    // 결과를 반영 목록에 둘 수 없어 잃은 작업이다. 항목이 아직 그 칸을 가리키면 pending을 풀어
    // 자리표시를 그대로 쓰게 한다(잠금 안에서 부른다).
    void AbandonDistanceFieldJob(const DistanceFieldJob& job) noexcept;
    Result<bool> AddTexture(FontTexture&& texture, uint32& outIndex) noexcept;
    Array<uint32>& PagesOf(FontAtlasContent content) noexcept;
    uint32 AtlasSizeOf(FontAtlasContent content) const noexcept;
    void UpdateFlushCounters() noexcept;
    bool UpdateCounter(int32 current, FlushCounter& counter, int32 initialMax,
                       int32 frameWindow) noexcept;
    void ResetFlushCounters() noexcept;
    void Flush() noexcept;

    Allocator& allocator_;
    FontFaceCache& faces_;
    GlyphCacheSettings settings_;
    mutable platform::Mutex mutex_;
    HashMap<GlyphKey, CachedGlyph, KeyHash> glyphs_;
    HashMap<DistanceFieldKey, DistanceFieldEntry, DistanceFieldKeyHash> distanceFields_;
    // 값이 비면 geometry를 만들 수 없는 글리프다.
    HashMap<GeometryKey, SharedPtr<const GlyphGeometry>, GeometryKeyHash> geometries_;
    uint32 unresolvedOutlines_ = 0;
    // 만든 거리장이다(CommitDistanceFields가 칸에 쓴다).
    struct GeneratedField {
        explicit GeneratedField(Allocator& allocator) noexcept : field(allocator) {
        }

        DistanceFieldJob job;
        GlyphBitmap field;
        bool generated = false;
    };

    Array<DistanceFieldJob> pendingJobs_;
    Array<GeneratedField> generatedFields_;
    // GenerateDistanceFields가 꺼내 만드는 중인 작업 수다.
    uint32 generatingJobs_ = 0;
    // flush마다 늘어 생성 중이던 작업의 결과를 버리게 한다.
    uint64 flushGeneration_ = 0;
    // 이번 flush 동안 텍스처 상한 경고를 남겼다.
    bool textureLimitWarned_ = false;
    Array<FontTexture> textures_;
    Array<uint32> alphaPages_;
    Array<uint32> colorPages_;
    Array<uint32> distanceFieldPages_;
    Array<uint32> nonAtlasTextures_;
    FlushCounter alphaCounter_;
    FlushCounter colorCounter_;
    FlushCounter distanceFieldCounter_;
    FlushCounter nonAtlasCounter_;
    uint64 frame_ = 0;
    uint64 lastFlushRequestFrame_ = 0;
    bool flushRequested_ = false;
};

} // namespace rocks::text
