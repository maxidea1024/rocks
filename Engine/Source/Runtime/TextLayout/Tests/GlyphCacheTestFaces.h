#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <TextLayout/FontAtlas.h>
#include <TextLayout/FontFaceCache.h>
#include <TextLayout/GlyphCache.h>
#include <TextLayout/TextBackend.h>
#include <string.h>

// 글리프 cache 시험이 함께 쓰는 가짜 글꼴이다(TextLayout·UiRender 시험). 정해진 크기의 비트맵을
// 내는 face라 FreeType 없이 칸의 위치와 화소를 정확히 단언한다.
//
// 사용 예:
//   FakeFaces faces;
//   REQUIRE(faces.Create(allocator));
//   auto cache = text::GlyphCache::TryCreate(allocator, *faces.cache, {.alphaAtlasSize = 128});
//   cache.Value()->FindOrAdd(Key(faces.id, 10));   // 10 × 10 화소 글리프
namespace rocks::glyph_cache_test {

// 가짜 face의 글리프 번호 규칙: 번호 = 한 변(화소). 아래 번호는 특별한 뜻이다.
inline constexpr uint32 FailingGlyph = 9000;
inline constexpr uint32 OutOfMemoryGlyph = 9001;
inline constexpr uint32 ColorGlyphBase = 5000;
inline constexpr int32 FakeBearingX = 3;
inline constexpr int32 FakeBearingY = 7;
inline constexpr uint8 FakeCoverage = 200;

// 가짜 face를 열고 거리장을 만드는 backend다. side 화소 정사각 거리장을 내고, failWiderThan보다
// 넓은 바깥 spread는 만들지 못한다(0이면 늘 만든다).
class FakeFieldBackend final : public text::TextBackend {
public:
    Result<int32> CountSubFaces(const text::FontFaceData&) noexcept override {
        return Result<int32>::Failure(ErrorCode::Unsupported);
    }

    Result<UniquePtr<text::BackendFace>> OpenFace(const text::FontFaceDesc&) noexcept override;

