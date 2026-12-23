// 복사본의 클립보드 글자(Docs/Design/Terrain 8.9.7절).
//
// 압축하기 전의 자료(little-endian, 빈틈없이):
//   Guid id, int32 samples.x, int32 samples.y, double size.x, double size.y, double size.z,
//   uint32 비율이 있는지, uint32 layer 수,
//   float 높이[n], (있으면) float 비율[n],
//   layer마다: Guid layerInfo, uint32 칠이 있는지, (있으면) uint8 weight[n]
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Compression/Compression.h>
#include <Core/Encoding/Base64.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <TerrainTools/Region/TerrainRegionText.h>

namespace rocks {

namespace {

constexpr StringView RegionTextStart = "RocksTerrainRegion ";
// 자료의 배치가 바뀌면 올린다.
constexpr StringView RegionTextVersion = "1 ";
constexpr usize RegionTextIdLength = 36;
// Base64로 한 번에 옮기는 양이다(3의 배수).
constexpr usize RegionTextChunk = 3072;

class RegionTextWriter {
public:
    template <typename Value>
    void Add(const Value& value) noexcept {
        Add(&value, sizeof(Value));
    }

    template <typename Value>
    void AddAll(const Array<Value>& values) noexcept {
        Add(values.Data(), values.Size() * sizeof(Value));
    }

    // 하나라도 실패했으면 그 오류다.
    const Result<void>& Outcome() const noexcept {
        return outcome_;
    }

    Span<const uint8> Bytes() const noexcept {
        return bytes_.View();
    }

private:
    void Add(const void* data, usize size) noexcept {
        if (outcome_ && size > 0) {
            outcome_ = bytes_.TryAppend(Span<const uint8>(static_cast<const uint8*>(data), size));
        }
    }

    Array<uint8> bytes_{TerrainAllocator()};
    Result<void> outcome_ = Result<void>::Success();
};

class RegionTextReader {
public:
    explicit RegionTextReader(Span<const uint8> bytes) noexcept : bytes_(bytes) {
    }

    template <typename Value>
    bool Take(Value& out) noexcept {
        return Take(&out, sizeof(Value));
    }

    // 남은 자료보다 많이 할당하지 않도록 길이부터 본다.
    template <typename Value>
    Result<void> TakeAll(usize count, Array<Value>& out) noexcept {
        if (count > (bytes_.Size() - place_) / sizeof(Value)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto resized = out.TryResize(count); !resized) {
            return resized;
        }

        (void)Take(out.Data(), count * sizeof(Value));
        return Result<void>::Success();
    }

    bool IsAtEnd() const noexcept {
        return place_ == bytes_.Size();
    }

private:
    bool Take(void* out, usize size) noexcept {
        if (size > bytes_.Size() - place_) {
            return false;
        }

        platform::MemoryCopy(out, bytes_.Data() + place_, size);
        place_ += size;
        return true;
    }

