#include "ValleyFiles.h"

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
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
// valley.roads만 점에 옆 비탈의 폭이 더 있다.
constexpr uint32 RoadsVersion = 2;
// valley.strips는 메시의 종류가 더 있다.
constexpr uint32 StripsVersion = 2;
constexpr uint32 PlantsVersion = 2;
constexpr char LandMagic[4] = {'R', 'K', 'V', 'L'};
constexpr char GroundMagic[4] = {'R', 'K', 'V', 'G'};
constexpr char RoadsMagic[4] = {'R', 'K', 'V', 'R'};
constexpr char PlantsMagic[4] = {'R', 'K', 'V', 'P'};
constexpr char StripsMagic[4] = {'R', 'K', 'V', 'S'};
constexpr char DecalsMagic[4] = {'R', 'K', 'V', 'D'};
// 지형이 받는 가장 큰 정점 수와 한 파일의 가장 많은 종류다.
constexpr uint32 MaxLandSize = 8193;
constexpr uint32 MaxKinds = 256;
// 한 종류의 가장 많은 데칼이다.
constexpr uint32 MaxDecals = 65536;
// 한 파일의 가장 많은 길과 조절점, 구간이다.
constexpr uint32 MaxRoads = 64;
constexpr uint32 MaxRoadParts = 65536;
constexpr usize RoadNameBytes = 16;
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

// 데칼 하나의 기록이다: 자리(m), 회전(xyzw), 반 크기(m), 색과 진하기.
struct DecalRecord {
    float x;
    float y;
    float z;
    float rotation[4];
    float depth;
    float width;
    float length;
    float tint[3];
    float strength;
};

static_assert(sizeof(DecalRecord) == 56);

// 길의 조절점 하나의 기록이다: 자리(m)와 방향(도).
struct RoadPointRecord {
    float x;
    float y;
    float z;
    float yaw;
    float pitch;
    float left;
    float right;
};

static_assert(sizeof(RoadPointRecord) == 28);

// 길의 구간 하나의 기록이다: 두 조절점, 종류(ValleyRoadKind), 길의 번호.
struct RoadSegmentRecord {
    uint32 start;
    uint32 end;
    uint32 kind;
    uint32 road;
};

static_assert(sizeof(RoadSegmentRecord) == 16);

// 길에 놓인 메시 하나의 기록이다: 자리(cm), 회전(xyzw), 배율, 곡선의 두 끝, 메시의 종류.
struct StripEndRecord {
    double position[3];
    double tangent[3];
    double scale[2];
    double offset[2];
    double roll;
};

struct StripRecord {
    double translation[3];
    double rotation[4];
    double scale[3];
    StripEndRecord start;
    StripEndRecord end;
    uint64 mesh;
};

static_assert(sizeof(StripRecord) == 33 * sizeof(double));

StripEndRecord StripEnd(const Vec3d& position, const Vec3d& tangent, const Vec2d& scale,
                        const Vec2d& offset, double roll) noexcept {
    return StripEndRecord{{position.x, position.y, position.z},
                          {tangent.x, tangent.y, tangent.z},
                          {scale.x, scale.y},
                          {offset.x, offset.y},
                          roll};
}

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

Result<void> ReadFile(StringView path, const char* script, Array<uint8>& bytes) noexcept {
    bool existed = false;
    if (auto read =
            ReadWholeFile(platform::PhysicalFileSystem(), path, MaxFileBytes, bytes, existed);
        !read) {
        return Fail(path, "the file could not be read", read.Error());
    }

    return existed ? Result<void>::Success() : Fail(path, script, ErrorCode::NotFound);
}

constexpr const char* RunRoads = "run Sources/Valley/valley_roads.py first";
constexpr const char* RunSave =
    "save the level first (--showcase sky-carrier-valley --save-level), which writes it";
constexpr const char* RunPlants = "run Sources/Valley/valley_plants.py first";
constexpr const char* RunDecals = "run Sources/Valley/valley_decals.py first";

template <class T>
Result<void> Append(Array<uint8>& bytes, const T* values, usize count) noexcept {
    return bytes.TryAppend(
        Span<const uint8>(reinterpret_cast<const uint8*>(values), count * sizeof(T)));
}

bool HasHeader(ByteReader& reader, const char (&magic)[4], uint32 expected = FileVersion) noexcept {
    char found[4] = {};
    uint32 version = 0;
    return reader.Read(found) && StringView(found, 4) == StringView(magic, 4) &&
           reader.Read(version) && version == expected;
}

