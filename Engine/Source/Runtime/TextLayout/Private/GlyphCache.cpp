// 글리프 cache의 CPU 부분이다(Docs/Design/Font 6.6절). 배치는 UE FSlateFontCache::AddNewEntry
// (FontCache.cpp 1077–1222행), flush 계수는 FSlateFlushableAtlasCache(TextureAtlas.cpp 412–476행)와
// 같다.
#include "TextLayoutLog.h"

#include <Core/Algorithms.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayout/GlyphGeometryResolve.h>
#include <string.h>

namespace rocks::text {

namespace {

uint32 ClampAtlasSize(uint32 size) noexcept {
    return size < MinFontAtlasSize ? MinFontAtlasSize
                                   : (size > MaxFontAtlasSize ? MaxFontAtlasSize : size);
}

uint64 FloatBits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

uint64 GlyphFaceHash(FontFaceId face) noexcept {
    constexpr uint32 GenerationShift = 32;
    return MixHash((static_cast<uint64>(face.generation) << GenerationShift) | face.index);
}

// 비슷한 spread가 한 거리장을 함께 쓰게 하는 범주다(UE FSdfGlyphEntryKey::GetSpreadCategory —
// 안쪽 spread는 쓰지 않는다).
int32 GlyphCacheSpreadCategory(float emOuterSpread) noexcept {
    return math::FloorToInt32(platform::PlatformMath::Log(emOuterSpread));
}

// 글리프를 만들 face를 연다. face가 기억한 열기 실패면 nullptr이다(그 글리프는 그리지 않는 것으로
// 기억한다). 없어진 face와 다시 시도할 수 있는 실패는 오류다(기억하지 않는다).
Result<BackendFace*> OpenGlyphFace(FontFaceCache& faces, FontFaceId id) noexcept {
    auto opened = faces.Open(id);
    if (opened || !faces.Contains(id) || opened.Error() == ErrorCode::WrongThread ||
        FontFaceCache::IsRetryable(opened.Error())) {
        return opened;
    }

    return Result<BackendFace*>::Success(nullptr);
}

// face 호출의 실패를 기억하지 않아야 하는지다: 다시 시도할 수 있거나, 글리프가 아니라 face를
// 읽지 못한 것이다. 다음 요청의 Open이 잃은 face를 칸에 기억한다.
bool IsTransientGlyphFailure(const BackendFace* face, ErrorCode error) noexcept {
    return FontFaceCache::IsRetryable(error) ||
           (face != nullptr && face->Failure() != ErrorCode::None);
}

usize PixelCount(const AtlasRect& rect) noexcept {
    return static_cast<usize>(rect.width) * rect.height;
}

// 글리프 수를 뺀 나머지가 같은지다.
bool IsSameUsage(const GlyphCacheUsage& a, const GlyphCacheUsage& b) noexcept {
    return a.face == b.face && a.distanceField == b.distanceField && a.size == b.size &&
           a.scale == b.scale && a.skew == b.skew && a.outline == b.outline;
}

// CollectUsage의 순서다(칸을 다시 쓴 face는 세대로 나눈다).
bool IsUsageBefore(const GlyphCacheUsage& a, const GlyphCacheUsage& b) noexcept {
    if (a.face.index != b.face.index) {
        return a.face.index < b.face.index;
    }

    if (a.face.generation != b.face.generation) {
        return a.face.generation < b.face.generation;
    }

    if (a.distanceField != b.distanceField) {
        return !a.distanceField;
    }

    if (a.size != b.size) {
        return a.size < b.size;
    }

    if (a.scale != b.scale) {
        return a.scale < b.scale;
    }

    if (a.outline.size != b.outline.size) {
        return a.outline.size < b.outline.size;
    }

    if (a.outline.mitered != b.outline.mitered) {
        return !a.outline.mitered;
    }

    if (a.outline.separateFillAlpha != b.outline.separateFillAlpha) {
        return !a.outline.separateFillAlpha;
    }

    return a.skew < b.skew;
}

// row와 같은 설정의 줄에 글리프 하나를 더한다(없으면 새 줄).
Result<void> CountUsage(Array<GlyphCacheUsage>& rows, GlyphCacheUsage row) noexcept {
    for (GlyphCacheUsage& existing : rows) {
        if (IsSameUsage(existing, row)) {
            ++existing.glyphs;
            return Result<void>::Success();
        }
    }

    row.glyphs = 1;
    return rows.TryPushBack(row);
}

} // namespace

uint64 GlyphCache::KeyHash::operator()(const GlyphKey& key) const noexcept {
    uint64 hash = GlyphFaceHash(key.face);
    hash = HashCombine(hash, MixHash(key.glyphIndex));
    hash = HashCombine(hash, MixHash(FloatBits(key.size)));
    hash = HashCombine(hash, MixHash(FloatBits(key.scale)));
    hash = HashCombine(hash, MixHash(FloatBits(key.skew)));
    hash = HashCombine(hash, MixHash(FloatBits(key.outline.size)));
    const uint64 flags =
        (key.outline.mitered ? 1u : 0u) | (key.outline.separateFillAlpha ? 2u : 0u);
    hash = HashCombine(hash, MixHash(flags));
    hash = HashCombine(hash, MixHash(static_cast<uint64>(key.mode)));
    return HashCombine(hash, MixHash(key.distanceFieldPpem));
}

uint64 GlyphCache::DistanceFieldKeyHash::operator()(const DistanceFieldKey& key) const noexcept {
    uint64 hash = GlyphFaceHash(key.face);
    hash = HashCombine(hash, MixHash(key.glyphIndex));
    hash = HashCombine(hash, MixHash(key.multichannel ? 1u : 0u));
    hash = HashCombine(hash, MixHash(key.ppem));
    return HashCombine(hash, MixHash(static_cast<uint64>(static_cast<uint32>(key.spreadCategory))));
}

uint64 GlyphCache::GeometryKeyHash::operator()(const GeometryKey& key) const noexcept {
    const uint64 hash = GlyphFaceHash(key.face);
    return HashCombine(hash, MixHash(key.glyphIndex));
}

GlyphCache::GlyphCache(Allocator& allocator, FontFaceCache& faces,
                       const GlyphCacheSettings& settings) noexcept
    : allocator_(allocator), faces_(faces), settings_(settings), glyphs_(allocator),
      distanceFields_(allocator), geometries_(allocator), pendingJobs_(allocator),
      generatedFields_(allocator), textures_(allocator), alphaPages_(allocator),
      colorPages_(allocator), distanceFieldPages_(allocator), nonAtlasTextures_(allocator) {
    settings_.alphaAtlasSize = ClampAtlasSize(settings.alphaAtlasSize);
    settings_.colorAtlasSize = ClampAtlasSize(settings.colorAtlasSize);
    settings_.distanceFieldAtlasSize = ClampAtlasSize(settings.distanceFieldAtlasSize);
    ResetFlushCounters();
    lastFlushRequestFrame_ = 0;
}

Result<UniquePtr<GlyphCache>> GlyphCache::TryCreate(Allocator& allocator, FontFaceCache& faces,
                                                    const GlyphCacheSettings& settings) noexcept {
    return UniquePtr<GlyphCache>::TryMake(allocator, allocator, faces, settings);
}

Result<CachedGlyph> GlyphCache::FindOrAdd(const GlyphKey& key) noexcept {
    if (key.face.IsNull() || !(key.size > 0.0f) || !(key.scale > 0.0f)) {
        return Result<CachedGlyph>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard guard(mutex_);
    if (key.mode != FontRasterMode::Bitmap && key.distanceFieldPpem > 0) {
        return FindOrAddDistanceField(key);
    }

    return FindOrAddBitmap(key);
}

Result<CachedGlyph> GlyphCache::FindOrAddBitmap(const GlyphKey& key) noexcept {
    // 비트맵은 거리장 설정과 무관하다.
    GlyphKey bitmapKey = key;
    bitmapKey.mode = FontRasterMode::Bitmap;
    bitmapKey.distanceFieldPpem = 0;
    if (const CachedGlyph* found = glyphs_.Find(bitmapKey)) {
        return Result<CachedGlyph>::Success(*found);
    }

    GlyphRasterRequest request;
    request.glyphIndex = key.glyphIndex;
    request.size = key.size;
    request.scale = key.scale;
    request.skew = key.skew;
    request.outline = key.outline;
    request.antialiasing = settings_.antialiasing;
    request.spanRasterizer = settings_.spanRasterizer;
    auto face = OpenGlyphFace(faces_, key.face);
    if (!face) {
        return Result<CachedGlyph>::Failure(face.Error());
    }

    GlyphBitmap bitmap(allocator_);
    CachedGlyph entry;
    const Result<void> rasterized = face.Value() != nullptr
                                        ? face.Value()->Rasterize(request, bitmap)
                                        : Result<void>::Failure(ErrorCode::Unsupported);
    if (rasterized) {
        auto placed = Place(bitmap);
        if (!placed) {
            return placed;
        }

        entry = placed.Value();
    } else if (IsTransientGlyphFailure(face.Value(), rasterized.Error())) {
        return Result<CachedGlyph>::Failure(rasterized.Error());
    }

    if (auto inserted = glyphs_.Insert(GlyphKey(bitmapKey), CachedGlyph(entry)); !inserted) {
        return Result<CachedGlyph>::Failure(inserted.Error());
    }

    return Result<CachedGlyph>::Success(entry);
}

Result<SharedPtr<const GlyphGeometry>> GlyphCache::GeometryOf(FontFaceId faceId,
                                                              uint32 glyphIndex) noexcept {
    const GeometryKey key{faceId, glyphIndex};
    if (const SharedPtr<const GlyphGeometry>* found = geometries_.Find(key)) {
        return Result<SharedPtr<const GlyphGeometry>>::Success(*found);
    }

    auto face = OpenGlyphFace(faces_, faceId);
    if (!face) {
        return Result<SharedPtr<const GlyphGeometry>>::Failure(face.Error());
    }

    auto made = SharedPtr<GlyphGeometry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<SharedPtr<const GlyphGeometry>>::Failure(made.Error());
    }

    SharedPtr<const GlyphGeometry> geometry;
    const Result<void> extracted = face.Value() != nullptr
                                       ? face.Value()->ExtractGeometry(glyphIndex, *made.Value())
                                       : Result<void>::Failure(ErrorCode::Unsupported);
    bool unresolved = false;
    if (extracted) {
        // 자리표시와 최종 거리장이 같은 윤곽을 쓰게 여기서 한 번만 푼다(14.8절).
        auto resolved = ResolveGlyphGeometry(*made.Value());
        if (!resolved) {
            return Result<SharedPtr<const GlyphGeometry>>::Failure(resolved.Error());
        }

        unresolved = resolved.Value() == GeometryResolution::Unresolved;
        geometry = SharedPtr<const GlyphGeometry>(Move(made.Value()));
    } else if (IsTransientGlyphFailure(face.Value(), extracted.Error())) {
        return Result<SharedPtr<const GlyphGeometry>>::Failure(extracted.Error());
    }

    if (auto inserted =
            geometries_.Insert(GeometryKey(key), SharedPtr<const GlyphGeometry>(geometry));
        !inserted) {
        return Result<SharedPtr<const GlyphGeometry>>::Failure(inserted.Error());
    }

    if (unresolved && unresolvedOutlines_++ == 0) {
        const FontFaceName name = faces_.Name(faceId);
        Log::Warning(LogTextLayout,
                     "The outline of glyph {Glyph} in \"{Family}\" ({Style}) could not be checked "
                     "for overlaps; its distance field may show notches",
                     glyphIndex, name.family, name.style);
    }

    return Result<SharedPtr<const GlyphGeometry>>::Success(Move(geometry));
}

Result<CachedGlyph> GlyphCache::FindOrAddDistanceField(const GlyphKey& key) noexcept {
    // 목표 ppem·spread다(UE GetSdfGlyphFontAtlasData 1339–1349·1420–1421행).
    const float targetPpem = static_cast<float>(ComputeFontPixelSize(key.size, key.scale)) > 1.0f
                                 ? static_cast<float>(ComputeFontPixelSize(key.size, key.scale))
                                 : 1.0f;
    const float sdfPpem = static_cast<float>(key.distanceFieldPpem);
    const float scale = targetPpem / sdfPpem;
    const float emOutline = math::Floor(key.outline.size * key.scale + 0.5f) / targetPpem;
    float emInner = DistanceFieldInnerSpreadPixels / targetPpem;
    emInner = emInner < MinDistanceFieldInnerSpread
                  ? MinDistanceFieldInnerSpread
                  : (emInner > MaxDistanceFieldInnerSpread ? MaxDistanceFieldInnerSpread : emInner);
    float emOuter = emInner + emOutline;
    emOuter = emOuter > MaxDistanceFieldOuterSpread ? MaxDistanceFieldOuterSpread : emOuter;
    const auto ceilHalfSpread = [sdfPpem](float emSpread) noexcept {
        float pixels = MinDistanceFieldHalfSpreadPixels;
        while (pixels < sdfPpem * emSpread) {
            pixels *= 2.0f;
        }

        return pixels / sdfPpem;
    };

    const bool multichannel = key.mode == FontRasterMode::Msdf;
    float outerSpread = ceilHalfSpread(emOuter);
    float innerSpread = ceilHalfSpread(emInner);
    const DistanceFieldKey fieldKey{key.face, key.glyphIndex, multichannel, key.distanceFieldPpem,
                                    GlyphCacheSpreadCategory(outerSpread)};

    const auto finalize = [scale](const CachedGlyph& stored) noexcept {
        // 가장자리 반 화소를 뺀 사각형이다(UE FinalizeEntry).
        CachedGlyph glyph = stored;
        glyph.quadBearingX = scale * (static_cast<float>(stored.bearingX) + 0.5f);
        glyph.quadBearingY = scale * (static_cast<float>(stored.bearingY) - 0.5f);
        glyph.quadWidth = scale * static_cast<float>(stored.rect.width - 1);
        glyph.quadHeight = scale * static_cast<float>(stored.rect.height - 1);
        return glyph;
    };

    // 같은 범주에 그릴 수 있는 거리장이 있는데 더 넓게 만드는 중인지다. 넓히다 실패하면(생성
    // 실패·텍스처 상한) 있던 항목을 두고 이번 요청만 실패로 돌려준다(UE FontCache 1570–1574행은
    // 상한에서 항목을 건드리지 않는다 — 다음 요청이 다시 시도한다).
    bool widening = false;
    if (const DistanceFieldEntry* found = distanceFields_.Find(fieldKey)) {
        // geometry가 없는 글리프는 spread와 무관하게 비트맵이다.
        if (!found->supported) {
            return FindOrAddBitmap(key);
        }

        // 배치에 실패한 글리프(valid 거짓)도 다시 시도하지 않는다(텍스처 상한 — flush까지).
        if (!found->glyph.valid) {
            return Result<CachedGlyph>::Success(found->glyph);
        }

        if (found->glyph.emOuterSpread >= outerSpread &&
            found->glyph.emInnerSpread >= innerSpread) {
            return Result<CachedGlyph>::Success(finalize(found->glyph));
        }

        // 넓히기에 이미 실패했으면 flush까지 다시 만들지 않는다(생성 실패는 spread와 무관하게 늘
        // 실패하고, 텍스처 상한은 flush 전에는 풀리지 않는다 — 49.2절 UO1b3 리뷰 L1).
        if (found->widenFailure == WidenFailure::Unsupported) {
            return FindOrAddBitmap(key);
        }

        if (found->widenFailure == WidenFailure::NoSpace) {
            return Result<CachedGlyph>::Success(CachedGlyph{});
        }

        // 모자라면 둘의 큰 spread로 새로 만든다(같은 범주라 키는 그대로다).
        outerSpread = math::Max(outerSpread, found->glyph.emOuterSpread);
        innerSpread = math::Max(innerSpread, found->glyph.emInnerSpread);
        widening = true;
    }

    auto geometry = GeometryOf(key.face, key.glyphIndex);
    if (!geometry) {
        return Result<CachedGlyph>::Failure(geometry.Error());
    }

    DistanceFieldRequest request;
    request.multichannel = multichannel;
    request.approximate = true;
    request.ppem = key.distanceFieldPpem;
    request.emOuterSpread = outerSpread;
    request.emInnerSpread = innerSpread;
    GlyphBitmap placeholder(allocator_);
    DistanceFieldEntry entry;
    if (geometry.Value().Get() != nullptr) {
        if (auto made =
                faces_.Backend().GenerateDistanceField(*geometry.Value(), request, placeholder);
            made) {
            entry.supported = true;
        } else if (made.Error() == ErrorCode::OutOfMemory) {
            return Result<CachedGlyph>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 넓히기 실패를 좁은 항목에 적는다(항목은 그대로 쓴다).
    const auto markWidenFailure = [this, &fieldKey](WidenFailure failure) noexcept {
        if (DistanceFieldEntry* stored = distanceFields_.Find(fieldKey)) {
            stored->widenFailure = failure;
        }
    };

    if (!entry.supported) {
        // 넓힌 거리장만 만들 수 없으면 좁은 항목은 그대로 쓰고 이번 요청은 비트맵으로 그린다.
        if (widening) {
            markWidenFailure(WidenFailure::Unsupported);
        } else {
            if (auto inserted = distanceFields_.InsertOrAssign(DistanceFieldKey(fieldKey),
                                                               DistanceFieldEntry(entry));
                !inserted) {
                return Result<CachedGlyph>::Failure(inserted.Error());
            }
        }

        return FindOrAddBitmap(key);
    }

    auto placed = Place(placeholder);
    if (!placed) {
        return placed;
    }

    CachedGlyph glyph = placed.Value();
    if (!glyph.valid && widening) {
        markWidenFailure(WidenFailure::NoSpace);
        return Result<CachedGlyph>::Success(glyph);
    }

    glyph.distanceField = true;
    glyph.supportsOutline = true;
    glyph.emOuterSpread = outerSpread;
    glyph.emInnerSpread = innerSpread;
    if (glyph.valid && glyph.texture < textures_.Size() &&
        textures_[glyph.texture].page.Get() != nullptr) {
        // 거리장은 여백을 뺀 칸과 거리장 bearing을 쓴다(UE TryAddToAtlas).
        glyph.rect = {glyph.rect.x + FontAtlasPadding, glyph.rect.y + FontAtlasPadding,
                      glyph.rect.width - FontAtlasPadding * 2,
                      glyph.rect.height - FontAtlasPadding * 2};
    }

    glyph.bearingX = placeholder.bearingX;
    glyph.bearingY = placeholder.bearingY;
    // SdfApproximation은 자리표시만 쓴다(UE bPlaceholderOnly).
    glyph.pending = glyph.valid && key.mode != FontRasterMode::SdfApproximation;
    if (glyph.pending) {
        DistanceFieldJob job;
        job.key = fieldKey;
        job.geometry = geometry.Value();
        job.request = request;
        job.request.approximate = false;
        job.texture = glyph.texture;
        job.inner = glyph.rect;
        job.generation = flushGeneration_;
        if (auto queued = pendingJobs_.TryPushBack(Move(job)); !queued) {
            return Result<CachedGlyph>::Failure(queued.Error());
        }
    }

    entry.glyph = glyph;
    if (auto inserted =
            distanceFields_.InsertOrAssign(DistanceFieldKey(fieldKey), DistanceFieldEntry(entry));
        !inserted) {
        if (glyph.pending) {
            (void)pendingJobs_.TryPopBack();
        }

        return Result<CachedGlyph>::Failure(inserted.Error());
    }

    return Result<CachedGlyph>::Success(glyph.valid ? finalize(glyph) : glyph);
}

Result<uint32> GlyphCache::GenerateDistanceFields(uint32 maxJobs) noexcept {
    uint32 made = 0;
    while (made < maxJobs) {
        GeneratedField result(allocator_);
        {
            platform::LockGuard guard(mutex_);
            if (pendingJobs_.Size() == 0) {
                break;
            }

            // 반영 목록 자리를 먼저 잡는다(만든 뒤 넣지 못해 결과를 잃지 않게). 다른 생성기가
            // 만드는 중인 작업의 자리까지 잡는다.
            if (auto reserved =
                    generatedFields_.TryReserve(generatedFields_.Size() + generatingJobs_ + 1);
                !reserved) {
                return Result<uint32>::Failure(reserved.Error());
            }

            result.job = Move(pendingJobs_[0]);
            (void)pendingJobs_.TryRemoveAt(0);
            ++generatingJobs_;
        }

        // 생성은 잠금 밖에서 한다(geometry는 불변, backend 생성은 스레드 안전 — 6.7절). 페이지는
        // 건드리지 않는다(소유 스레드의 Texture·업로드와 겹치지 않게 — 49.2절 UO1b4).
        const Result<void> generated = faces_.Backend().GenerateDistanceField(
            *result.job.geometry, result.job.request, result.field);
        platform::LockGuard guard(mutex_);
        --generatingJobs_;
        if (!generated && generated.Error() == ErrorCode::OutOfMemory) {
            // 작업을 대기 목록 앞으로 돌린다(flush 뒤에 만든 작업이면 버린다).
            if (result.job.generation == flushGeneration_) {
                // TryInsert는 실패하면 인자를 옮기지 않는다(실패한 작업의 칸을 푼다).
                if (auto requeued = pendingJobs_.TryInsert(Move(result.job), 0); !requeued) {
                    AbandonDistanceFieldJob(result.job);
                }
            }

            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        ++made;
        if (result.job.generation != flushGeneration_) {
            continue;
        }

        result.generated = static_cast<bool>(generated);
        if (auto queued = generatedFields_.TryPushBack(Move(result)); !queued) {
            AbandonDistanceFieldJob(result.job);
            return Result<uint32>::Failure(queued.Error());
        }
    }

    return Result<uint32>::Success(made);
}

uint32 GlyphCache::CommitDistanceFields() noexcept {
    platform::LockGuard guard(mutex_);
    uint32 committed = 0;
    for (GeneratedField& result : generatedFields_) {
        const DistanceFieldJob& job = result.job;
        if (job.generation != flushGeneration_) {
            continue;
        }

        // 칸은 flush 전까지 이 작업 것이라 항목이 더 큰 spread로 바뀌었어도 채운다(이미 기록된
        // 그리기가 옛 칸을 쓸 수 있다).
        if (result.generated && static_cast<uint32>(result.field.width) == job.inner.width &&
            static_cast<uint32>(result.field.height) == job.inner.height &&
            job.texture < textures_.Size() && textures_[job.texture].page.Get() != nullptr) {
            if (auto replaced =
                    textures_[job.texture].page->Replace(job.inner, result.field.pixels.View());
                !replaced) {
                Log::Warning(LogTextLayout, "Cannot replace a distance field placeholder");
            }
        }

        // 실패해도 자리표시를 그대로 쓴다(UE와 같이 다시 시도하지 않는다). 항목이 지금도 이 칸을
        // 가리킬 때만 pending을 푼다(바뀐 항목은 제 작업이 푼다).
        DistanceFieldEntry* entry = distanceFields_.Find(job.key);
        if (entry != nullptr && entry->glyph.texture == job.texture &&
            entry->glyph.rect == job.inner) {
            entry->glyph.pending = false;
        }

        ++committed;
    }

    generatedFields_.Clear();
    return committed;
}

Result<uint32> GlyphCache::RunPendingDistanceFields(uint32 maxJobs) noexcept {
    auto made = GenerateDistanceFields(maxJobs);
    if (!made) {
        return made;
    }

    (void)CommitDistanceFields();
    return made;
}

uint32 GlyphCache::PendingDistanceFieldCount() const noexcept {
    platform::LockGuard guard(mutex_);
    return static_cast<uint32>(pendingJobs_.Size() + generatedFields_.Size()) + generatingJobs_;
}

uint32 GlyphCache::GeneratedDistanceFieldCount() const noexcept {
    platform::LockGuard guard(mutex_);
    return static_cast<uint32>(generatedFields_.Size());
}

bool GlyphCache::TextureLimitReached() noexcept {
    if (textures_.Size() < MaxFontTextures) {
        return false;
    }

    if (!textureLimitWarned_) {
        textureLimitWarned_ = true;
        Log::Warning(LogTextLayout,
                     "Font cache has reached {Count} textures; new glyphs are not cached until "
                     "the next flush",
                     MaxFontTextures);
    }

    return true;
}

void GlyphCache::AbandonDistanceFieldJob(const DistanceFieldJob& job) noexcept {
    Log::Error(LogTextLayout,
               "A distance field job was lost for lack of memory; the glyph keeps its placeholder");
    DistanceFieldEntry* entry = distanceFields_.Find(job.key);
    if (entry != nullptr && entry->glyph.texture == job.texture && entry->glyph.rect == job.inner) {
        entry->glyph.pending = false;
    }
}

Result<CachedGlyph> GlyphCache::Place(const GlyphBitmap& bitmap) noexcept {
    CachedGlyph entry;
    entry.content = bitmap.content;
    entry.bitmapRenderScale = bitmap.bitmapRenderScale;
    entry.supportsOutline = bitmap.supportsOutline;
    const uint32 width = static_cast<uint32>(bitmap.width);
    const uint32 height = static_cast<uint32>(bitmap.height);
    // 빈칸처럼 잉크가 없는 글리프는 atlas 칸을 얻지 않는다. 그리는 쪽은 빈 rect를 건너뛴다.
    if (width == 0 || height == 0) {
        entry.valid = true;
        return Result<CachedGlyph>::Success(entry);
    }

    const uint32 atlasSize = AtlasSizeOf(bitmap.content);

    // 한 변이 atlas보다 크면 atlas 밖 텍스처다(UE FontCache.cpp 1100–1143행).
    if (width > atlasSize || height > atlasSize) {
        // 상한이면 화소를 복사하지 않는다(UE FontCache.cpp 1570–1579행).
        if (TextureLimitReached()) {
            return Result<CachedGlyph>::Success(CachedGlyph{});
        }

        Log::Warning(LogTextLayout,
                     "Glyph {Width}x{Height} does not fit a {Size} px font atlas; using a "
                     "separate texture",
                     width, height, atlasSize);
        FontTexture texture(allocator_);
        texture.content = bitmap.content;
        texture.width = width;
        texture.height = height;
        texture.dirty = true;
        if (auto copied = texture.pixels.TryAppend(bitmap.pixels.View()); !copied) {
            return Result<CachedGlyph>::Failure(copied.Error());
        }

        uint32 index = 0;
        auto added = AddTexture(Move(texture), index);
        if (!added) {
            return Result<CachedGlyph>::Failure(added.Error());
        }

        if (!added.Value()) {
            return Result<CachedGlyph>::Success(CachedGlyph{});
        }

        if (auto listed = nonAtlasTextures_.TryPushBack(index); !listed) {
            (void)textures_.TryPopBack();
            return Result<CachedGlyph>::Failure(listed.Error());
        }

        if (!flushRequested_) {
            UpdateFlushCounters();
        }

        entry.valid = true;
        entry.texture = index;
        entry.rect = {0, 0, width, height};
        entry.bearingX = bitmap.bearingX;
        entry.bearingY = bitmap.bearingY;
        return Result<CachedGlyph>::Success(entry);
    }

    const auto fill = [&](uint32 index, const AtlasRect& slot) noexcept {
        entry.valid = true;
        entry.texture = index;
        entry.rect = slot;
        entry.bearingX = bitmap.bearingX - static_cast<int32>(FontAtlasPadding);
        entry.bearingY = bitmap.bearingY + static_cast<int32>(FontAtlasPadding);
    };

    Array<uint32>& pages = PagesOf(bitmap.content);
    for (const uint32 index : pages) {
        AtlasRect slot;
        auto added = textures_[index].page->Add(width, height, bitmap.pixels.View(), slot);
        if (!added) {
            return Result<CachedGlyph>::Failure(added.Error());
        }

        if (added.Value()) {
            fill(index, slot);
            return Result<CachedGlyph>::Success(entry);
        }
    }

    // 새 페이지다. 상한이면 페이지를 만들지 않는다(UE FontCache.cpp 1570–1579행 — 49.2절 UO1b3
    // 리뷰 L1).
    if (TextureLimitReached()) {
        return Result<CachedGlyph>::Success(CachedGlyph{});
    }

    auto page = FontAtlasPage::TryCreate(allocator_, atlasSize, atlasSize, bitmap.content);
    if (!page) {
        return Result<CachedGlyph>::Failure(page.Error());
    }

    AtlasRect slot;
    auto added = page.Value()->Add(width, height, bitmap.pixels.View(), slot);
    if (!added) {
        return Result<CachedGlyph>::Failure(added.Error());
    }

    FontTexture texture(allocator_);
    texture.content = bitmap.content;
    texture.width = atlasSize;
    texture.height = atlasSize;
    texture.dirty = true;
    texture.page = Move(page.Value());
    uint32 index = 0;
    auto appended = AddTexture(Move(texture), index);
    if (!appended) {
        return Result<CachedGlyph>::Failure(appended.Error());
    }

    if (!appended.Value()) {
        return Result<CachedGlyph>::Success(CachedGlyph{});
    }

    if (auto listed = pages.TryPushBack(index); !listed) {
        (void)textures_.TryPopBack();
        return Result<CachedGlyph>::Failure(listed.Error());
    }

    if (!flushRequested_) {
        UpdateFlushCounters();
    }

    if (added.Value()) {
        fill(index, slot);
    }

    return Result<CachedGlyph>::Success(entry);
}

Result<bool> GlyphCache::AddTexture(FontTexture&& texture, uint32& outIndex) noexcept {
    if (textures_.Size() >= MaxFontTextures) {
        Log::Warning(LogTextLayout, "Font cache has reached {Count} textures", MaxFontTextures);
        return Result<bool>::Success(false);
    }

    if (auto added = textures_.TryPushBack(Move(texture)); !added) {
        return Result<bool>::Failure(added.Error());
    }

    outIndex = static_cast<uint32>(textures_.Size() - 1);
    return Result<bool>::Success(true);
}

Array<uint32>& GlyphCache::PagesOf(FontAtlasContent content) noexcept {
    switch (content) {
    case FontAtlasContent::Color:
        return colorPages_;
    case FontAtlasContent::DistanceField:
        return distanceFieldPages_;
    case FontAtlasContent::Alpha:
    default:
        return alphaPages_;
    }
}

uint32 GlyphCache::AtlasSizeOf(FontAtlasContent content) const noexcept {
    switch (content) {
    case FontAtlasContent::Color:
        return settings_.colorAtlasSize;
    case FontAtlasContent::DistanceField:
        return settings_.distanceFieldAtlasSize;
    case FontAtlasContent::Alpha:
    default:
        return settings_.alphaAtlasSize;
    }
}

void GlyphCache::UpdateFlushCounters() noexcept {
    bool requested = false;
    requested |= UpdateCounter(static_cast<int32>(alphaPages_.Size()), alphaCounter_,
                               settings_.maxAtlasPagesBeforeFlush, settings_.growAtlasFrameWindow);
    requested |= UpdateCounter(static_cast<int32>(colorPages_.Size()), colorCounter_,
                               settings_.maxAtlasPagesBeforeFlush, settings_.growAtlasFrameWindow);
    requested |=
        UpdateCounter(static_cast<int32>(distanceFieldPages_.Size()), distanceFieldCounter_,
                      settings_.maxAtlasPagesBeforeFlush, settings_.growAtlasFrameWindow);
    requested |=
        UpdateCounter(static_cast<int32>(nonAtlasTextures_.Size()), nonAtlasCounter_,
                      settings_.maxNonAtlasTexturesBeforeFlush, settings_.growNonAtlasFrameWindow);
    if (requested) {
        ResetFlushCounters();
    }
}

bool GlyphCache::UpdateCounter(int32 current, FlushCounter& counter, int32 initialMax,
                               int32 frameWindow) noexcept {
    if (current <= counter.currentMax) {
        return false;
    }

    if (current <= initialMax) {
        // 초기 한도가 바뀌었을 수 있다(UE와 같다).
        counter.currentMax = initialMax;
        return false;
    }

    const uint64 sinceRequest = frame_ - lastFlushRequestFrame_;
    if (sinceRequest <= static_cast<uint64>(frameWindow)) {
        // flush 직후 다시 찼으면 실제로 많이 쓰는 것이므로 한도를 올린다.
        counter.currentMax = current;
        Log::Warning(LogTextLayout,
                     "Raising the font cache flush threshold to {Count} textures; a lot of font "
                     "data is cached",
                     current);
        return false;
    }

    Log::Info(LogTextLayout, "Font atlases out of space ({Count}/{Max} textures); flush requested",
              current, counter.currentMax);
    flushRequested_ = true;
    return true;
}

void GlyphCache::ResetFlushCounters() noexcept {
    alphaCounter_.currentMax = settings_.maxAtlasPagesBeforeFlush;
    colorCounter_.currentMax = settings_.maxAtlasPagesBeforeFlush;
    distanceFieldCounter_.currentMax = settings_.maxAtlasPagesBeforeFlush;
    nonAtlasCounter_.currentMax = settings_.maxNonAtlasTexturesBeforeFlush;
    lastFlushRequestFrame_ = frame_;
}

uint32 GlyphCache::TextureCount() const noexcept {
    platform::LockGuard guard(mutex_);
    return static_cast<uint32>(textures_.Size());
}

Result<FontTextureInfo> GlyphCache::Texture(uint32 index) const noexcept {
    platform::LockGuard guard(mutex_);
    if (index >= textures_.Size()) {
        return Result<FontTextureInfo>::Failure(ErrorCode::InvalidArgument);
    }

    const FontTexture& texture = textures_[index];
    FontTextureInfo info;
    info.content = texture.content;
    info.atlas = texture.page.Get() != nullptr;
    info.width = texture.width;
    info.height = texture.height;
    info.pixels = info.atlas ? texture.page->Pixels() : texture.pixels.View();
    return Result<FontTextureInfo>::Success(info);
}

bool GlyphCache::HasDirtyRegions() const noexcept {
    platform::LockGuard guard(mutex_);
    for (const FontTexture& texture : textures_) {
        if (texture.dirty || (texture.page.Get() != nullptr && texture.page->HasDirtyRegion())) {
            return true;
        }
    }

    return false;
}

bool GlyphCache::IsPending(uint32 index, const AtlasRect& region) const noexcept {
    platform::LockGuard guard(mutex_);
    if (index >= textures_.Size()) {
        return false;
    }

    const FontTexture& texture = textures_[index];
    if (texture.dirty || (texture.page.Get() != nullptr && texture.page->IsDirty(region))) {
        return true;
    }

    // 만드는 중인 작업은 목록에 없고 항목만 그 칸을 가리킨다.
    bool pending = false;
    distanceFields_.ForEach([&](const DistanceFieldKey&, const DistanceFieldEntry& entry) noexcept {
        pending = pending || (entry.glyph.pending && entry.glyph.texture == index &&
                              Overlaps(entry.glyph.rect, region));
    });
    // 더 넓은 거리장으로 바뀐 항목의 옛 칸은 작업만 가리킨다.
    const auto fills = [&](const DistanceFieldJob& job) noexcept {
        return job.texture == index && Overlaps(job.inner, region);
    };
    for (usize job = 0; !pending && job < pendingJobs_.Size(); ++job) {
        pending = fills(pendingJobs_[job]);
    }

    for (usize job = 0; !pending && job < generatedFields_.Size(); ++job) {
        pending = fills(generatedFields_[job].job);
    }

    return pending;
}

bool GlyphCache::TakeDirtyRegion(uint32 index, AtlasRect& out) noexcept {
    platform::LockGuard guard(mutex_);
    if (index >= textures_.Size()) {
        return false;
    }

    FontTexture& texture = textures_[index];
    if (texture.dirty) {
        // 새 텍스처는 전체를 올린다(페이지의 칸 단위 기록은 함께 비운다).
        texture.dirty = false;
        if (texture.page.Get() != nullptr) {
            AtlasRect ignored;
            (void)texture.page->TakeDirtyRegion(ignored);
        }

        out = {0, 0, texture.width, texture.height};
        return true;
    }

    return texture.page.Get() != nullptr && texture.page->TakeDirtyRegion(out);
}

void GlyphCache::RestoreDirtyRegion(uint32 index, const AtlasRect& region) noexcept {
    platform::LockGuard guard(mutex_);
    if (index >= textures_.Size()) {
        return;
    }

    FontTexture& texture = textures_[index];
    if (texture.page.Get() != nullptr) {
        texture.page->RestoreDirtyRegion(region);
    } else {
        texture.dirty = true;
    }
}

void GlyphCache::RequestFlush() noexcept {
    platform::LockGuard guard(mutex_);
    flushRequested_ = true;
}

bool GlyphCache::AdvanceFrame() noexcept {
    platform::LockGuard guard(mutex_);
    const bool flush = flushRequested_;
    if (flush) {
        Flush();
        flushRequested_ = false;
    }

    ++frame_;
    return flush;
}

void GlyphCache::Flush() noexcept {
    glyphs_.Clear();
    distanceFields_.Clear();
    geometries_.Clear();
    pendingJobs_.Clear();
    // 만드는 중인 작업은 세대가 달라 GenerateDistanceFields가 버린다.
    generatedFields_.Clear();
    ++flushGeneration_;
    textureLimitWarned_ = false;
    textures_.Clear();
    alphaPages_.Clear();
    colorPages_.Clear();
    distanceFieldPages_.Clear();
    nonAtlasTextures_.Clear();
}

GlyphCacheStats GlyphCache::Stats() const noexcept {
    platform::LockGuard guard(mutex_);
    GlyphCacheStats stats;
    stats.glyphs = glyphs_.Count() + distanceFields_.Count();
    stats.alphaPages = static_cast<uint32>(alphaPages_.Size());
    stats.colorPages = static_cast<uint32>(colorPages_.Size());
    stats.distanceFieldPages = static_cast<uint32>(distanceFieldPages_.Size());
    stats.nonAtlasTextures = static_cast<uint32>(nonAtlasTextures_.Size());
    stats.unresolvedOutlines = unresolvedOutlines_;
    for (const FontTexture& texture : textures_) {
        stats.textureBytes += static_cast<usize>(texture.width) * texture.height *
                              FontAtlasBytesPerPixel(texture.content);
        stats.texturePixels += static_cast<usize>(texture.width) * texture.height;
    }

    for (const auto entry : glyphs_) {
        stats.glyphPixels += entry.value.valid ? PixelCount(entry.value.rect) : 0;
    }

    for (const auto entry : distanceFields_) {
        stats.glyphPixels += entry.value.glyph.valid ? PixelCount(entry.value.glyph.rect) : 0;
    }

    return stats;
}

Result<void> GlyphCache::CollectUsage(Array<GlyphCacheUsage>& out) const noexcept {
    platform::LockGuard guard(mutex_);
    out.Clear();
    Result<void> counted = Result<void>::Success();
    for (const auto entry : glyphs_) {
        if (counted && entry.value.valid) {
            counted = CountUsage(out, {.face = entry.key.face,
                                       .size = entry.key.size,
                                       .scale = entry.key.scale,
                                       .skew = entry.key.skew,
                                       .outline = entry.key.outline});
        }
    }

    for (const auto entry : distanceFields_) {
        if (counted && entry.value.glyph.valid) {
            counted = CountUsage(out, {.face = entry.key.face,
                                       .distanceField = true,
                                       .size = static_cast<float>(entry.key.ppem)});
        }
    }

    if (!counted) {
        out.Clear();
        return counted;
    }

    algo::Sort(Span<GlyphCacheUsage>(out.Data(), out.Size()), IsUsageBefore);
    return Result<void>::Success();
}

} // namespace rocks::text