    Span<const uint8> bytes_;
    usize place_ = 0;
};

Result<void> RegionTextDecode(RegionTextReader& reader, TerrainRegionClip& clip) noexcept {
    uint32 hasRatios = 0;
    uint32 layerCount = 0;
    if (!reader.Take(clip.id) || !reader.Take(clip.samples.x) || !reader.Take(clip.samples.y) ||
        !reader.Take(clip.size.x) || !reader.Take(clip.size.y) || !reader.Take(clip.size.z) ||
        !reader.Take(hasRatios) || !reader.Take(layerCount) || clip.samples.x < 1 ||
        clip.samples.y < 1 || clip.samples.x > TerrainRegionClip::MaxSide ||
        clip.samples.y > TerrainRegionClip::MaxSide || layerCount > TerrainRegionClip::MaxLayers) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const usize count = static_cast<usize>(clip.samples.x) * static_cast<usize>(clip.samples.y);
    if (auto taken = reader.TakeAll(count, clip.heights); !taken) {
        return taken;
    }

    if (hasRatios != 0) {
        if (auto taken = reader.TakeAll(count, clip.ratios); !taken) {
            return taken;
        }
    }

    for (uint32 index = 0; index < layerCount; ++index) {
        TerrainRegionClipLayer layer;
        uint32 isPainted = 0;
        if (!reader.Take(layer.layerInfo.value) || !reader.Take(isPainted)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (isPainted != 0) {
            if (auto taken = reader.TakeAll(count, layer.weights); !taken) {
                return taken;
            }
        }

        if (auto added = clip.layers.TryPushBack(Move(layer)); !added) {
            return added;
        }
    }

    return reader.IsAtEnd() && clip.IsValid() ? Result<void>::Success()
                                              : Result<void>::Failure(ErrorCode::CorruptData);
}

// 할당 실패가 아닌 오류는 모두 손상이다.
ErrorCode RegionTextError(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory ? error : ErrorCode::CorruptData;
}

} // namespace

Result<String> TerrainRegionText::Write(const TerrainRegionClip& clip) noexcept {
    using WriteResult = Result<String>;
    if (!clip.IsValid()) {
        return WriteResult::Failure(ErrorCode::InvalidArgument);
    }

    usize painted = 0;
    for (const TerrainRegionClipLayer& layer : clip.layers) {
        painted += layer.weights.Size();
    }

    // 상한은 배열의 크기로 본다. 앞머리는 작다.
    if (clip.heights.Size() * sizeof(float) + clip.ratios.Size() * sizeof(float) + painted >
        MaxBytes) {
        return WriteResult::Failure(ErrorCode::CapacityExceeded);
    }

    Array<uint8> packed(TerrainAllocator());
    {
        RegionTextWriter writer;
        writer.Add(clip.id);
        writer.Add(clip.samples.x);
        writer.Add(clip.samples.y);
        writer.Add(clip.size.x);
        writer.Add(clip.size.y);
        writer.Add(clip.size.z);
        writer.Add(static_cast<uint32>(clip.ratios.IsEmpty() ? 0 : 1));
        writer.Add(static_cast<uint32>(clip.layers.Size()));
        writer.AddAll(clip.heights);
        writer.AddAll(clip.ratios);
        for (const TerrainRegionClipLayer& layer : clip.layers) {
            writer.Add(layer.layerInfo.value);
            writer.Add(static_cast<uint32>(layer.weights.IsEmpty() ? 0 : 1));
            writer.AddAll(layer.weights);
        }

        if (!writer.Outcome()) {
            return WriteResult::Failure(writer.Outcome().Error());
        }

        auto settings = CompressionSettings::TryDefault(CompressionFormat::Zstd);
        if (!settings) {
            return WriteResult::Failure(settings.Error());
        }

        if (auto compressed = TryCompressAppend(settings.Value(), writer.Bytes(), packed);
            !compressed) {
            return WriteResult::Failure(compressed.Error());
        }
    }

    auto encoded = Base64EncodedSize(packed.Size());
    if (!encoded) {
        return WriteResult::Failure(encoded.Error());
    }

    StringBuilder<> header(TerrainAllocator());
    String text(TerrainAllocator());
    if (auto made = header.TryAppendFormat("{}{}{}\n", RegionTextStart, RegionTextVersion, clip.id);
        !made) {
        return WriteResult::Failure(made.Error());
    }

    if (auto reserved = text.TryReserve(header.View().ByteCount() + encoded.Value()); !reserved) {
        return WriteResult::Failure(reserved.Error());
    }

    if (auto added = text.TryAppend(header.View()); !added) {
        return WriteResult::Failure(added.Error());
    }

    char line[RegionTextChunk / 3 * 4];
    const Span<const uint8> bytes = packed.View();
    for (usize place = 0; place < bytes.Size(); place += RegionTextChunk) {
        const usize size = math::Min(RegionTextChunk, bytes.Size() - place);
        auto written =
            TryBase64Encode(Span<const uint8>(bytes.Data() + place, size), Span<char>(line));
        if (!written) {
            return WriteResult::Failure(written.Error());
        }

        if (auto added = text.TryAppend(StringView(line, written.Value())); !added) {
            return WriteResult::Failure(added.Error());
        }
    }

    return WriteResult::Success(Move(text));
}

Optional<Guid> TerrainRegionText::FindId(StringView text) noexcept {
    const usize start = RegionTextStart.ByteCount();
    if (text.ByteCount() < start || StringView(text.Data(), start) != RegionTextStart) {
        return NullOpt;
    }

    // 판의 자릿수가 늘어도 id를 찾는다. 모르는 판은 Read가 알린다.
    usize place = start;
    while (place < text.ByteCount() && text.Data()[place] >= '0' && text.Data()[place] <= '9') {
        ++place;
    }

    if (place == start || place >= text.ByteCount() || text.Data()[place] != ' ' ||
        text.ByteCount() - place - 1 < RegionTextIdLength) {
        return NullOpt;
    }

    auto id = TryParseGuid(StringView(text.Data() + place + 1, RegionTextIdLength));
    return id ? Optional<Guid>(id.Value()) : Optional<Guid>();
}

Result<SharedPtr<const TerrainRegionClip>> TerrainRegionText::Read(StringView text) noexcept {
    using ReadResult = Result<SharedPtr<const TerrainRegionClip>>;
    const Optional<Guid> id = FindId(text);
    usize body = RegionTextStart.ByteCount() + RegionTextVersion.ByteCount() + RegionTextIdLength;
    // Windows 클립보드는 줄바꿈을 CRLF로 바꾼다.
    if (body < text.ByteCount() && text.Data()[body] == '\r') {
        ++body;
    }

    if (!id || text.ByteCount() <= body || text.Data()[body] != '\n' ||
        StringView(text.Data() + RegionTextStart.ByteCount(), RegionTextVersion.ByteCount()) !=
            RegionTextVersion) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    const StringView encoded(text.Data() + body + 1, text.ByteCount() - body - 1);
    Array<uint8> plain(TerrainAllocator());
    {
        Array<uint8> packed(TerrainAllocator());
        if (auto resized = packed.TryResize(encoded.ByteCount() / 4 * 3); !resized) {
            return ReadResult::Failure(resized.Error());
        }

        auto decoded = TryBase64Decode(encoded, Span<uint8>(packed.Data(), packed.Size()));
        if (!decoded) {
            return ReadResult::Failure(ErrorCode::CorruptData);
        }

        // 앞머리와 layer 목록의 몫을 넉넉히 더한다.
        constexpr usize HeaderBytes = usize{1} << 20;
        if (auto opened = TryDecompressAppend(CompressionFormat::Zstd,
                                              Span<const uint8>(packed.Data(), decoded.Value()),
                                              MaxBytes + HeaderBytes, plain);
            !opened) {
            return ReadResult::Failure(RegionTextError(opened.Error()));
        }
    }

    auto made = SharedPtr<TerrainRegionClip>::TryMake(TerrainAllocator());
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    RegionTextReader reader(plain.View());
    if (auto read = RegionTextDecode(reader, *made.Value()); !read) {
        return ReadResult::Failure(RegionTextError(read.Error()));
    }

    return made.Value()->id == *id
               ? ReadResult::Success(SharedPtr<const TerrainRegionClip>(Move(made.Value())))
               : ReadResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
