#include "FontCacheCommands.h"
#include "FontSourceTable.h"

#include <UiWindowHost/Text/FontText.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <PlatformWindow/Window.h>
#include <Task/WorkerScheduler.h>
#include <TextLayout/LineBreaks.h>
#include <TextLayout/LostFaceRetry.h>
#include <TextLayout/TextParagraphShaper.h>
#include <TextLayout/TextShaper.h>
#include <TextLayout/Whitespace.h>
#include <UiWindowHost/WindowHostLog.h>

namespace rocks::ui {

namespace {

// 짝·홀 두 수준만 쓰는 BiDi 수준이다(RTL 글자, RTL 문단 안의 LTR 글자 —
// Docs/Design/UiToolkit 27.6절).
constexpr uint8 RightToLeftLevel = 1;
constexpr uint8 LeftToRightInRightToLeftLevel = 2;

// 줄바꿈 code point다(강제 줄바꿈 클러스터).
constexpr char LineFeed = '\n';

// 백분율의 분모다.
constexpr usize PercentScale = 100;

// 생성 Task 하나가 만드는 거리장 수다(한 Task가 오래 걸리지 않게 나눠 다음 Pump가 이어 띄운다).
constexpr uint32 DistanceFieldJobBudget = 16;
// 생성 worker 수와 동시에 둘 Task 수다(한 번에 Task 하나 — 49.2절 UO1b4).
constexpr uint32 DistanceFieldWorkerCount = 1;
constexpr uint32 DistanceFieldMaxInFlight = 1;

// 끝난(더 바뀌지 않는) Task 상태인지다.
bool IsFontTextTaskDone(WorkerTaskState state) noexcept {
    return state == WorkerTaskState::Succeeded || state == WorkerTaskState::Failed ||
           state == WorkerTaskState::Cancelled;
}

// 정렬된 경계 목록에서 byte 위치가 경계인지 본다.
bool IsBoundary(Span<const usize> boundaries, usize offset) noexcept {
    usize low = 0;
    usize high = boundaries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (boundaries[middle] < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < boundaries.Size() && boundaries[low] == offset;
}

// byte 위치가 속한 클러스터 번호다(ends는 클러스터 끝 byte, 오름차순).
usize ClusterOf(Span<const usize> ends, usize offset) noexcept {
    usize low = 0;
    usize high = ends.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ends[middle] <= offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < ends.Size() ? low : ends.Size() - 1;
}

// 거리장 칸 가장자리에서 안쪽으로 들이는 texel이다(이웃 칸과 보간되지 않게 — UE StartU + 0.5,
// USize − 1).
constexpr float FieldEdgeTexel = 0.5f;

// 기울임 상한이다(UE FSlateFontInfo::GetClampSkew — SlateFontInfo.cpp 242–245행).
constexpr float MaxFontTextSkew = 5.0f;

// 글꼴 지정 skew를 UE처럼 자른다(49.2절 UO1b3). 유한한 값만 받는다.
float ClampFontTextSkew(float skew) noexcept {
    return math::Clamp(skew, -MaxFontTextSkew, MaxFontTextSkew);
}

// 거리장 글리프 하나의 그릴 자리다(Docs/Design/UiToolkit 49.2절 UO1b2). offset·size는 key 배율의
// 화소이고 offset은 펜 위치에서 왼쪽 위까지(y는 아래가 양수)다.
struct FontFieldPlacement {
    Vec2 offset{};
    Vec2 size{};
    Box2<float> uv{};
    PaintDistanceField field{};
};

// 줄 위에서 기준선까지의 거리다. 줄 높이를 고쳐 쓴 글꼴은 ascender가 줄보다 길 수 있다.
float ParagraphBaseline(const text::FontMetrics& metrics) noexcept {
    return math::Max(0.0f, math::Min(metrics.ascender, metrics.lineHeight));
}

// 비트맵 글리프를 그릴 자리다.
struct FontBitmapPlacement {
    Box2<float> uv{};
    // 펜 위치에서 왼쪽 위까지의 거리다(y는 아래가 양수).
    Vec2 offset{};
    Vec2 size{};
};

// 정해진 크기의 비트맵만 가진 글꼴이 목표보다 작으면 자리를 bitmapRenderScale만큼 키운다(UE
// ElementBatcher 3657행). UE는 bearing을 키우지 않아 글자가 펜에서 어긋나지만 여기서는 함께 키운다.
FontBitmapPlacement PlaceFontBitmap(const text::CachedGlyph& entry,
                                    const text::FontTextureInfo& info) noexcept {
    const Vec2 texture(static_cast<float>(info.width), static_cast<float>(info.height));
    const Vec2 extent(static_cast<float>(entry.rect.width), static_cast<float>(entry.rect.height));
    const Vec2 low(static_cast<float>(entry.rect.x) / texture.x,
                   static_cast<float>(entry.rect.y) / texture.y);
    const Vec2 bearing(static_cast<float>(entry.bearingX), -static_cast<float>(entry.bearingY));
    return {.uv = {low, low + Vec2(extent.x / texture.x, extent.y / texture.y)},
            .offset = bearing * entry.bitmapRenderScale,
            .size = extent * entry.bitmapRenderScale};
}

// cache의 거리장 글리프를 그릴 자리로 바꾼다(UE ElementBatcher 3447–3461행 — quad 사각형, 칸 안쪽
// uv, spread·bias). 그릴 화소가 없으면 false다.
bool PlaceFontField(const text::CachedGlyph& entry, const text::FontTextureInfo& info,
                    const text::GlyphKey& key, FontFieldPlacement& out) noexcept {
    const float emSpread = entry.emInnerSpread + entry.emOuterSpread;
    if (!(entry.quadWidth > 0) || !(entry.quadHeight > 0) || !(emSpread > 0) || info.width == 0 ||
        info.height == 0) {
        return false;
    }

    const float width = static_cast<float>(info.width);
    const float height = static_cast<float>(info.height);
    const float left = static_cast<float>(entry.rect.x);
    const float top = static_cast<float>(entry.rect.y);
    out.offset = Vec2(entry.quadBearingX, -entry.quadBearingY);
    out.size = Vec2(entry.quadWidth, entry.quadHeight);
    out.uv = {Vec2((left + FieldEdgeTexel) / width, (top + FieldEdgeTexel) / height),
              Vec2((left + static_cast<float>(entry.rect.width) - FieldEdgeTexel) / width,
                   (top + static_cast<float>(entry.rect.height) - FieldEdgeTexel) / height)};
    // 목표 ppem은 cache가 spread를 정할 때와 같은 값이다(GlyphCache FindOrAddDistanceField).
    const uint32 targetPixels = text::ComputeFontPixelSize(key.size, key.scale);
    const float targetPpem = targetPixels > 1 ? static_cast<float>(targetPixels) : 1.0f;
    out.field.multichannel = entry.content == text::FontAtlasContent::DistanceField;
    out.field.mode =
        out.field.multichannel ? PaintDistanceFieldMode::Msdf : PaintDistanceFieldMode::Sdf;
    out.field.emSpread = emSpread;
    out.field.pixelSpread = emSpread * static_cast<float>(key.distanceFieldPpem);
    out.field.bias = entry.emOuterSpread / emSpread;
    out.field.emSize = targetPpem / key.scale;
    return true;
}

// box의 UV가 덮는 화소다.
text::AtlasRect TexelsOf(const PaintBox& box, const text::FontTextureInfo& info) noexcept {
    const auto texel = [](float uv, uint32 size) noexcept {
        return math::Clamp(uv, 0.0f, 1.0f) * static_cast<float>(size);
    };
    const uint32 left =
        static_cast<uint32>(texel(math::Min(box.uvStart.x, box.uvEnd.x), info.width));
    const uint32 top =
        static_cast<uint32>(texel(math::Min(box.uvStart.y, box.uvEnd.y), info.height));
    const uint32 right =
        static_cast<uint32>(math::Ceil(texel(math::Max(box.uvStart.x, box.uvEnd.x), info.width)));
    const uint32 bottom =
        static_cast<uint32>(math::Ceil(texel(math::Max(box.uvStart.y, box.uvEnd.y), info.height)));
    return {left, top, right - left, bottom - top};
}

} // namespace

struct FontText::DistanceFieldWorker {
    explicit DistanceFieldWorker(Allocator& allocator) noexcept : scheduler(allocator) {
    }