    Result<void> FindBoundaries(text::TextBoundaryKind, StringView, StringView,
                                Array<usize>&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> ResolveBidi(StringView, text::TextBaseDirection, Array<text::BidiRun>&,
                             bool&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> GenerateDistanceField(const text::GlyphGeometry& outline,
                                       const text::DistanceFieldRequest& request,
                                       text::GlyphBitmap& out) const noexcept override {
        ++calls;
        contourCount = outline.contourEdgeEnds.Size();
        // 근사가 아닌 생성(GenerateDistanceFields — 잠금 밖)에서 한 번 hook을 부르고 메모리 부족을
        // 낸다(생성 중에 소유 스레드가 작업을 넣는 장면).
        if (!request.approximate && generating != nullptr) {
            const auto hook = generating;
            generating = nullptr;
            hook(context);
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (failWiderThan > 0 && request.emOuterSpread > failWiderThan) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        out.content = request.multichannel ? text::FontAtlasContent::DistanceField
                                           : text::FontAtlasContent::Alpha;
        out.width = static_cast<int32>(side);
        out.height = static_cast<int32>(side);
        out.bearingX = FakeBearingX;
        out.bearingY = FakeBearingY;
        const usize bytes =
            static_cast<usize>(side) * side * text::FontAtlasBytesPerPixel(out.content);
        if (!out.pixels.TryResize(bytes)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        memset(out.pixels.Data(), FakeCoverage, bytes);
        return Result<void>::Success();
    }

    uint32 side = 8;
    float failWiderThan = 0;
    // GenerateDistanceField를 부른 수다(자리표시·생성 모두).
    mutable uint32 calls = 0;
    // 다음 생성에서 한 번 부를 hook과 그 문맥이다.
    mutable void (*generating)(void*) noexcept = nullptr;
    void* context = nullptr;
    // 연 face가 센 래스터 호출 수다.
    int32 rasterCount = 0;
    // 참이면 연 face가 geometry를 준다(거리장을 만든다).
    bool geometry = false;
    // 참이면 geometry가 풀 수 없는 윤곽(좌표 범위 초과)이다.
    bool oversized = false;
    // ExtractGeometry를 부른 수다.
    int32 extractCount = 0;
    // 마지막 거리장 요청이 받은 윤곽 수다.
    mutable usize contourCount = 0;
    SystemAllocator faceAllocator;
};

// 결과가 모두 뻔한 가짜 face다. 래스터 호출 수를 연 backend에 센다.
class FakeFace final : public text::BackendFace {
public:
    explicit FakeFace(FakeFieldBackend& owner) noexcept : owner_(owner) {
    }

    Result<void> Info(text::FontFaceInfo&) noexcept override {
        return Result<void>::Success();
    }

    Result<text::FontMetrics> Metrics(float, float) noexcept override {
        return Result<text::FontMetrics>::Success({});
    }

    Result<uint32> GlyphIndex(uint32 codePoint) noexcept override {
        return Result<uint32>::Success(codePoint);
    }

    Result<void> Shape(const text::ShapeRunRequest&, Array<text::ShapedGlyph>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Rasterize(const text::GlyphRasterRequest& request,
                           text::GlyphBitmap& out) noexcept override {
        ++owner_.rasterCount;
        if (request.glyphIndex == FailingGlyph) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (request.glyphIndex == OutOfMemoryGlyph) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const bool color = request.glyphIndex >= ColorGlyphBase;
        const uint32 side = color ? request.glyphIndex - ColorGlyphBase : request.glyphIndex;
        out.content = color ? text::FontAtlasContent::Color : text::FontAtlasContent::Alpha;
        out.width = static_cast<int32>(side);
        out.height = static_cast<int32>(side);
        out.bearingX = FakeBearingX;
        out.bearingY = FakeBearingY;
        out.supportsOutline = true;
        const usize bytes =
            static_cast<usize>(side) * side * text::FontAtlasBytesPerPixel(out.content);
        if (!out.pixels.TryResize(bytes)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        memset(out.pixels.Data(), FakeCoverage, bytes);
        return Result<void>::Success();
    }

    // 겹친 두 삼각형이다. 풀면 윤곽이 하나가 된다.
    Result<void> ExtractGeometry(uint32, text::GlyphGeometry& out) noexcept override {
        ++owner_.extractCount;
        if (!owner_.geometry) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const float top = owner_.oversized ? 90000.0f : 900.0f;
        const text::GeometryPoint corners[] = {{0, 0},   {300, top}, {600, 0},
                                               {200, 0}, {500, top}, {800, 0}};
        out.Clear();
        out.unitsPerEm = 1000;
        for (usize index = 0; index < 6; ++index) {
            const usize next = index % 3 == 2 ? index - 2 : index + 1;
            if (!out.points.TryPushBack(corners[index]) || !out.points.TryPushBack(corners[next]) ||
                !out.edgeKinds.TryPushBack(text::GeometryEdgeKind::Line)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return out.contourEdgeEnds.TryPushBack(3) && out.contourEdgeEnds.TryPushBack(6)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

private:
    FakeFieldBackend& owner_;
};

inline Result<UniquePtr<text::BackendFace>>
FakeFieldBackend::OpenFace(const text::FontFaceDesc&) noexcept {
    auto made = UniquePtr<FakeFace>::TryMake(faceAllocator, *this);
    return made ? Result<UniquePtr<text::BackendFace>>::Success(Move(made.Value()))
                : Result<UniquePtr<text::BackendFace>>::Failure(made.Error());
}

// 가짜 face 하나를 둔 face cache다. GlyphCache보다 먼저 선언한다.
struct FakeFaces {
    ~FakeFaces() noexcept {
        if (!id.IsNull()) {
            cache->Release(id);
        }
    }

    bool Create(Allocator& allocator) noexcept {
        const uint8 bytes[] = {1};
        auto data = text::FontFaceData::TryCreate(allocator, bytes);
        auto made = UniquePtr<FakeFieldBackend>::TryMake(allocator);
        if (!data || !made) {
            return false;
        }

        backend = made.Value().Get();
        auto faces = text::FontFaceCache::TryCreate(allocator, Move(made.Value()));
        if (!faces) {
            return false;
        }

        cache = Move(faces.Value());
        auto acquired = cache->Acquire({.data = Move(data.Value())});
        if (!acquired) {
            return false;
        }

        id = acquired.Value();
        return true;
    }

    UniquePtr<text::FontFaceCache> cache;
    // cache가 소유한다.
    FakeFieldBackend* backend = nullptr;
    text::FontFaceId id{};
};

// 번호 glyph의 24 pt 키다(번호가 글리프의 한 변이다).
inline text::GlyphKey Key(text::FontFaceId face, uint32 glyph) noexcept {
    return {.face = face, .glyphIndex = glyph, .size = 24.0f, .scale = 1.0f};
}

} // namespace rocks::glyph_cache_test
