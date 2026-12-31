#include "AtlasUpload.h"

#include <UiRender/VectorImageAtlas.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Algorithms.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <RasterCodec/RasterDistanceField.h>
#include <TextLayout/FontAtlas.h>
#include <TraceCapture/TraceCounter.h>

#include "RocksNanoSvg.h"

// 벡터 이미지 atlas다(Docs/Design/UiToolkit 17.2절).
namespace rocks::ui {

namespace {

// RGBA 화소 byte 수다.
constexpr uint32 RgbaBytes = 4;

// 살아 있는 모든 벡터 이미지 atlas의 페이지(단독 텍스처 포함)
// 합이다(Docs/Design/UiToolkit 53.10.4절 4항).
TraceCounter VectorPages{"ui.atlas.vector_pages", TraceCounterKind::Integer};

// 키 경로 확장자다.
constexpr StringView SvgExtension = ".svg";

// 디렉터리 경로 버퍼 byte 수다.
constexpr usize PathBufferBytes = 1024;

// 래스터 자리 키다(그림, 화소 크기).
struct RasterKey {
    uint64 image = 0;
    uint32 width = 0;
    uint32 height = 0;

    friend bool operator==(const RasterKey&, const RasterKey&) noexcept = default;
};

struct RasterKeyHash {
    uint64 operator()(const RasterKey& key) const noexcept {
        return HashCombine(HashCombine(MixHash(key.image), key.width), key.height);
    }
};

// 거리장 자리 키다(그림, 그림 영역 화소 크기, spread).
struct FieldKey {
    uint64 image = 0;
    uint32 width = 0;
    uint32 height = 0;
    uint32 spread = 0;

    friend bool operator==(const FieldKey&, const FieldKey&) noexcept = default;
};

struct FieldKeyHash {
    uint64 operator()(const FieldKey& key) const noexcept {
        return HashCombine(HashCombine(HashCombine(MixHash(key.image), key.width), key.height),
                           key.spread);
    }
};

// 덮임으로 읽는 RGBA 화소의 alpha 위치와 최댓값이다.
constexpr usize RgbaAlphaOffset = 3;
constexpr float RgbaAlphaMax = 255.0f;

// half float의 byte 수와 한 byte의 bit 수다(R16Float 화소를 little-endian으로 쓴다).
constexpr usize HalfFloatBytes = 2;
constexpr uint32 BitsPerByte = 8;
constexpr uint16 LowByteMask = 0xFF;

// 파싱한 그림을 지우는 삭제기다.
struct ImageDeleter {
    void operator()(RocksNanoSvgImage* image) const noexcept {
        RocksNanoSvgDelete(image);
    }
};

// 원문을 0으로 끝나는 쓰기 가능한 사본으로 파싱한다(nanosvg가 입력을 바꾼다).
RocksNanoSvgImage* ParseCopy(Allocator& allocator, Span<const uint8> source) noexcept {
    Array<char> text(allocator);
    if (!text.TryResize(source.Size() + 1)) {
        return nullptr;
    }

    for (usize i = 0; i < source.Size(); ++i) {
        text[i] = static_cast<char>(source[i]);
    }

    text[source.Size()] = '\0';
    return RocksNanoSvgParse(text.Data());
}

Vec2 ParsedSize(const RocksNanoSvgImage& image) noexcept {
    Vec2 size;
    RocksNanoSvgSize(&image, &size.x, &size.y);
    return size;
}

} // namespace

struct VectorImageAtlas::State {
    struct Image {
        String path;
        VectorImageKey key{};
        Array<uint8> source;
        UniquePtr<RocksNanoSvgImage, ImageDeleter> parsed;
        // 생성 이미지(25.2절)면 묶여 있고 parsed는 비어 있다.
        VectorImageGenerator generator{};
        Vec2 generatedSize{};
    };