// 땅의 머리와 높이, 앞의 painted 층을 읽는다. 나머지 층은 비운다.
Result<void> ReadLand(StringView path, Span<const uint8> bytes, const char (&magic)[4],
                      usize painted, ValleyLand& out) noexcept {
    ByteReader reader(bytes);
    uint32 size = 0;
    if (!HasHeader(reader, magic) || !reader.Read(size) || size < 2 || size > MaxLandSize ||
        !reader.Read(out.cell) || !(out.cell > 0.0f)) {
        return Fail(path, "it is not a valley land file of this kind", ErrorCode::CorruptData);
    }

    const usize count = static_cast<usize>(size) * size;
    if (auto sized = out.heights.TryResize(count); !sized) {
        return sized;
    }

    bool complete = reader.Read(out.heights.Data(), count * sizeof(uint16));
    for (usize index = 0; index < ValleyLayerCount; ++index) {
        Array<uint8>& layer = out.weights[index];
        if (auto sized = layer.TryResize(index < painted ? count : 0); !sized) {
            return sized;
        }

        complete = complete && reader.Read(layer.Data(), layer.Size());
    }

    if (!complete || !reader.IsAtEnd()) {
        return Fail(path, "its size does not match its header", ErrorCode::CorruptData);
    }

    out.size = static_cast<int32>(size);
    return Result<void>::Success();
}

} // namespace

StringView ValleyPlants::Name() const noexcept {
    return StringView(name);
}

StringView ValleyDecals::Name() const noexcept {
    return StringView(name);
}

Result<void> ReadValleyLand(Allocator& allocator, StringView path, ValleyLand& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, RunRoads, bytes); !read) {
        return read;
    }

    return ReadLand(path, bytes.View(), LandMagic, ValleyPaintedCount, out);
}

Result<void> ReadValleyGround(Allocator& allocator, StringView path, ValleyLand& out,
                              ContentHash& hash) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, RunSave, bytes); !read) {
        return read;
    }

    hash = ContentHasher::Hash(bytes.View());
    return ReadLand(path, bytes.View(), GroundMagic, ValleyLayerCount, out);
}

Result<void> ReadValleyRoads(Allocator& allocator, StringView path, double extent,
                             ValleyRoads& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, RunRoads, bytes); !read) {
        return read;
    }

    ByteReader reader(bytes.View());
    uint32 roads = 0;
    uint32 points = 0;
    uint32 segments = 0;
    if (!HasHeader(reader, RoadsMagic, RoadsVersion) || !reader.Read(roads) || roads > MaxRoads ||
        !reader.Read(points) || points > MaxRoadParts || !reader.Read(segments) ||
        segments > MaxRoadParts) {
        return Fail(path, "it is not a valley roads file", ErrorCode::CorruptData);
    }

    // 이름은 사람이 볼 때만 쓴다.
    char names[MaxRoads * RoadNameBytes];
    if (!reader.Read(names, roads * RoadNameBytes)) {
        return Fail(path, "its list of roads is cut short", ErrorCode::CorruptData);
    }

    if (auto reserved = out.points.TryReserve(points); !reserved) {
        return reserved;
    }

    if (auto reserved = out.segments.TryReserve(segments); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < points; ++index) {
        RoadPointRecord record;
        if (!reader.Read(record)) {
            return Fail(path, "it ends in the middle of the points", ErrorCode::CorruptData);
        }

        ValleyRoadPoint point;
        point.location =
            Vec3d(record.x - extent * 0.5, record.y - extent * 0.5, record.z) * CentimetersPerMeter;
        point.rotation = Rotator<double>(record.pitch, record.yaw, 0.0);
        if (!point.location.IsFinite() || !point.rotation.IsFinite()) {
            return Fail(path, "a point has a broken place", ErrorCode::CorruptData);
        }

        for (const float side : {record.left, record.right}) {
            if (!(side > 0.0f && side * CentimetersPerMeter <= ValleyRoadPoint::WidestSide)) {
                return Fail(path, "a point has a broken slope beside it", ErrorCode::CorruptData);
            }
        }

        point.leftSide = static_cast<float>(record.left * CentimetersPerMeter);
        point.rightSide = static_cast<float>(record.right * CentimetersPerMeter);

        if (auto added = out.points.TryPushBack(point); !added) {
            return added;
        }
    }

    for (uint32 index = 0; index < segments; ++index) {
        RoadSegmentRecord record;
        if (!reader.Read(record)) {
            return Fail(path, "it ends in the middle of the segments", ErrorCode::CorruptData);
        }

        if (record.start >= points || record.end >= points || record.road >= roads ||
            record.kind > static_cast<uint32>(ValleyRoadKind::Fence)) {
            return Fail(path, "a segment joins what is not there", ErrorCode::CorruptData);
        }

        const ValleyRoadSegment segment{record.start, record.end,
                                        static_cast<ValleyRoadKind>(record.kind)};
        if (auto added = out.segments.TryPushBack(segment); !added) {
            return added;
        }
    }

    return reader.IsAtEnd()
               ? Result<void>::Success()
               : Fail(path, "it is longer than its header says", ErrorCode::CorruptData);
}

