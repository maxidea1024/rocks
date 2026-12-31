#include "ValleyFiles.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Platform/File.h>
#include <Platform/Memory.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr LogCategory LogValleyFiles{"Sandbox.Valley"};

constexpr uint64 MaxFileBytes = 256ull * 1024 * 1024;
constexpr uint32 FileVersion = 1;
constexpr char LandMagic[4] = {'R', 'K', 'V', 'L'};
constexpr char PlantsMagic[4] = {'R', 'K', 'V', 'P'};
// 지형이 받는 가장 큰 정점 수와 한 파일의 가장 많은 종류다.
constexpr uint32 MaxLandSize = 8193;
constexpr uint32 MaxKinds = 256;
constexpr double CentimetersPerMeter = 100.0;

// 심은 것 하나의 기록이다: 자리(m), 회전(xyzw), 크기.
struct PlaceRecord {
    float x;
    float y;
    float z;
    float rotationX;
    float rotationY;
    float rotationZ;
    float rotationW;
    float scale;
};

static_assert(sizeof(PlaceRecord) == 32);

Result<void> Fail(StringView path, const char* what, ErrorCode error) noexcept {
    Log::Error(LogValleyFiles, "{Path} cannot be used: {What} ({Error})", path, StringView(what),
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// byte 줄을 앞에서부터 읽는다. 모자라면 거짓이고 자리를 옮기지 않는다.
class ByteReader final {
public:
    explicit ByteReader(Span<const uint8> bytes) noexcept : bytes_(bytes) {
    }

    bool Read(void* out, uint64 count) noexcept {
        if (count > bytes_.Size() - at_) {
            return false;
        }

        if (count != 0) {
            platform::MemoryCopy(out, bytes_.Data() + at_, static_cast<usize>(count));
        }

        at_ += static_cast<usize>(count);
        return true;
    }

    template <class T>
    bool Read(T& out) noexcept {
        return Read(&out, sizeof(T));
    }

    bool IsAtEnd() const noexcept {
        return at_ == bytes_.Size();
    }

private:
    Span<const uint8> bytes_;
    usize at_ = 0;
};

Result<void> ReadFile(StringView path, Array<uint8>& bytes) noexcept {
    bool existed = false;
    if (auto read =
            ReadWholeFile(platform::PhysicalFileSystem(), path, MaxFileBytes, bytes, existed);
        !read) {
        return Fail(path, "the file could not be read", read.Error());
    }

    return existed ? Result<void>::Success()
                   : Fail(path, "run Sources/Valley/valley_plants.py first", ErrorCode::NotFound);
}

bool HasHeader(ByteReader& reader, const char (&magic)[4]) noexcept {
    char found[4] = {};
    uint32 version = 0;
    return reader.Read(found) && StringView(found, 4) == StringView(magic, 4) &&
           reader.Read(version) && version == FileVersion;
}

} // namespace

StringView ValleyPlants::Name() const noexcept {
    return StringView(name);
}

Result<void> ReadValleyLand(Allocator& allocator, StringView path, ValleyLand& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, bytes); !read) {
        return read;
    }

    ByteReader reader(bytes.View());
    uint32 size = 0;
    if (!HasHeader(reader, LandMagic) || !reader.Read(size) || size < 2 || size > MaxLandSize ||
        !reader.Read(out.cell) || !(out.cell > 0.0f)) {
        return Fail(path, "it is not a valley land file", ErrorCode::CorruptData);
    }

    const usize count = static_cast<usize>(size) * size;
    if (auto sized = out.heights.TryResize(count); !sized) {
        return sized;
    }

    bool complete = reader.Read(out.heights.Data(), count * sizeof(uint16));
    for (Array<uint8>& layer : out.weights) {
        if (auto sized = layer.TryResize(count); !sized) {
            return sized;
        }

        complete = complete && reader.Read(layer.Data(), count);
    }

    if (!complete || !reader.IsAtEnd()) {
        return Fail(path, "its size does not match its header", ErrorCode::CorruptData);
    }

    out.size = static_cast<int32>(size);
    return Result<void>::Success();
}

Result<void> ReadValleyPlants(Allocator& allocator, StringView path, double extent,
                              Array<ValleyPlants>& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, bytes); !read) {
        return read;
    }

    ByteReader reader(bytes.View());
    uint32 kinds = 0;
    if (!HasHeader(reader, PlantsMagic) || !reader.Read(kinds) || kinds > MaxKinds) {
        return Fail(path, "it is not a valley plants file", ErrorCode::CorruptData);
    }

    uint32 counts[MaxKinds] = {};
    for (uint32 kind = 0; kind < kinds; ++kind) {
        ValleyPlants plants(allocator);
        if (!reader.Read(plants.name, ValleyPlants::NameBytes) || !reader.Read(counts[kind])) {
            return Fail(path, "its list of kinds is cut short", ErrorCode::CorruptData);
        }

        if (auto added = out.TryPushBack(Move(plants)); !added) {
            return added;
        }
    }

    for (uint32 kind = 0; kind < kinds; ++kind) {
        Array<Transform>& places = out[kind].places;
        if (auto reserved = places.TryReserve(counts[kind]); !reserved) {
            return reserved;
        }

        for (uint32 index = 0; index < counts[kind]; ++index) {
            PlaceRecord record;
            if (!reader.Read(record)) {
                return Fail(path, "it ends in the middle of the plants", ErrorCode::CorruptData);
            }

            // 저장한 회전은 float라 길이를 다시 1로 맞춘다.
            const auto rotation =
                Quatd(record.rotationX, record.rotationY, record.rotationZ, record.rotationW)
                    .TryNormalize();
            if (!rotation || !(record.scale > 0.0f)) {
                return Fail(path, "a plant has a broken transform", ErrorCode::CorruptData);
            }

            const double scale = record.scale;
            const Vec3d at(record.x - extent * 0.5, record.y - extent * 0.5, record.z);
            if (auto added = places.TryPushBack(Transform(
                    rotation.Value(), at * CentimetersPerMeter, Vec3d(scale, scale, scale)));
                !added) {
                return added;
            }
        }
    }

    return reader.IsAtEnd()
               ? Result<void>::Success()
               : Fail(path, "it is longer than its list of kinds says", ErrorCode::CorruptData);
}

} // namespace sandbox