    // atlas 페이지(guillotine 칸) 또는 큰 그림 하나의 단독 텍스처다(UE 비atlas 텍스처 — 여백 없이
    // 정확한 크기, uv 0..1). 색 페이지는 Rgba8Srgb, 거리장 페이지는 R16Float다(43.8절 3).
    struct Page {
        UniquePtr<text::FontAtlasPage> atlas;
        Array<uint8> single;
        uint32 width = 0;
        uint32 height = 0;
        UiTextureId slot{};
        bool dirty = true;
        UiTextureFormat format = UiTextureFormat::Rgba8Srgb;
        // 전체를 한 번 올렸는지다. 텍스처는 화소 없이 만들므로 그 전에는 내용이 정해지지 않았다.
        bool uploaded = false;

        bool IsStandalone() const noexcept {
            return !atlas;
        }

        Span<const uint8> Pixels() const noexcept {
            return atlas ? atlas->Pixels() : single.View();
        }
    };

    // 넣은 자리다: 페이지 index와 그 안의 안쪽(여백 제외) 왼쪽 위 화소.
    struct Placement {
        usize page = 0;
        uint32 left = 0;
        uint32 top = 0;
    };

    explicit State(Allocator& memory) noexcept
        : allocator(memory), images(memory), lookup(memory), pages(memory), rasters(memory),
          fields(memory) {
    }

    // image를 width × height straight alpha sRGB RGBA(첫 행이 위)로 래스터해 pixels에 쓴다.
    Result<void> Rasterize(const Image& image, uint32 width, uint32 height,
                           Array<uint8>& pixels) noexcept;

    // 화소를 format 페이지에 넣는다. 페이지 한 변에 들지 않으면 정확한 크기의 단독 텍스처다. 새
    // 페이지는 렌더러 텍스처 id를 바로 받는다(화소는 Upload가 올린다).
    Result<Placement> Place(UiRenderer& renderer, Array<uint8>&& pixels, uint32 width,
                            uint32 height, UiTextureFormat format) noexcept;

    Result<usize> AddPage(UiRenderer& renderer, Page&& entry) noexcept;

    ~State() noexcept {
        if (rasterizer != nullptr) {
            RocksNanoSvgDeleteRasterizer(rasterizer);
        }
    }