Result<void> WriteValleyGround(Allocator& allocator, StringView directory, StringView fileName,
                               const ValleyLand& land, ContentHash& hash) noexcept {
    const uint32 size = static_cast<uint32>(land.size);
    Array<uint8> bytes(allocator);
    bool isComplete = Append(bytes, GroundMagic, 4).IsOk() &&
                      Append(bytes, &FileVersion, 1).IsOk() && Append(bytes, &size, 1).IsOk() &&
                      Append(bytes, &land.cell, 1).IsOk() &&
                      Append(bytes, land.heights.Data(), land.heights.Size()).IsOk();
    for (const Array<uint8>& layer : land.weights) {
        isComplete = isComplete && Append(bytes, layer.Data(), layer.Size()).IsOk();
    }

    if (!isComplete) {
        return Fail(fileName, "there is no memory to write it", ErrorCode::OutOfMemory);
    }

    auto saved = WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory, fileName,
                                     bytes.View());
    if (!saved) {
        return Fail(fileName, "it could not be written", saved.Error());
    }

    hash = ContentHasher::Hash(bytes.View());
    return Result<void>::Success();
}

Result<void> WriteValleyStrips(Allocator& allocator, StringView directory, StringView fileName,
                               const ContentHash& ground,
                               const Array<ValleyRoadStrip>& strips) noexcept {
    const uint32 count = static_cast<uint32>(strips.Size());
    Array<uint8> bytes(allocator);
    bool isComplete =
        Append(bytes, StripsMagic, 4).IsOk() && Append(bytes, &StripsVersion, 1).IsOk() &&
        Append(bytes, ground.bytes, sizeof(ground.bytes)).IsOk() && Append(bytes, &count, 1).IsOk();
    for (const ValleyRoadStrip& strip : strips) {
        const Transform& place = strip.place;
        const SplineMeshParams& curve = strip.curve;
        const StripRecord record{
            {place.translation.x, place.translation.y, place.translation.z},
            {place.rotation.x, place.rotation.y, place.rotation.z, place.rotation.w},
            {place.scale.x, place.scale.y, place.scale.z},
            StripEnd(curve.startPos, curve.startTangent, curve.startScale, curve.startOffset,
                     curve.startRoll),
            StripEnd(curve.endPos, curve.endTangent, curve.endScale, curve.endOffset,
                     curve.endRoll),
            static_cast<uint64>(strip.mesh)};
        isComplete = isComplete && Append(bytes, &record, 1).IsOk();
    }

    if (!isComplete) {
        return Fail(fileName, "there is no memory to write it", ErrorCode::OutOfMemory);
    }

    auto saved = WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory, fileName,
                                     bytes.View());
    return saved ? Result<void>::Success()
                 : Fail(fileName, "it could not be written", saved.Error());
}

Result<void> ReadValleyStrips(Allocator& allocator, StringView path, const ContentHash& ground,
                              Array<ValleyRoadStrip>& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, RunSave, bytes); !read) {
        return read;
    }

    ByteReader reader(bytes.View());
    ContentHash laidOn;
    uint32 count = 0;
    if (!HasHeader(reader, StripsMagic, StripsVersion) || !reader.Read(laidOn.bytes) ||
        !reader.Read(count) || count > MaxRoadParts) {
        return Fail(path, "it is not a file of the strips of the roads", ErrorCode::CorruptData);
    }

    if (!(laidOn == ground)) {
        return Fail(path, "the ground has changed since; save the level again",
                    ErrorCode::NotReady);
    }

    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        StripRecord record;
        if (!reader.Read(record)) {
            return Fail(path, "it ends in the middle of the strips", ErrorCode::CorruptData);
        }

        if (record.mesh >= ValleyStripMeshCount) {
            return Fail(path, "a strip has a mesh of no known kind", ErrorCode::CorruptData);
        }

        const auto point = [](const double (&at)[3]) noexcept {
            return Vec3d(at[0], at[1], at[2]);
        };
        const auto section = [](const double (&at)[2]) noexcept { return Vec2d(at[0], at[1]); };
        const double (&turn)[4] = record.rotation;
        const auto rotation = Quatd(turn[0], turn[1], turn[2], turn[3]).TryNormalize();
        if (!rotation) {
            return Fail(path, "a strip has a broken transform", ErrorCode::CorruptData);
        }

        ValleyRoadStrip strip;
        strip.mesh = static_cast<ValleyStripMesh>(record.mesh);
        strip.place = Transform(rotation.Value(), point(record.translation), point(record.scale));
        strip.curve.startPos = point(record.start.position);
        strip.curve.startTangent = point(record.start.tangent);
        strip.curve.startScale = section(record.start.scale);
        strip.curve.startOffset = section(record.start.offset);
        strip.curve.startRoll = record.start.roll;
        strip.curve.endPos = point(record.end.position);
        strip.curve.endTangent = point(record.end.tangent);
        strip.curve.endScale = section(record.end.scale);
        strip.curve.endOffset = section(record.end.offset);
        strip.curve.endRoll = record.end.roll;
        if (auto added = out.TryPushBack(strip); !added) {
            return added;
        }
    }

    return reader.IsAtEnd()
               ? Result<void>::Success()
               : Fail(path, "it is longer than its header says", ErrorCode::CorruptData);
}