    // 끝난 Task의 실패를 남긴다. 같은 오류로 이어 실패하면(매 Step 새 Task) 처음 한 번만 남기고,
    // 성공하면 다시 남길 수 있게 한다.
    void Report(WorkerTaskState state, ErrorCode error) noexcept {
        if (state != WorkerTaskState::Failed) {
            reportedError = ErrorCode::None;
            return;
        }

        if (error == reportedError) {
            return;
        }

        reportedError = error;
        Log::Error(LogUiWindowHost,
                   "A font distance field task failed ({Error}); the next task retries the "
                   "remaining jobs",
                   ErrorCodeName(error));
    }

    WorkerScheduler scheduler;
    // 진행 중(또는 끝났지만 아직 거두지 않은) 생성 Task다.
    WorkerTaskHandle task;
    // Task 본문이 일을 마쳤으면 1이다(본문이 깨우기 직전에 release로 쓰고, Task를 거둘 때 0으로
    // 되돌린다). 깨움이 scheduler의 완료 게시보다 먼저 오므로 Pump가 이 값을 보고 게시를 기다린다.
    uint32 bodyFinished = 0;
    // 마지막으로 남긴 Task 실패 오류다.
    ErrorCode reportedError = ErrorCode::None;
};

FontText::FontText(Allocator& allocator, UiRenderer& renderer) noexcept
    : allocator_(allocator), textures_(allocator, renderer), culture_(allocator) {
    const FontCacheRequests commands = ReadFontCacheRequests();
    flushCommandsSeen_ = commands.flushes;
    statCommandsSeen_ = commands.statDumps;
}

FontText::~FontText() noexcept {
    // 생성 Task가 cache를 쓰므로 worker를 먼저 멈춘다.
    StopDistanceFieldWorker();
    // 텍스처를 먼저 놓고 cache·글꼴·face 순으로 파괴한다(cache와 글꼴이 face를 가리킨다).
    textures_.Reset();
    cache_ = UniquePtr<text::GlyphCache>();
    sources_ = UniquePtr<FontSourceTable>();
    font_ = UniquePtr<text::ResolvedCompositeFont>();
}

Result<void> FontText::Initialize(UniquePtr<text::TextBackend> backend,
                                  const text::CompositeFontSpec& spec,
                                  const text::GlyphCacheSettings& cacheSettings) noexcept {
    if (faces_.Get() != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto faces = text::FontFaceCache::TryCreate(allocator_, Move(backend));
    if (!faces) {
        return Result<void>::Failure(faces.Error());
    }

    auto font = text::ResolvedCompositeFont::TryCreate(allocator_, *faces.Value(), spec);
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    // 먼저 정한 글꼴 언어를 넣는다(SetCulture는 Initialize 전에도 부를 수 있다).
    if (!culture_.IsEmpty()) {
        if (auto cultured = font.Value()->SetCulture(culture_.View()); !cultured) {
            return cultured;
        }
    }

    auto sources = FontSourceTable::TryCreate(allocator_, *faces.Value());
    if (!sources) {
        return Result<void>::Failure(sources.Error());
    }

    auto cache = text::GlyphCache::TryCreate(allocator_, *faces.Value(), cacheSettings);
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    // 거리장 생성 worker다(49.2절 UO1b4).
    auto worker = UniquePtr<DistanceFieldWorker>::TryMake(allocator_, allocator_);
    if (!worker) {
        return Result<void>::Failure(worker.Error());
    }

    if (auto started = worker.Value()->scheduler.Start(
            {.workerCount = DistanceFieldWorkerCount, .maxInFlight = DistanceFieldMaxInFlight});
        !started) {
        return started;
    }

    faces_ = Move(faces.Value());
    SetAsyncFaceLoading(asyncFaceLoading_);
    font_ = Move(font.Value());
    sources_ = Move(sources.Value());
    cache_ = Move(cache.Value());
    worker_ = Move(worker.Value());
    return Result<void>::Success();
}

Result<void> FontText::OpenAllFaces() noexcept {
    return font_.Get() != nullptr ? font_->OpenAll() : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> FontText::OpenTypeface(Typeface typeface) noexcept {
    return font_.Get() != nullptr ? font_->OpenTypeface(TypefaceName(typeface))
                                  : Result<void>::Failure(ErrorCode::NotReady);
}

void FontText::SetAsyncFaceLoading(bool enabled) noexcept {
    asyncFaceLoading_ = enabled;
    if (faces_.Get() != nullptr) {
        faces_->SetAsyncLoading(enabled, &platform::WakeMessageWait);
    }
}

bool FontText::IsLoadingFaces() const noexcept {
    return faces_.Get() != nullptr && (faces_->IsLoading() || sources_->HasPendingRetry());
}

void FontText::FinishPendingFaces() noexcept {
    if (faces_.Get() != nullptr) {
        faces_->WaitForLoads();
    }
}

void FontText::RequestFlush() noexcept {
    if (cache_.Get() != nullptr) {
        cache_->RequestFlush();
    }
}

Result<UiFontSourceId> FontText::AddFontSource(UiFontSource& source) noexcept {
    return sources_.Get() != nullptr ? sources_->Add(source)
                                     : Result<UiFontSourceId>::Failure(ErrorCode::NotReady);
}

void FontText::RemoveFontSource(UiFontSourceId source) noexcept {
    if (sources_.Get() != nullptr && sources_->Remove(source)) {
        cache_->RequestFlush();
    }
}

void FontText::ReleaseUnusedFonts() noexcept {
    if (sources_.Get() != nullptr && sources_->ReleaseUnused()) {
        cache_->RequestFlush();
    }
}

usize FontText::AssetFontCount() const noexcept {
    return sources_.Get() != nullptr ? sources_->FontCount() : 0;
}

uint64 FontText::ShapingGeneration(UiFontSourceId source) const noexcept {
    return generation_ + (sources_.Get() != nullptr ? sources_->Generation(source) : 0);
}

void FontText::RequestReshape(UiFontSourceId source) noexcept {
    if (sources_.Get() != nullptr) {
        sources_->RequestReshape(source);
    }
}

void FontText::LogCacheStats() const noexcept {
    const text::GlyphCacheStats stats = cache_->Stats();
    const usize percent = stats.texturePixels != 0
                              ? stats.glyphPixels * PercentScale / stats.texturePixels
                              : usize{0};
    Log::Info(LogUiWindowHost,
              "Glyph cache: {Glyphs} glyphs use {Used} of {Total} texture pixels ({Percent}%, "
              "{Bytes} bytes); pages: {Alpha} alpha, {Color} color, {Field} distance field; "
              "{Separate} separate textures; {Open} of {Faces} faces open; {Unresolved} outlines "
              "could not be checked for overlaps",
              stats.glyphs, stats.glyphPixels, stats.texturePixels, percent, stats.textureBytes,
              stats.alphaPages, stats.colorPages, stats.distanceFieldPages, stats.nonAtlasTextures,
              faces_->OpenFaceCount(), faces_->FaceCount(), stats.unresolvedOutlines);
    Array<text::GlyphCacheUsage> usage(allocator_);
    if (auto collected = cache_->CollectUsage(usage); !collected) {
        Log::Warning(LogUiWindowHost, "The glyph cache contents could not be listed: {Error}",
                     ErrorCodeName(collected.Error()));
        return;
    }

    for (const text::GlyphCacheUsage& row : usage) {
        const text::FontFaceName name = faces_->Name(row.face);
        Log::Info(LogUiWindowHost,
                  "Glyph cache face {Family} {Style}: {Glyphs} {Mode} glyphs, size {Size}, scale "
                  "{Scale}, outline {Outline} (mitered {Mitered}, separate fill alpha "
                  "{SeparateFill}), skew {Skew}",
                  name.family, name.style, row.glyphs,
                  row.distanceField ? StringView("distance field") : StringView("bitmap"), row.size,
                  row.scale, row.outline.size, row.outline.mitered, row.outline.separateFillAlpha,
                  row.skew);
    }
}

bool FontText::BeginFrame() noexcept {
    if (cache_.Get() == nullptr) {
        return false;
    }

    const FontCacheRequests commands = ReadFontCacheRequests();
    if (commands.statDumps != statCommandsSeen_) {
        statCommandsSeen_ = commands.statDumps;
        LogCacheStats();
    }

    if (commands.flushes != flushCommandsSeen_) {
        flushCommandsSeen_ = commands.flushes;
        cache_->RequestFlush();
    }

    const FontSourceTable::Changes fonts = sources_->Update(culture_.View());
    if (fonts.flush) {
        cache_->RequestFlush();
    }

    // 읽기 오류로 잃은 face를 쓰는 글자를 다른 face로 다시 셰이핑한다. 이미 만든 글리프는 맞으므로
    // cache는 그대로다.
    (void)faces_->CollectLostFaces();
    const bool lostFace = faces_->LostFaceCount() != lostFacesSeen_;
    // 다 읽은 글꼴을 기다리던 글자도 다시 셰이핑한다. 여는 것은 그 셰이핑이 한다.
    const bool loadedFace = faces_->CollectLoadedFaces() != 0;
    if (lostFace || loadedFace) {
        lostFacesSeen_ = faces_->LostFaceCount();
        ++generation_;
    }

    if (!cache_->AdvanceFrame()) {
        return lostFace || loadedFace || fonts.generation;
    }

    // cache를 비운 뒤라 face 번호를 쥔 것은 이미 셰이핑한 글리프뿐이다. 없어진 칸의 번호는 찾지
    // 못할 뿐 다른 face로 읽히지 않는다.
    textures_.Reset();
    (void)sources_->ReleaseUnused();
    faces_->ReleaseUnused(unloadFacesOnFlush_);
    ++resourceRevision_;
    ++generation_;
    return true;
}

void FontText::StopDistanceFieldWorker() noexcept {
    if (worker_.Get() == nullptr) {
        return;
    }

    // 실패하면 Task가 cache를 쥔 채 남아 해제 후 사용이 되므로 Fatal이다.
    worker_->task.Reset();
    if (auto stopped = worker_->scheduler.Shutdown(WorkerShutdownMode::Cancel); !stopped) {
        platform::Fatal("The font distance field worker could not be shut down");
    }

    worker_ = UniquePtr<DistanceFieldWorker>();
}

Result<void> FontText::SetCulture(StringView culture) noexcept {
    if (culture == culture_.View()) {
        return Result<void>::Success();
    }

    // 실패하면 이전 언어가 남게 복사를 먼저 만든다.
    String copy(allocator_);
    if (auto assigned = copy.TryAssign(culture); !assigned) {
        return assigned;
    }

    if (font_.Get() != nullptr) {
        // 모든 글꼴의 표를 만든 뒤 한꺼번에 바꾼다(일부만 새 언어가 되지 않게).
        Array<text::CompositeFontCulture> assets(allocator_);
        auto host = font_->BuildCulture(culture);
        if (!host) {
            return Result<void>::Failure(host.Error());
        }

        if (auto built = sources_->BuildCulture(culture, assets); !built) {
            return built;
        }

        font_->ApplyCulture(Move(host.Value()));
        sources_->ApplyCulture(assets);
    }

    culture_ = Move(copy);
    ++generation_;
    return Result<void>::Success();
}

void FontText::SetRasterPolicy(const text::FontRasterPolicy& policy) noexcept {
    // 꺼진 정책끼리는 모드·등급과 무관하게 모든 face가 비트맵이라 다시 셰이핑하지 않는다.
    if (policy == policy_ || (!policy.enabled && !policy_.enabled)) {
        policy_ = policy;
        return;
    }

    // 옛 방식의 글리프는 cache에 남는다(같은 키로 다시 쓰일 수 있다). 레이블은 새 키로 다시
    // 셰이핑한다.
    policy_ = policy;
    ++generation_;
}

void FontText::SetHangulWrapping(text::HangulWrapping wrapping) noexcept {
    if (wrapping != hangulWrapping_) {
        hangulWrapping_ = wrapping;
        ++generation_;
    }
}

text::GlyphKey FontText::MakeKey(text::FontFaceId face, uint32 glyphIndex, float size, float skew,
                                 float scale, const text::GlyphOutline& outline) const noexcept {
    // 거리장 키는 skew를 보지 않는다(기울이지 않은 거리장을 정점이 기울인다). 비트맵과 거리장을
    // 만들 수 없어 비트맵이 오는 글리프는 skew로 래스터한다.
    text::GlyphKey key{.face = face,
                       .glyphIndex = glyphIndex,
                       .size = size,
                       .scale = scale,
                       .skew = skew,
                       .outline = outline};
    const text::FontFaceRaster raster =
        text::ResolveFontFaceRaster(faces_->DistanceFieldSettings(face), policy_);
    key.mode = raster.mode;
    key.distanceFieldPpem = raster.distanceFieldPpem;
    return key;
}

Result<void> FontText::SetText(TextLabel& label, StringView value, int32 pixelHeight) noexcept {
    if (pixelHeight <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 픽셀 높이 → 96 DPI 포인트 크기다.
    const float size = static_cast<float>(pixelHeight) *
                       static_cast<float>(text::FontPointsPerInch) /
                       static_cast<float>(text::FontRenderDpi);
    if (font_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AssetFonts none(allocator_);
    return FinishAssetText(label, value, UiFontSourceId::None, none,
                           Shape(label, *font_, value, size, "Regular", 0, 0.0f));
}

Result<void> FontText::SetText(TextLabel& label, StringView value, const FontStyle& font,
                               UiFontSourceId source) noexcept {
    if (!(font.size > 0) || !math::IsFinite(font.skew)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (font_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AssetFonts assets(allocator_);
    auto composite = FindFont(source, font, assets);
    const auto shape = [&](text::ResolvedCompositeFont& face) noexcept {
        return Shape(label, face, value, font.size, TypefaceName(font.typeface), font.letterSpacing,
                     ClampFontTextSkew(font.skew));
    };
    auto shaped = !composite       ? Result<void>::Failure(composite.Error())
                  : assets.pending ? label.SetPendingText(value)
                                   : shape(*composite.Value());
    if (composite && NeedsHostFont(assets, shaped)) {
        shaped = shape(*font_);
    }

    return FinishAssetText(label, value, source, assets, Move(shaped));
}

Result<text::ResolvedCompositeFont*>
FontText::FindFont(UiFontSourceId source, const FontStyle& font, AssetFonts& assets) noexcept {
    using Found = Result<text::ResolvedCompositeFont*>;
    if (font.font.IsNull()) {
        return Found::Success(font_.Get());
    }

    assets.requested = true;
    auto used = sources_->Use(source, font.font, culture_.View());
    if (!used) {
        return Found::Failure(used.Error());
    }

    assets.pending |= used.Value().pending;
    bool held = false;
    for (const SharedPtr<FontUse>& use : assets.uses) {
        held |= use.Get() == used.Value().use.Get();
    }

    if (!held) {
        if (auto added = assets.uses.TryPushBack(Move(used.Value().use)); !added) {
            return Found::Failure(added.Error());
        }
    }

    text::ResolvedCompositeFont* const composite = used.Value().composite;
    return Found::Success(composite != nullptr ? composite : font_.Get());
}

bool FontText::NeedsHostFont(const AssetFonts& assets, const Result<void>& shaped) noexcept {
    return !shaped && assets.requested && !text::FontFaceCache::IsRetryable(shaped.Error());
}

Result<void> FontText::FinishAssetText(TextLabel& label, StringView text, UiFontSourceId source,
                                       AssetFonts& assets, Result<void> shaped) noexcept {
    // 필요한 글꼴 파일을 읽는 중이면 글 전체가 기다린다. 다 읽으면 BeginFrame이 세대를 올린다.
    if (!shaped && shaped.Error() == ErrorCode::NotReady && faces_->IsLoading()) {
        shaped = label.SetPendingText(text);
    }

    if (shaped) {
        if (!assets.uses.IsEmpty()) {
            label.HoldFontUses(Move(assets.uses));
        }

        return shaped;
    }

    RetryBlankText(label, source, shaped.Error());
    return shaped;
}

void FontText::RetryBlankText(const TextLabel& label, UiFontSourceId source,
                              ErrorCode error) noexcept {
    // 앞 글자가 보이는 레이블은 그대로 두면 된다. 보이는 글자가 없으면 빈 칸으로 굳지 않게 다시
    // 한다.
    const bool blank = label.IsTextPending() || label.ShapedClusters().IsEmpty();
    if (blank && text::FontFaceCache::IsRetryable(error)) {
        RequestReshape(source);
    }
}

Result<void> FontText::FindWordBoundaries(StringView utf8, Array<usize>& out) noexcept {
    out.Clear();
    if (faces_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return faces_->Backend().FindBoundaries(text::TextBoundaryKind::Word, utf8, culture_.View(),
                                            out);
}

Result<void> FontText::Shape(TextLabel& label, text::ResolvedCompositeFont& font, StringView value,
                             float size, StringView typeface, int32 letterSpacing,
                             float skew) noexcept {
    // 셰이핑은 되었는데 글리프를 만들다가 face를 잃을 수 있다. 다른 face로 처음부터 다시 한다.
    return text::RetryLostFaces(*faces_, [&]() noexcept {
        return ShapeOnce(label, font, value, size, typeface, letterSpacing, skew);
    });
}

Result<void> FontText::ShapeOnce(TextLabel& label, text::ResolvedCompositeFont& font,
                                 StringView value, float size, StringView typeface,
                                 int32 letterSpacing, float skew) noexcept {
    text::TextBackend& backend = faces_->Backend();
    Array<text::ShapedGlyph> shaped(allocator_);
    if (auto made = text::ShapeText(
            backend, font, value,
            {.size = size, .typeface = typeface, .letterSpacing = letterSpacing}, shaped);
        !made) {
        return made;
    }

    // 클러스터는 grapheme 단위(논리 순서)이고, 줄 경계·BiDi 수준을 붙인다. 줄 경계는 글꼴 언어의
    // 줄 규칙이다(예: "ko"·"ja"는 작은 가나 앞에서도 나눈다 — 49.3절 UO2a). grapheme 경계는 언어와
    // 무관하다(UAX #29 — ICU에 언어별 규칙이 없다).
    Array<usize> graphemes(allocator_);
    Array<usize> lineBreaks(allocator_);
    Array<text::BidiRun> runs(allocator_);
    if (auto found = backend.FindBoundaries(text::TextBoundaryKind::Grapheme, value, "", graphemes);
        !found) {
        return found;
    }

    if (auto found =
            text::FindLineBreaks(backend, value, culture_.View(), hangulWrapping_, lineBreaks);
        !found) {
        return found;
    }

    bool rightToLeft = false;
    if (auto resolved =
            backend.ResolveBidi(value, text::TextBaseDirection::Auto, runs, rightToLeft);
        !resolved) {
        return resolved;
    }

    auto metrics = font.LineMetrics(typeface, size, 1.0f);
    if (!metrics) {
        return Result<void>::Failure(metrics.Error());
    }

    Array<text::TextCluster> clusters(allocator_);
    if (auto reserved = clusters.TryReserve(graphemes.Size()); !reserved) {
        return reserved;
    }

    // LTR 글자의 수준이다(RTL 문단 안이면 2 — UAX #9).
    const uint8 baseLevel = rightToLeft ? LeftToRightInRightToLeftLevel : 0;
    usize start = 0;
    for (const usize end : graphemes) {
        uint8 level = baseLevel;
        for (const text::BidiRun& run : runs) {
            if (start >= run.start && start < run.start + run.length) {
                // RTL 문단 안의 LTR 글자는 수준 2다(UAX #9 — 문단 수준보다 낮을 수 없다).
                level = run.rightToLeft ? RightToLeftLevel : baseLevel;
            }
        }

        const bool hardBreak = end > 0 && value.Data()[end - 1] == LineFeed;
        const bool breakAfter = end < value.ByteCount() && IsBoundary(lineBreaks.View(), end);
        // 공백뿐인 클러스터는 줄 끝에 걸친다(49.3절 UO2a — UE TrimmedWidth).
        const bool whitespace = text::IsWhitespaceCluster(value, start, end);
        (void)clusters.TryPushBack(
            {end, 0.0f, level, breakAfter || hardBreak, hardBreak, whitespace});
        start = end;
    }

    // 글리프(시각 순서)를 클러스터에 나눈다. 클러스터 안 위치는 그 클러스터에서 앞선 글리프의
    // advance 합이다.
    Array<PendingGlyph> pending(allocator_);
    Array<float> pens(allocator_);
    if (auto sized = pens.TryResize(clusters.Size()); !sized) {
        return sized;
    }

    for (float& pen : pens) {
        pen = 0.0f;
    }

    for (const text::ShapedGlyph& glyph : shaped) {
        if (clusters.Size() == 0) {
            break;
        }

        const usize cluster = ClusterOf(graphemes.View(), glyph.cluster);
        // 강제 줄바꿈 클러스터는 그리지 않고 폭도 없다(UE FTextLayout은 줄을 먼저 나누고
        // shaping한다 — TextLabel은 줄바꿈 클러스터의 글리프를 받지 않는다).
        if (clusters[cluster].hardBreak) {
            continue;
        }

        PendingGlyph made;
        auto visible =
            RasterGlyph(glyph, size, skew, pens[cluster], metrics.Value().ascender, cluster, made);
        if (!visible) {
            return Result<void>::Failure(visible.Error());
        }

        if (visible.Value()) {
            if (auto added = pending.TryPushBack(made); !added) {
                return added;
            }
        }

        pens[cluster] += glyph.advance;
        clusters[cluster].advance += glyph.advance;
    }

    Array<LabelGlyph> glyphs(allocator_);
    if (auto published = PublishGlyphs(pending.View(), glyphs); !published) {
        return published;
    }

    // 문단 기본 방향은 첫 강한 문자다(Auto — 아랍·히브리 문단은 오른쪽부터 흐른다).
    const text::FontMetrics& paragraph = metrics.Value();
    return label.SetShapedText(value, clusters.View(), glyphs.View(), paragraph.lineHeight,
                               rightToLeft, {}, ParagraphBaseline(paragraph));
}

Result<bool> FontText::RasterGlyph(const text::ShapedGlyph& glyph, float size, float skew,
                                   float penX, float top, usize cluster,
                                   PendingGlyph& out) noexcept {
    const text::GlyphKey key = MakeKey(glyph.face, glyph.glyphIndex, size, skew, 1.0f, {});
    auto cached = cache_->FindOrAdd(key);
    if (!cached) {
        return Result<bool>::Failure(cached.Error());
    }

    const text::CachedGlyph& entry = cached.Value();
    if (!entry.valid || entry.rect.width == 0 || entry.rect.height == 0) {
        return Result<bool>::Success(false);
    }

    auto info = cache_->Texture(entry.texture);
    if (!info) {
        return Result<bool>::Failure(info.Error());
    }

    if (entry.distanceField) {
        // 거리장 글리프는 목표 크기 quad를 펜 기준으로 놓는다(화소에 맞추지 않는다 — 49.2절
        // UO1b2).
        FontFieldPlacement field;
        if (!PlaceFontField(entry, info.Value(), key, field)) {
            return Result<bool>::Success(false);
        }

        const Vec2 pen(penX + glyph.offsetX, top - glyph.offsetY);
        PaintGlyph paint;
        paint.position = pen + field.offset;
        paint.size = field.size;
        paint.uv = field.uv;
        paint.distanceField = field.field;
        paint.source = {.resolver = this,
                        .face = glyph.face,
                        .glyphIndex = glyph.glyphIndex,
                        .size = size,
                        .penOffset = -field.offset,
                        .skew = skew,
                        .resourceRevision = resourceRevision_};
        out = {{cluster, paint}, entry.texture};
        return Result<bool>::Success(true);
    }

    const FontBitmapPlacement placed = PlaceFontBitmap(entry, info.Value());
    PaintGlyph paint;
    paint.position = Vec2(penX + glyph.offsetX, top - glyph.offsetY) + placed.offset;
    paint.size = placed.size;
    paint.uv = placed.uv;
    paint.source = {.resolver = this,
                    .face = glyph.face,
                    .glyphIndex = glyph.glyphIndex,
                    .size = size,
                    .penOffset = -placed.offset,
                    .skew = skew,
                    .resourceRevision = resourceRevision_};
    out = {{cluster, paint}, entry.texture};
    return Result<bool>::Success(true);
}

Result<void> FontText::Upload() noexcept {
    if (cache_.Get() == nullptr) {
        return Result<void>::Success();
    }

    return textures_.Upload(*cache_);
}

Result<bool> FontText::PumpDistanceFields() noexcept {
    if (cache_.Get() == nullptr || worker_.Get() == nullptr) {
        return Result<bool>::Success(false);
    }

    // 끝난 Task를 거둔다(실패는 남기고 다음 Task가 남은 작업을 다시 한다).
    WorkerTaskHandle& task = worker_->task;
    if (task.IsValid()) {
        // 본문은 끝났는데 scheduler가 아직 완료를 게시하지 않았으면 게시를 기다린다 — 본문의
        // 깨움으로 온 Pump가 Running을 보고 다음 Task를 띄우지 않으면 남은 작업이 대기 상한까지
        // 멈춘다(UO2c 리뷰 L2). 본문이 이미 돌아왔으므로 기다림은 scheduler의 마무리뿐이다.
        if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&worker_->bodyFinished) != 0) {
            if (auto waited = WaitDistanceFieldTask(); !waited) {
                return Result<bool>::Failure(waited.Error());
            }
        }

        auto status = task.Status();
        if (!status) {
            return Result<bool>::Failure(status.Error());
        }

        if (IsFontTextTaskDone(status.Value().state)) {
            worker_->Report(status.Value().state, status.Value().error);
            task.Reset();
            platform::AtomicStore<platform::MemoryOrder::Relaxed>(&worker_->bodyFinished, 0u);
        }
    }

    // 만든 거리장을 칸에 쓴다(페이지 쓰기는 이 스레드만 — Task는 생성만 한다).
    if (cache_->CommitDistanceFields() > 0) {
        distanceFieldsReplaced_ = true;
    }

    if (!task.IsValid() && cache_->PendingDistanceFieldCount() > 0) {
        text::GlyphCache* const cache = cache_.Get();
        uint32* const bodyFinished = &worker_->bodyFinished;
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator_, [cache, bodyFinished](WorkerTaskContext& context) noexcept {
                if (auto made = cache->GenerateDistanceFields(DistanceFieldJobBudget); !made) {
                    context.Fail(made.Error());
                    platform::AtomicStore<platform::MemoryOrder::Release>(bodyFinished, 1u);
                    // 실패 전에 만든 결과가 있을 때만 깨운다: 메모리 부족이 이어질 때 Step이 쉬지
                    // 않고 Task를 다시 띄우지 않게, 반영할 것이 없으면 다음 시도는 다른 일로
                    // 깨거나 Run의 대기 상한 뒤다(리뷰 L4). 반영하면 그 수가 0이 되므로 깨움이
                    // 이어지지 않는다.
                    if (cache->GeneratedDistanceFieldCount() > 0) {
                        platform::WakeMessageWait();
                    }

                    return;
                }

                // 게임 lane의 대기를 깨워 다음 Step의 Pump가 결과를 반영하게 한다. 끝남 표시를
                // 먼저 써서 깨어난 Pump가 이 Task를 거두고 다음 Task를 띄우게 한다.
                platform::AtomicStore<platform::MemoryOrder::Release>(bodyFinished, 1u);
                platform::WakeMessageWait();
            });
        if (!body) {
            return Result<bool>::Failure(body.Error());
        }

        auto submitted = worker_->scheduler.Submit(Move(body.Value()));
        if (!submitted) {
            return Result<bool>::Failure(submitted.Error());
        }

        task = Move(submitted.Value());
    }

    // 위에서 실패로 나갔으면 남아 있다가 다음에 성공한 호출이 낸다.
    const bool replaced = distanceFieldsReplaced_;
    distanceFieldsReplaced_ = false;
    return Result<bool>::Success(replaced);
}

Result<void> FontText::FinishPendingDistanceFields() noexcept {
    if (cache_.Get() == nullptr || worker_.Get() == nullptr) {
        return Upload();
    }

    // 진행 중 Task의 완료를 기다린다(Task 대기 — 시간 대기 없음).
    if (auto waited = WaitDistanceFieldTask(); !waited) {
        return waited;
    }

    WorkerTaskHandle& task = worker_->task;
    if (task.IsValid()) {
        auto status = task.Status();
        if (!status) {
            return Result<void>::Failure(status.Error());
        }

        worker_->Report(status.Value().state, status.Value().error);
        task.Reset();
        platform::AtomicStore<platform::MemoryOrder::Relaxed>(&worker_->bodyFinished, 0u);
    }

    // 남은 작업은 이 스레드에서 만들고 반영한다.
    while (cache_->PendingDistanceFieldCount() > 0) {
        if (auto ran = cache_->RunPendingDistanceFields(DistanceFieldJobBudget); !ran) {
            return Result<void>::Failure(ran.Error());
        }
    }

    return Upload();
}

Result<void> FontText::WaitDistanceFieldTask() noexcept {
    if (worker_.Get() == nullptr || !worker_->task.IsValid()) {
        return Result<void>::Success();
    }

    auto waited = worker_->task.Wait();
    if (!waited) {
        return Result<void>::Failure(waited.Error());
    }

    // 무한 대기가 신호 없이 돌아오면 Task가 아직 끝나지 않은 것이다.
    return waited.Value() == platform::WaitResult::Signaled
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::Busy);
}

bool FontText::HasPendingGlyphs(Span<const PaintBox> boxes) const noexcept {
    // 모두 끝났으면 상자를 보지 않는다.
    if (cache_.Get() == nullptr ||
        (cache_->PendingDistanceFieldCount() == 0 && !cache_->HasDirtyRegions())) {
        return false;
    }

    const uint32 textures = cache_->TextureCount();
    for (const PaintBox& box : boxes) {
        for (uint32 index = 0; !box.resource.IsNull() && index < textures; ++index) {
            if (!(textures_.Resource(index) == box.resource)) {
                continue;
            }

            auto info = cache_->Texture(index);
            if (info && cache_->IsPending(index, TexelsOf(box, info.Value()))) {
                return true;
            }

            break;
        }
    }

    return false;
}

uint32 FontText::PendingDistanceFieldCount() const noexcept {
    return cache_.Get() != nullptr ? cache_->PendingDistanceFieldCount() : 0;
}

Result<ResolvedGlyph> FontText::Resolve(const PaintGlyphSource& source, float scale,
                                        const PaintGlyphOutline& outline) noexcept {
    if (cache_.Get() == nullptr) {
        return Result<ResolvedGlyph>::Failure(ErrorCode::NotReady);
    }

    if (!(scale > 0) || !math::IsFinite(scale) || source.face.IsNull() || !(outline.size >= 0) ||
        !math::IsFinite(outline.size) || !math::IsFinite(source.skew)) {
        return Result<ResolvedGlyph>::Failure(ErrorCode::InvalidArgument);
    }

    // face는 RasterGlyph가 넣은 이 글꼴의 번호다. 없어진 face의 글리프는 그리지 않는다(레이블이
    // 다시 셰이핑하면 새 번호를 받는다).
    const text::FontFaceId face = source.face;
    if (!faces_->Contains(face)) {
        return Result<ResolvedGlyph>::Success({});
    }

    if (outline.size > 0) {
        // 외곽선을 지원하지 않는 글리프(비트맵 strike·색 글리프)는 외곽선 pass가 건너뛴다(UE
        // SupportsOutline 거짓 — 채움 글리프가 그대로 나온다). 지원 여부는 셰이핑 때 cache에 든
        // 배율 1 채움 칸에서 먼저 본다 — 외곽선 키로 래스터해 atlas 칸을 쓰고 버리지 않게.
        auto fill =
            cache_->FindOrAdd(MakeKey(face, source.glyphIndex, source.size, source.skew, 1.0f, {}));
        if (!fill) {
            return Result<ResolvedGlyph>::Failure(fill.Error());
        }

        if (!fill.Value().valid || !fill.Value().supportsOutline) {
            return Result<ResolvedGlyph>::Success({});
        }
    }

    // 외곽선은 cache 키의 일부다(UE FFontOutlineSettings::IsIdenticalToForCaching — 색은 빠진다).
    // 거리장 글리프는 외곽선으로 바깥 spread를 넓힌다(UE FontCache 1349행).
    const text::GlyphKey key = MakeKey(face, source.glyphIndex, source.size, source.skew, scale,
                                       {.size = outline.size,
                                        .mitered = outline.mitered,
                                        .separateFillAlpha = outline.separateFillAlpha});
    auto cached = cache_->FindOrAdd(key);
    if (!cached) {
        return Result<ResolvedGlyph>::Failure(cached.Error());
    }

    const text::CachedGlyph& entry = cached.Value();
    if (!entry.valid || entry.rect.width == 0 || entry.rect.height == 0) {
        return Result<ResolvedGlyph>::Success({});
    }

    auto info = cache_->Texture(entry.texture);
    if (!info) {
        return Result<ResolvedGlyph>::Failure(info.Error());
    }

    // 새 cache 텍스처는 지금 만들어 id를 받는다(화소는 Upload가 그 프레임 그리기 전에 맞춘다).
    if (textures_.Resource(entry.texture).IsNull()) {
        if (auto synced = textures_.Upload(*cache_); !synced) {
            return Result<ResolvedGlyph>::Failure(synced.Error());
        }
    }

    ResolvedGlyph resolved;
    if (entry.distanceField) {
        FontFieldPlacement field;
        if (!PlaceFontField(entry, info.Value(), key, field)) {
            return Result<ResolvedGlyph>::Success({});
        }

        resolved.resource = textures_.Resource(entry.texture);
        resolved.uv = field.uv;
        resolved.offset = field.offset;
        resolved.size = field.size;
        resolved.distanceField = field.field;
        return Result<ResolvedGlyph>::Success(resolved);
    }

    const FontBitmapPlacement placed = PlaceFontBitmap(entry, info.Value());
    resolved.resource = textures_.Resource(entry.texture);
    resolved.uv = placed.uv;
    resolved.offset = placed.offset;
    resolved.size = placed.size;
    return Result<ResolvedGlyph>::Success(resolved);
}

Result<void> FontText::PublishGlyphs(Span<PendingGlyph> pending, Array<LabelGlyph>& out) noexcept {
    // 새 글리프가 든 cache 텍스처를 GPU에 맞춘 뒤 브러시 handle을 채운다.
    if (auto synced = textures_.Upload(*cache_); !synced) {
        return synced;
    }

    out.Clear();
    if (auto reserved = out.TryReserve(pending.Size()); !reserved) {
        return reserved;
    }

    for (PendingGlyph& item : pending) {
        item.glyph.glyph.resource = textures_.Resource(item.texture);
        if (auto added = out.TryPushBack(item.glyph); !added) {
            return added;
        }
    }

    // TextLabel은 글리프를 논리 클러스터 순서로 받는다(셰이핑은 시각 순서다). 같은 클러스터 안의
    // 순서는 유지한다(안정 삽입 정렬 — 레이블 글리프 수는 작다).
    for (usize index = 1; index < out.Size(); ++index) {
        const LabelGlyph moving = out[index];
        usize slot = index;
        while (slot > 0 && out[slot - 1].clusterIndex > moving.clusterIndex) {
            out[slot] = out[slot - 1];
            --slot;
        }

        out[slot] = moving;
    }

    return Result<void>::Success();
}

Result<void> FontText::ShapeRuns(TextLabel& label, StringView plain, Span<const TextShapeRun> runs,
                                 const ParagraphShapeOptions& options,
                                 UiFontSourceId source) noexcept {
    if (font_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // run마다 다른 외곽선은 아직 없다(Docs/Design/UiToolkit 45.2절 12항 — 레이블 전체 외곽선은
    // TextLabel::SetOutline). 실린 외곽선을 조용히 버리지 않고 거부한다.
    if (options.defaultFont.outline.IsVisible()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const TextShapeRun& run : runs) {
        if (run.font.outline.IsVisible()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (!math::IsFinite(run.font.skew)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    AssetFonts assets(allocator_);
    auto paragraphFont = FindFont(source, options.defaultFont, assets);
    if (!paragraphFont) {
        return FinishAssetText(label, plain, source, assets,
                               Result<void>::Failure(paragraphFont.Error()));
    }

    // 여기서부터의 실패도 모두 FinishAssetText를 거친다(기다리던 레이블이 빈 칸으로 굳지 않게).
    Array<text::ParagraphRun> paragraphRuns(allocator_);
    if (auto reserved = paragraphRuns.TryReserve(runs.Size()); !reserved) {
        return FinishAssetText(label, plain, source, assets, Move(reserved));
    }

    for (const TextShapeRun& run : runs) {
        text::ResolvedCompositeFont* runFont = paragraphFont.Value();
        if (!run.object) {
            auto found = FindFont(source, run.font, assets);
            if (!found) {
                return FinishAssetText(label, plain, source, assets,
                                       Result<void>::Failure(found.Error()));
            }

            runFont = found.Value();
        }

        auto added = paragraphRuns.TryPushBack({.byteEnd = run.byteEnd,
                                                .object = run.object,
                                                .typeface = TypefaceName(run.font.typeface),
                                                .size = run.font.size,
                                                .letterSpacing = run.font.letterSpacing,
                                                .objectAdvance = run.objectAdvance,
                                                .objectAscent = run.objectAscent,
                                                .objectDescent = run.objectDescent,
                                                .font = runFont,
                                                .spaceBefore = run.spaceBefore,
                                                .spaceAfter = run.spaceAfter});
        if (!added) {
            return FinishAssetText(label, plain, source, assets, Move(added));
        }
    }

    if (assets.pending) {
        return FinishAssetText(label, plain, source, assets, label.SetPendingText(plain));
    }

    const auto shape = [&](text::ResolvedCompositeFont& font) noexcept {
        return text::RetryLostFaces(*faces_, [&]() noexcept {
            return ShapeRunsOnce(label, font, plain, runs, paragraphRuns.View(), options);
        });
    };
    auto shaped = shape(*paragraphFont.Value());
    if (NeedsHostFont(assets, shaped)) {
        for (text::ParagraphRun& run : paragraphRuns) {
            run.font = font_.Get();
        }

        shaped = shape(*font_);
    }

    return FinishAssetText(label, plain, source, assets, Move(shaped));
}

Result<void> FontText::ShapeRunsOnce(TextLabel& label, text::ResolvedCompositeFont& font,
                                     StringView plain, Span<const TextShapeRun> runs,
                                     Span<const text::ParagraphRun> paragraphRuns,
                                     const ParagraphShapeOptions& options) noexcept {
    text::ShapedParagraph shaped(allocator_);
    if (auto made =
            text::ShapeParagraphRuns(faces_->Backend(), font, plain, paragraphRuns,
                                     {.culture = options.culture,
                                      .direction = options.direction,
                                      .defaultTypeface = TypefaceName(options.defaultFont.typeface),
                                      .defaultSize = options.defaultFont.size,
                                      .hangulWrapping = hangulWrapping_},
                                     shaped);
        !made) {
        return made;
    }

    Array<PendingGlyph> pending(allocator_);
    for (const text::ParagraphGlyph& item : shaped.glyphs) {
        PendingGlyph made;
        auto visible = RasterGlyph(item.glyph, paragraphRuns[item.run].size,
                                   ClampFontTextSkew(runs[item.run].font.skew), item.penX,
                                   shaped.clusters[item.cluster].ascent, item.cluster, made);
        if (!visible) {
            return Result<void>::Failure(visible.Error());
        }

        if (visible.Value()) {
            if (auto added = pending.TryPushBack(made); !added) {
                return added;
            }
        }
    }

    Array<LabelGlyph> glyphs(allocator_);
    if (auto published = PublishGlyphs(pending.View(), glyphs); !published) {
        return published;
    }

    // 클러스터 글꼴의 밑줄 자리(선 위 끝 — FreeType 밑줄 위치는 선 가운데, 아래가 음수)·두께다.
    Array<LabelDecoration> decorations(allocator_);
    if (auto sized = decorations.TryResize(shaped.clusters.Size()); !sized) {
        return sized;
    }

    for (usize i = 0; i < shaped.clusters.Size(); ++i) {
        const text::FontMetrics& metrics = shaped.runMetrics[shaped.clusterRuns[i]];
        if (metrics.underlineThickness > 0) {
            decorations[i].lineThickness = metrics.underlineThickness;
            decorations[i].underlineOffset =
                -metrics.underlinePosition - metrics.underlineThickness * 0.5f;
        }
    }

    const text::FontMetrics& paragraph = shaped.paragraph;
    return label.SetShapedText(plain, shaped.clusters.View(), glyphs.View(), paragraph.lineHeight,
                               shaped.rightToLeft, decorations.View(),
                               ParagraphBaseline(paragraph));
}

} // namespace rocks::ui