    Allocator& allocator;
    Array<Image> images;
    HashMap<uint64, usize> lookup;
    Array<Page> pages;
    HashMap<RasterKey, ResolvedVectorImage, RasterKeyHash> rasters;
    HashMap<FieldKey, ResolvedDistanceField, FieldKeyHash> fields;
    RocksNanoSvgRasterizer* rasterizer = nullptr;
    uint64 revision = 0;
    uint64 rasterCount = 0;
};

VectorImageAtlas::VectorImageAtlas(Allocator& allocator, UiRenderer& renderer) noexcept
    : renderer_(renderer) {
    auto state = UniquePtr<State>::TryMake(allocator, allocator);
    if (state) {
        state_ = Move(state.Value());
    }
}

VectorImageAtlas::~VectorImageAtlas() noexcept {
    ReleasePages();
}

Result<VectorImageKey> VectorImageAtlas::Register(StringView path, Span<const uint8> svg) noexcept {
    if (!state_) {
        return Result<VectorImageKey>::Failure(ErrorCode::OutOfMemory);
    }

    if (path.IsEmpty()) {
        return Result<VectorImageKey>::Failure(ErrorCode::InvalidArgument);
    }

    if (svg.Size() > MaxVectorImageFileBytes) {
        return Result<VectorImageKey>::Failure(ErrorCode::Overflow);
    }

    State& state = *state_;
    const VectorImageKey key = VectorImageKey::FromPath(path);
    if (state.lookup.Contains(key.hash)) {
        return Result<VectorImageKey>::Failure(ErrorCode::AlreadyExists);
    }

    State::Image image{String(state.allocator), key, Array<uint8>(state.allocator), {}, {}, {}};
    if (auto copied = image.path.TryAppend(path); !copied) {
        return Result<VectorImageKey>::Failure(copied.Error());
    }

    if (!image.source.TryResize(svg.Size())) {
        return Result<VectorImageKey>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < svg.Size(); ++i) {
        image.source[i] = svg[i];
    }

    image.parsed =
        UniquePtr<RocksNanoSvgImage, ImageDeleter>(ParseCopy(state.allocator, svg), ImageDeleter{});
    const Vec2 parsedSize = image.parsed ? ParsedSize(*image.parsed) : Vec2{};
    if (!image.parsed || !(parsedSize.x > 0) || !(parsedSize.y > 0) || !parsedSize.IsFinite()) {
        return Result<VectorImageKey>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto inserted = state.lookup.Insert(key.hash, state.images.Size()); !inserted) {
        return Result<VectorImageKey>::Failure(inserted.Error());
    }

    if (auto added = state.images.TryPushBack(Move(image)); !added) {
        (void)state.lookup.Erase(key.hash);
        return Result<VectorImageKey>::Failure(added.Error());
    }

    return Result<VectorImageKey>::Success(key);
}

Result<VectorImageKey>
VectorImageAtlas::RegisterGenerated(StringView path, Vec2 logicalSize,
                                    VectorImageGenerator&& generator) noexcept {
    if (!state_) {
        return Result<VectorImageKey>::Failure(ErrorCode::OutOfMemory);
    }

    if (path.IsEmpty() || !logicalSize.IsFinite() || !(logicalSize.x > 0) || !(logicalSize.y > 0) ||
        !generator.IsBound()) {
        return Result<VectorImageKey>::Failure(ErrorCode::InvalidArgument);
    }

    State& state = *state_;
    const VectorImageKey key = VectorImageKey::FromPath(path);
    if (state.lookup.Contains(key.hash)) {
        return Result<VectorImageKey>::Failure(ErrorCode::AlreadyExists);
    }

    State::Image image{String(state.allocator), key, Array<uint8>(state.allocator), {}, {}, {}};
    if (auto copied = image.path.TryAppend(path); !copied) {
        return Result<VectorImageKey>::Failure(copied.Error());
    }

    image.generator = Move(generator);
    image.generatedSize = logicalSize;
    if (auto inserted = state.lookup.Insert(key.hash, state.images.Size()); !inserted) {
        return Result<VectorImageKey>::Failure(inserted.Error());
    }

    if (auto added = state.images.TryPushBack(Move(image)); !added) {
        (void)state.lookup.Erase(key.hash);
        return Result<VectorImageKey>::Failure(added.Error());
    }

    return Result<VectorImageKey>::Success(key);
}

namespace {

struct DirectoryWalk {
    platform::FileSystem* files = nullptr;
    Allocator* allocator = nullptr;
    // 지금 보는 디렉터리의 전체 경로와 키 경로 시작 위치다.
    char path[PathBufferBytes] = {};
    usize pathBytes = 0;
    usize rootBytes = 0;
    // 찾은 SVG 파일의 전체 경로다(열거 순서는 플랫폼마다 달라 등록 전에 정렬한다).
    Array<String>* found = nullptr;
    Result<void> status = Result<void>::Success();
};

Result<void> Walk(DirectoryWalk& walk) noexcept;

bool VisitEntry(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& walk = *static_cast<DirectoryWalk*>(context);
    const StringView name(entry.name, entry.nameBytes);
    const bool directory = entry.info.type == platform::FileType::Directory && !entry.info.isLink;
    const bool svg = entry.info.type == platform::FileType::File &&
                     name.EndsWith(SvgExtension, StringComparison::IgnoreAsciiCase);
    if (!directory && !svg) {
        return true;
    }

    const usize saved = walk.pathBytes;
    if (saved + 1 + name.ByteCount() + 1 > PathBufferBytes) {
        walk.status = Result<void>::Failure(ErrorCode::Overflow);
        return false;
    }

    walk.path[walk.pathBytes++] = '/';
    for (char byte : name) {
        walk.path[walk.pathBytes++] = byte;
    }

    walk.path[walk.pathBytes] = '\0';
    if (directory) {
        walk.status = Walk(walk);
    } else {
        String full(*walk.allocator);
        walk.status = full.TryAppend(StringView(walk.path, walk.pathBytes));
        if (walk.status) {
            walk.status = walk.found->TryPushBack(Move(full));
        }
    }

    walk.pathBytes = saved;
    walk.path[saved] = '\0';
    return static_cast<bool>(walk.status);
}

Result<void> Walk(DirectoryWalk& walk) noexcept {
    const auto listed =
        walk.files->EnumerateDirectory(walk.path, walk.pathBytes, &VisitEntry, &walk);
    if (!walk.status) {
        return Result<void>::Failure(walk.status.Error());
    }

    return listed ? Result<void>::Success() : Result<void>::Failure(FileErrorCode(listed));
}

} // namespace

Result<usize> VectorImageAtlas::RegisterDirectory(platform::FileSystem& files,
                                                  StringView root) noexcept {
    if (!state_) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    if (root.IsEmpty() || root.ByteCount() + 1 > PathBufferBytes) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    bool exists = false;
    if (auto checked = files.DirectoryExists(root.Data(), root.ByteCount(), exists); !checked) {
        return Result<usize>::Failure(FileErrorCode(checked));
    }

    if (!exists) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    Array<String> found(state_->allocator);
    DirectoryWalk walk;
    walk.files = &files;
    walk.allocator = &state_->allocator;
    walk.found = &found;
    for (char byte : root) {
        walk.path[walk.pathBytes++] = byte;
    }

    walk.path[walk.pathBytes] = '\0';
    walk.rootBytes = walk.pathBytes;
    if (auto walked = Walk(walk); !walked) {
        return Result<usize>::Failure(walked.Error());
    }

    // 경로 byte 순으로 등록한다(갤러리 목록·캡처가 플랫폼과 무관하게 같은 순서).
    algo::Sort(found.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    usize registered = 0;
    for (const String& path : found) {
        Array<uint8> bytes(state_->allocator);
        bool existed = false;
        auto read = ReadWholeFile(files, path.View(), MaxVectorImageFileBytes, bytes, existed);
        if (!read) {
            return Result<usize>::Failure(read.Error());
        }

        if (!existed) {
            return Result<usize>::Failure(ErrorCode::NotFound);
        }

        // 키 경로는 root 뒤 '/'부터 ".svg" 앞까지다.
        const usize keyStart = root.ByteCount() + 1;
        const StringView key = path.View().SliceBytes(keyStart, path.View().ByteCount() - keyStart -
                                                                    SvgExtension.ByteCount());
        auto added = Register(key, bytes.View());
        if (!added) {
            return Result<usize>::Failure(added.Error());
        }

        ++registered;
    }

    return Result<usize>::Success(registered);
}

usize VectorImageAtlas::ImageCount() const noexcept {
    return state_ ? state_->images.Size() : 0;
}

StringView VectorImageAtlas::ImagePath(usize index) const noexcept {
    return state_ && index < state_->images.Size() ? state_->images[index].path.View()
                                                   : StringView{};
}

VectorImageKey VectorImageAtlas::ImageKey(usize index) const noexcept {
    return state_ && index < state_->images.Size() ? state_->images[index].key : VectorImageKey{};
}

Vec2 VectorImageAtlas::ImageSize(usize index) const noexcept {
    if (!state_ || index >= state_->images.Size()) {
        return {};
    }

    const State::Image& image = state_->images[index];
    if (image.generator.IsBound()) {
        return image.generatedSize;
    }

    return image.parsed ? ParsedSize(*image.parsed) : Vec2{};
}

Result<void> VectorImageAtlas::State::Rasterize(const Image& image, uint32 width, uint32 height,
                                                Array<uint8>& pixels) noexcept {
    // 래스터화: 가로·세로 배율을 따로 둔다(UE nsvgRasterizeFull과 같은 늘림). 같으면 nanosvg 배율
    // 인자로, 다르면 다시 파싱한 사본의 점에 곱한다. 그라데이션이 있는 그림은 비균등 변환을 하지
    // 않고 작은 배율로 가운데에 둔다(그라데이션 변환까지 늘리지 않는다 — 17.6절).
    if (!image.generator.IsBound() && rasterizer == nullptr) {
        rasterizer = RocksNanoSvgCreateRasterizer();
        if (rasterizer == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!pixels.TryResize(static_cast<usize>(width) * height * RgbaBytes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& byte : pixels) {
        byte = 0;
    }

    const int stride = static_cast<int>(width * RgbaBytes);
    const Vec2 source = image.parsed ? ParsedSize(*image.parsed) : image.generatedSize;
    const float sx = static_cast<float>(width) / source.x;
    const float sy = static_cast<float>(height) / source.y;
    if (image.generator.IsBound()) {
        image.generator.Execute(width, height, pixels.View());
    } else if (sx == sy) {
        RocksNanoSvgRasterize(rasterizer, image.parsed.Get(), 0, 0, sx, pixels.Data(),
                              static_cast<int>(width), static_cast<int>(height), stride);
    } else if (RocksNanoSvgHasGradient(image.parsed.Get()) != 0) {
        const float scale = math::Min(sx, sy);
        const float tx = (static_cast<float>(width) - source.x * scale) * 0.5f;
        const float ty = (static_cast<float>(height) - source.y * scale) * 0.5f;
        RocksNanoSvgRasterize(rasterizer, image.parsed.Get(), tx, ty, scale, pixels.Data(),
                              static_cast<int>(width), static_cast<int>(height), stride);
    } else {
        UniquePtr<RocksNanoSvgImage, ImageDeleter> scaled(ParseCopy(allocator, image.source.View()),
                                                          ImageDeleter{});
        if (!scaled) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        RocksNanoSvgScale(scaled.Get(), sx, sy);
        RocksNanoSvgRasterize(rasterizer, scaled.Get(), 0, 0, 1.0f, pixels.Data(),
                              static_cast<int>(width), static_cast<int>(height), stride);
    }

    ++rasterCount;
    return Result<void>::Success();
}

Result<usize> VectorImageAtlas::State::AddPage(UiRenderer& renderer, Page&& entry) noexcept {
    // 텍스처 id는 지금 받고 화소는 Upload가 올린다(17.2절 프레임 순서). 거리장(R16Float)은 유리
    // 셰이더만 읽어 sampling 뜻이 없다(43.8절 1).
    UiTextureDesc desc;
    desc.width = entry.width;
    desc.height = entry.height;
    desc.format = entry.format;
    desc.usage = UiTextureUsage::Dynamic;
    desc.sampling = UiTextureSampling::Image;
    auto registered = renderer.CreateTexture(desc, {});
    if (!registered) {
        return Result<usize>::Failure(registered.Error());
    }

    entry.slot = registered.Value();
    if (auto pushed = pages.TryPushBack(Move(entry)); !pushed) {
        renderer.ReleaseTexture(registered.Value());
        return Result<usize>::Failure(pushed.Error());
    }

    VectorPages.Add(1);
    return Result<usize>::Success(pages.Size() - 1);
}

Result<VectorImageAtlas::State::Placement>
VectorImageAtlas::State::Place(UiRenderer& renderer, Array<uint8>&& pixels, uint32 width,
                               uint32 height, UiTextureFormat format) noexcept {
    const uint32 padded = 2 * text::FontAtlasPadding;
    if (width + padded > VectorAtlasPageSize || height + padded > VectorAtlasPageSize) {
        // 페이지에 들지 않는 그림은 정확한 크기의 단독 텍스처다(UE CreateNonAtlasedTexture).
        Page entry{{}, Move(pixels), width, height, {}, true, format};
        auto added = AddPage(renderer, Move(entry));
        if (!added) {
            return Result<Placement>::Failure(added.Error());
        }

        return Result<Placement>::Success({added.Value(), 0, 0});
    }

    text::AtlasRect slot;
    usize pageIndex = MaxSize;
    for (usize i = 0; i < pages.Size(); ++i) {
        if (pages[i].IsStandalone() || pages[i].format != format) {
            continue;
        }

        auto placed = pages[i].atlas->Add(width, height, pixels.View(), slot);
        if (!placed) {
            return Result<Placement>::Failure(placed.Error());
        }

        if (placed.Value()) {
            pageIndex = i;
            break;
        }
    }

    if (pageIndex == MaxSize) {
        // 색 페이지는 straight alpha RGBA(4 byte), 거리장 페이지는 half float(2 byte)다.
        auto page = text::FontAtlasPage::TryCreate(
            allocator, VectorAtlasPageSize, VectorAtlasPageSize, UiTextureBytesPerPixel(format));
        if (!page) {
            return Result<Placement>::Failure(page.Error());
        }

        auto placed = page.Value()->Add(width, height, pixels.View(), slot);
        if (!placed || !placed.Value()) {
            return Result<Placement>::Failure(placed ? ErrorCode::Overflow : placed.Error());
        }

        Page entry{Move(page.Value()),
                   Array<uint8>(allocator),
                   VectorAtlasPageSize,
                   VectorAtlasPageSize,
                   {},
                   true,
                   format};
        auto added = AddPage(renderer, Move(entry));
        if (!added) {
            return Result<Placement>::Failure(added.Error());
        }

        pageIndex = added.Value();
    }

    pages[pageIndex].dirty = true;
    return Result<Placement>::Success(
        {pageIndex, slot.x + text::FontAtlasPadding, slot.y + text::FontAtlasPadding});
}

Result<ResolvedVectorImage> VectorImageAtlas::Resolve(VectorImageKey key, uint32 width,
                                                      uint32 height) noexcept {
    if (!state_) {
        return Result<ResolvedVectorImage>::Failure(ErrorCode::OutOfMemory);
    }

    if (width == 0 || height == 0 || width > MaxVectorImagePixels ||
        height > MaxVectorImagePixels) {
        return Result<ResolvedVectorImage>::Failure(ErrorCode::InvalidArgument);
    }

    State& state = *state_;
    const usize* index = state.lookup.Find(key.hash);
    if (index == nullptr) {
        return Result<ResolvedVectorImage>::Failure(ErrorCode::NotFound);
    }

    const RasterKey rasterKey{key.hash, width, height};
    if (const ResolvedVectorImage* found = state.rasters.Find(rasterKey)) {
        return Result<ResolvedVectorImage>::Success(*found);
    }

    Array<uint8> pixels(state.allocator);
    if (auto rasterized = state.Rasterize(state.images[*index], width, height, pixels);
        !rasterized) {
        return Result<ResolvedVectorImage>::Failure(rasterized.Error());
    }

    auto placed = state.Place(renderer_, Move(pixels), width, height, UiTextureFormat::Rgba8Srgb);
    if (!placed) {
        return Result<ResolvedVectorImage>::Failure(placed.Error());
    }

    const State::Page& page = state.pages[placed.Value().page];
    const float pageWidth = static_cast<float>(page.width);
    const float pageHeight = static_cast<float>(page.height);
    const float left = static_cast<float>(placed.Value().left);
    const float top = static_cast<float>(placed.Value().top);
    ResolvedVectorImage resolved;
    resolved.resource = page.slot;
    resolved.uv = {{left / pageWidth, top / pageHeight},
                   {(left + static_cast<float>(width)) / pageWidth,
                    (top + static_cast<float>(height)) / pageHeight}};
    if (auto inserted = state.rasters.Insert(rasterKey, resolved); !inserted) {
        return Result<ResolvedVectorImage>::Failure(inserted.Error());
    }

    return Result<ResolvedVectorImage>::Success(resolved);
}

Result<ResolvedDistanceField> VectorImageAtlas::ResolveDistanceField(VectorImageKey key,
                                                                     uint32 width, uint32 height,
                                                                     uint32 spreadPixels) noexcept {
    if (!state_) {
        return Result<ResolvedDistanceField>::Failure(ErrorCode::OutOfMemory);
    }

    // 띠를 더한 변도 GL ES 3.0 보장 텍스처 크기 안이어야 한다(단독 텍스처가 될 수 있다).
    if (width == 0 || height == 0 || spreadPixels == 0 ||
        spreadPixels > MaxGlassFieldSpreadPixels ||
        width > MaxVectorImagePixels - 2 * spreadPixels ||
        height > MaxVectorImagePixels - 2 * spreadPixels) {
        return Result<ResolvedDistanceField>::Failure(ErrorCode::InvalidArgument);
    }

    State& state = *state_;
    const usize* index = state.lookup.Find(key.hash);
    if (index == nullptr) {
        return Result<ResolvedDistanceField>::Failure(ErrorCode::NotFound);
    }

    const FieldKey fieldKey{key.hash, width, height, spreadPixels};
    if (const ResolvedDistanceField* found = state.fields.Find(fieldKey)) {
        return Result<ResolvedDistanceField>::Success(*found);
    }

    // 덮임은 색 래스터와 같은 경로의 alpha다. 그림은 띠 안쪽 가운데에 두고 띠는 덮임 0이다.
    Array<uint8> rgba(state.allocator);
    if (auto rasterized = state.Rasterize(state.images[*index], width, height, rgba); !rasterized) {
        return Result<ResolvedDistanceField>::Failure(rasterized.Error());
    }

    const uint32 fieldWidth = width + 2 * spreadPixels;
    const uint32 fieldHeight = height + 2 * spreadPixels;
    const usize fieldCount = static_cast<usize>(fieldWidth) * fieldHeight;
    Array<float> coverage(state.allocator);
    Array<float> distances(state.allocator);
    if (!coverage.TryResize(fieldCount) || !distances.TryResize(fieldCount)) {
        return Result<ResolvedDistanceField>::Failure(ErrorCode::OutOfMemory);
    }

    for (float& value : coverage) {
        value = 0.0f;
    }

    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            const usize source = (static_cast<usize>(y) * width + x) * RgbaBytes + RgbaAlphaOffset;
            const usize target =
                static_cast<usize>(y + spreadPixels) * fieldWidth + (x + spreadPixels);
            coverage[target] = static_cast<float>(rgba[source]) / RgbaAlphaMax;
        }
    }

    if (auto built = raster::BuildSignedDistanceField(coverage.View(), fieldWidth, fieldHeight,
                                                      distances.View());
        !built) {
        return Result<ResolvedDistanceField>::Failure(built.Error());
    }

    // half float로 담는다. 경계가 없는 그림(모두 투명)의 DistanceFieldUnreached는 half 최댓값으로
    // 포화한다(어디나 바깥).
    Array<uint8> pixels(state.allocator);
    if (!pixels.TryResize(fieldCount * HalfFloatBytes)) {
        return Result<ResolvedDistanceField>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < fieldCount; ++i) {
        const uint16 bits = Float16::FromFloatClamped(distances[i]).bits;
        pixels[i * HalfFloatBytes] = static_cast<uint8>(bits & LowByteMask);
        pixels[i * HalfFloatBytes + 1] = static_cast<uint8>(bits >> BitsPerByte);
    }

    auto placed =
        state.Place(renderer_, Move(pixels), fieldWidth, fieldHeight, UiTextureFormat::R16Float);
    if (!placed) {
        return Result<ResolvedDistanceField>::Failure(placed.Error());
    }

    const State::Page& page = state.pages[placed.Value().page];
    const float pageWidth = static_cast<float>(page.width);
    const float pageHeight = static_cast<float>(page.height);
    const float left = static_cast<float>(placed.Value().left + spreadPixels);
    const float top = static_cast<float>(placed.Value().top + spreadPixels);
    ResolvedDistanceField resolved;
    resolved.resource = page.slot;
    resolved.uv = {{left / pageWidth, top / pageHeight},
                   {(left + static_cast<float>(width)) / pageWidth,
                    (top + static_cast<float>(height)) / pageHeight}};
    resolved.width = width;
    resolved.height = height;
    resolved.spreadPixels = spreadPixels;
    if (auto inserted = state.fields.Insert(fieldKey, resolved); !inserted) {
        return Result<ResolvedDistanceField>::Failure(inserted.Error());
    }

    return Result<ResolvedDistanceField>::Success(resolved);
}

uint64 VectorImageAtlas::Revision() const noexcept {
    return state_ ? state_->revision : 0;
}

Result<void> VectorImageAtlas::Upload() noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    for (State::Page& page : state_->pages) {
        if (!page.dirty) {
            continue;
        }

        text::AtlasRect region{0, 0, page.width, page.height};
        text::AtlasRect changed;
        if (page.atlas && page.atlas->TakeDirtyRegion(changed) && page.uploaded) {
            region = changed;
        }

        const AtlasPixels source{page.width, page.height, UiTextureBytesPerPixel(page.format),
                                 page.Pixels()};
        if (auto updated = UploadAtlasRegion(renderer_, page.slot, source, region); !updated) {
            // 다음 Upload가 다시 올린다(page.dirty도 그대로다).
            if (page.atlas) {
                page.atlas->RestoreDirtyRegion(region);
            }

            return updated;
        }

        page.dirty = false;
        page.uploaded = true;
    }

    return Result<void>::Success();
}

bool VectorImageAtlas::AdvanceFrame() noexcept {
    if (!state_) {
        return false;
    }

    // 색과 거리장(43.8절 3)은 따로 세고 한도는 같다. 어느 쪽이 넘어도 둘 다 비운다.
    usize colorPages = 0;
    usize colorStandalone = 0;
    usize fieldPages = 0;
    usize fieldStandalone = 0;
    for (const State::Page& page : state_->pages) {
        const bool field = page.format == UiTextureFormat::R16Float;
        usize& counter = page.IsStandalone() ? (field ? fieldStandalone : colorStandalone)
                                             : (field ? fieldPages : colorPages);
        ++counter;
    }

    if (colorPages <= MaxVectorAtlasPages && colorStandalone <= MaxVectorStandaloneImages &&
        fieldPages <= MaxVectorAtlasPages && fieldStandalone <= MaxVectorStandaloneImages) {
        return false;
    }

    ReleasePages();
    state_->rasters.Clear();
    state_->fields.Clear();
    ++state_->revision;
    return true;
}

usize VectorImageAtlas::PageCount() const noexcept {
    return state_ ? state_->pages.Size() : 0;
}

uint64 VectorImageAtlas::RasterCount() const noexcept {
    return state_ ? state_->rasterCount : 0;
}

Span<const uint8> VectorImageAtlas::PagePixels(usize index, uint32& width,
                                               uint32& height) const noexcept {
    width = 0;
    height = 0;
    if (!state_ || index >= state_->pages.Size()) {
        return {};
    }

    const State::Page& page = state_->pages[index];
    width = page.width;
    height = page.height;
    return page.Pixels();
}

void VectorImageAtlas::ReleasePages() noexcept {
    if (!state_) {
        return;
    }

    for (State::Page& page : state_->pages) {
        renderer_.ReleaseTexture(page.slot);
    }

    VectorPages.Add(-static_cast<int64>(state_->pages.Size()));
    state_->pages.Clear();
}

} // namespace rocks::ui