Result<void> ReadValleyPlants(Allocator& allocator, StringView path, double extent,
                              const ContentHash& ground, Array<ValleyPlants>& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, RunPlants, bytes); !read) {
        return read;
    }

    ByteReader reader(bytes.View());
    ContentHash plantedOn;
    uint32 kinds = 0;
    if (!HasHeader(reader, PlantsMagic, PlantsVersion) || !reader.Read(plantedOn.bytes) ||
        !reader.Read(kinds) || kinds > MaxKinds) {
        return Fail(path, "it is no valley plants file of this version; run valley_plants.py again",
                    ErrorCode::CorruptData);
    }

    if (!(plantedOn == ground)) {
        return Fail(path, "the ground has changed since; run Sources/Valley/valley_plants.py again",
                    ErrorCode::NotReady);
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

Result<void> ReadValleyDecals(Allocator& allocator, StringView path, double extent,
                              const ContentHash& ground, Array<ValleyDecals>& out) noexcept {
    Array<uint8> bytes(allocator);
    if (auto read = ReadFile(path, RunDecals, bytes); !read) {
        return read;
    }

    ByteReader reader(bytes.View());
    ContentHash laidOn;
    uint32 kinds = 0;
    if (!HasHeader(reader, DecalsMagic) || !reader.Read(laidOn.bytes) || !reader.Read(kinds) ||
        kinds > MaxKinds) {
        return Fail(path, "it is no valley decals file of this version", ErrorCode::CorruptData);
    }

    if (!(laidOn == ground)) {
        return Fail(path, "the ground has changed since; run Sources/Valley/valley_decals.py again",
                    ErrorCode::NotReady);
    }

    uint32 counts[MaxKinds] = {};
    for (uint32 kind = 0; kind < kinds; ++kind) {
        ValleyDecals decals(allocator);
        if (!reader.Read(decals.name, ValleyPlants::NameBytes) || !reader.Read(counts[kind]) ||
            counts[kind] > MaxDecals) {
            return Fail(path, "its list of kinds is broken", ErrorCode::CorruptData);
        }

        if (auto added = out.TryPushBack(Move(decals)); !added) {
            return added;
        }
    }

    for (uint32 kind = 0; kind < kinds; ++kind) {
        Array<ValleyDecal>& places = out[kind].places;
        if (auto reserved = places.TryReserve(counts[kind]); !reserved) {
            return reserved;
        }

        for (uint32 index = 0; index < counts[kind]; ++index) {
            DecalRecord record;
            if (!reader.Read(record)) {
                return Fail(path, "it ends in the middle of the decals", ErrorCode::CorruptData);
            }

            // 저장한 회전은 float라 길이를 다시 1로 맞춘다.
            const float (&turn)[4] = record.rotation;
            const auto rotation = Quatd(turn[0], turn[1], turn[2], turn[3]).TryNormalize();
            if (!rotation || !(record.depth > 0.0f) || !(record.width > 0.0f) ||
                !(record.length > 0.0f)) {
                return Fail(path, "a decal has a broken transform", ErrorCode::CorruptData);
            }

            ValleyDecal decal;
            decal.place =
                Transform(rotation.Value(),
                          Vec3d(record.x - extent * 0.5, record.y - extent * 0.5, record.z) *
                              CentimetersPerMeter,
                          Vec3d(1.0, 1.0, 1.0));
            decal.size = Vec3d(record.depth, record.width, record.length) * CentimetersPerMeter;
            decal.tint =
                LinearColor(record.tint[0], record.tint[1], record.tint[2], record.strength);
            if (auto added = places.TryPushBack(decal); !added) {
                return added;
            }
        }
    }

    return reader.IsAtEnd()
               ? Result<void>::Success()
               : Fail(path, "it is longer than its list of kinds says", ErrorCode::CorruptData);
}

} // namespace sandbox
