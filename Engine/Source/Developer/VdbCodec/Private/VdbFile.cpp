#include <VdbCodec/VdbFile.h>

#include "VdbInternal.h"

#include <Core/Move.h>

namespace rocks {
namespace vdb::detail {
namespace {

constexpr uint64 VdbMagic = 0x56444220u;
// 노드마다 mask 압축 메타데이터가 있는 첫 판이다. 라이브러리도 이보다 오래된 파일을 거부한다.
constexpr uint32 OldestVersion = 222;
constexpr uint32 NewestKnownVersion = 225;
constexpr usize UuidBytes = 36;
// 파일 하나의 grid 수 상한이다. 시뮬레이션 출력은 많아야 수십 개다.
constexpr usize MaxGrids = 4096;
// 이름이 겹치거나 빈 grid의 고유 이름에서 원래 이름과 번호를 나누는 문자다.
constexpr char UniqueNameSeparator = '\x1e';
constexpr StringView HalfSuffix = "_HalfFloat";
constexpr usize DoubleBytes = sizeof(double);
constexpr usize Vec3dBytes = 3 * DoubleBytes;
// 크기 뒤에 이어지는, 크기에서 얻은 값들이다(voxel 크기·역수 셋).
constexpr usize ScaleDerivedBytes = 4 * Vec3dBytes;
// 절두체 변환의 상자·좁아짐·깊이다.
constexpr usize FrustumShapeBytes = 2 * Vec3dBytes + 2 * DoubleBytes;

struct TreeTypeName {
    StringView name;
    VdbValueType type;
    uint32 components;
};

constexpr TreeTypeName TreeTypes[] = {
    {"Tree_half_5_4_3", VdbValueType::Half, 1},     {"Tree_float_5_4_3", VdbValueType::Float, 1},
    {"Tree_double_5_4_3", VdbValueType::Double, 1}, {"Tree_vec2s_5_4_3", VdbValueType::Float, 2},
    {"Tree_vec2d_5_4_3", VdbValueType::Double, 2},  {"Tree_vec3s_5_4_3", VdbValueType::Float, 3},
    {"Tree_vec3d_5_4_3", VdbValueType::Double, 3},  {"Tree_vec4s_5_4_3", VdbValueType::Float, 4},
    {"Tree_vec4d_5_4_3", VdbValueType::Double, 4},
};

StringView ReadString(ByteReader& reader) noexcept {
    const Span<const uint8> bytes = reader.Take(reader.ReadU32LE());
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

// 메타데이터 묶음(이름·타입·크기·byte)을 건너뛴다.
void SkipMetadata(ByteReader& reader) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        ReadString(reader);
        ReadString(reader);
        reader.Skip(reader.ReadU32LE());
    }
}

StringView OriginalName(StringView uniqueName) noexcept {
    for (usize index = 0; index < uniqueName.ByteCount(); ++index) {
        if (uniqueName.Data()[index] == UniqueNameSeparator) {
            return StringView(uniqueName.Data(), index);
        }
    }

    return uniqueName;
}

// 파일의 타입 이름에서 half 저장 표시를 떼고 표에서 찾는다. 모르는 타입이면 거짓이다.
bool ParseTreeType(StringView stored, VdbGridInfo& info, bool& savedAsHalf) noexcept {
    StringView name = stored;
    if (name.ByteCount() > HalfSuffix.ByteCount()) {
        const usize head = name.ByteCount() - HalfSuffix.ByteCount();
        if (StringView(name.Data() + head, HalfSuffix.ByteCount()) == HalfSuffix) {
            savedAsHalf = true;
            name = StringView(name.Data(), head);
        }
    }

    info.typeName = name;
    for (const TreeTypeName& known : TreeTypes) {
        if (known.name == name) {
            info.valueType = known.type;
            info.componentCount = known.components;
            return true;
        }
    }

    return false;
}

enum class MapKind : uint8 {
    Linear,
    Frustum,
    // 크기를 모르므로 그 뒤도 읽을 수 없다.
    Unknown
};

Vec3d ReadVec3d(ByteReader& reader) noexcept {
    Vec3d result;
    result.x = reader.ReadF64LE();
    result.y = reader.ReadF64LE();
    result.z = reader.ReadF64LE();
    return result;
}

void SetScale(Mat4d& matrix, const Vec3d& scale) noexcept {
    matrix.m[0] = scale.x;
    matrix.m[5] = scale.y;
    matrix.m[10] = scale.z;
}

// 선형 변환을 읽는다. OpenVDB도 행 벡터를 쓰므로 원소 순서가 Mat4d와 같다.
bool ReadLinearMap(StringView type, ByteReader& reader, Mat4d& matrix) noexcept {
    if (type == "AffineMap" || type == "UnitaryMap") {
        for (double& element : matrix.m) {
            element = reader.ReadF64LE();
        }

        return true;
    }

    if (type == "ScaleMap" || type == "UniformScaleMap") {
        SetScale(matrix, ReadVec3d(reader));
        reader.Skip(ScaleDerivedBytes);
        return true;
    }

    if (type == "TranslationMap") {
        matrix = Mat4d::Translation(ReadVec3d(reader));
        return true;
    }

    if (type == "ScaleTranslateMap" || type == "UniformScaleTranslateMap") {
        matrix = Mat4d::Translation(ReadVec3d(reader));
        SetScale(matrix, ReadVec3d(reader));
        reader.Skip(ScaleDerivedBytes);
        return true;
    }

    return false;
}

MapKind ReadMap(ByteReader& reader, Mat4d& matrix) noexcept {
    const StringView type = ReadString(reader);
    if (ReadLinearMap(type, reader, matrix)) {
        return MapKind::Linear;
    }

    if (type != "NonlinearFrustumMap") {
        return MapKind::Unknown;
    }

    reader.Skip(FrustumShapeBytes);
    Mat4d nested;
    return ReadLinearMap(ReadString(reader), reader, nested) ? MapKind::Frustum : MapKind::Unknown;
}

} // namespace
} // namespace vdb::detail

Result<VdbFile> VdbFile::Open(Allocator& allocator, Span<const uint8> bytes) noexcept {
    VdbFile file(allocator, bytes);
    if (auto read = file.ReadHeader(); !read) {
        return Result<VdbFile>::Failure(read.Error());
    }

    return Result<VdbFile>::Success(Move(file));
}

bool VdbFile::IsNewerVersion() const noexcept {
    return version_ > vdb::detail::NewestKnownVersion;
}

Result<void> VdbFile::ReadHeader() noexcept {
    using namespace vdb::detail;

    ByteReader reader(bytes_);
    const uint64 magic = reader.ReadU64LE();
    version_ = reader.ReadU32LE();
    if (reader.Failed() || magic != VdbMagic) {
        return Corrupt();
    }

    if (version_ < OldestVersion) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    reader.Skip(2 * sizeof(uint32)); // 라이브러리 판
    const bool hasOffsets = reader.ReadU8() != 0;
    reader.Skip(UuidBytes);
    SkipMetadata(reader);
    const usize gridCount = reader.ReadU32LE();
    if (reader.Failed()) {
        return Corrupt();
    }

    if (gridCount > MaxGrids) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    usize position = reader.Position();
    bool reachable = true;
    for (usize index = 0; index < gridCount; ++index) {
        if (auto pushed = infos_.TryPushBack(VdbGridInfo()); !pushed) {
            return pushed;
        }

        if (auto pushed = trees_.TryPushBack(Tree()); !pushed) {
            return pushed;
        }

        if (!reachable) {
            continue;
        }

        if (auto read = ReadGridAt(index, hasOffsets, position, reachable); !read) {
            return read;
        }
    }

    return ResolveInstances();
}

// position에 있는 grid의 서술과 헤더를 읽고 position을 다음 grid로 옮긴다. 다음 grid의 자리를 알 수
// 없으면 reachable이 거짓이 된다.
Result<void> VdbFile::ReadGridAt(usize index, bool hasOffsets, usize& position,
                                 bool& reachable) noexcept {
    using namespace vdb::detail;

    VdbGridInfo& info = infos_[index];
    Tree& tree = trees_[index];
    ByteReader reader(bytes_);
    reader.Seek(position);
    tree.uniqueName = ReadString(reader);
    info.name = OriginalName(tree.uniqueName);
    const bool knownType = ParseTreeType(ReadString(reader), info, tree.savedAsHalf);
    tree.parentName = ReadString(reader);
    const uint64 gridOffset = reader.ReadU64LE();
    reader.Skip(sizeof(uint64)); // 값 부분의 위치
    const uint64 endOffset = reader.ReadU64LE();
    if (reader.Failed()) {
        return Corrupt();
    }

    reachable = hasOffsets;
    if (hasOffsets) {
        if (gridOffset < reader.Position() || endOffset < gridOffset || endOffset > bytes_.Size()) {
            return Corrupt();
        }

        reader.Seek(static_cast<usize>(gridOffset));
        position = static_cast<usize>(endOffset);
    }

    if (!knownType) {
        return Result<void>::Success();
    }

    tree.compression = reader.ReadU32LE();
    SkipMetadata(reader);
    const MapKind map = ReadMap(reader, info.transform);
    if (reader.Failed()) {
        return Corrupt();
    }

    // 인스턴스는 부모의 트리를 부모의 압축으로 읽으므로 자기 압축 bit는 보지 않는다.
    const bool instance = !tree.parentName.IsEmpty();
    const bool knownCompression = (tree.compression & ~uint32{CompressKnown}) == 0;
    if (map == MapKind::Unknown || (!instance && !knownCompression)) {
        return Result<void>::Success();
    }

    if (!instance) {
        // 버퍼가 여럿인 트리는 지금 라이브러리도 만들지 않는다.
        const uint32 bufferCount = reader.ReadU32LE();
        if (!reader.Failed() && bufferCount != 1) {
            return Result<void>::Success();
        }

        tree.offset = reader.Position();
        const ValueLayout layout = MakeValueLayout(info, tree.savedAsHalf);
        const Span<const uint8> background = reader.Peek(layout.FullSize());
        if (reader.Failed() || background.Size() != layout.FullSize()) {
            return Corrupt();
        }

        for (uint32 component = 0; component < layout.components; ++component) {
            info.background[component] = LoadComponent(
                background.Data() + usize{component} * layout.fullBytes, layout.fullBytes);
        }

        if (!hasOffsets) {
            VdbGrid unused(infos_.GetAllocator());
            if (auto skipped = ReadTree(infos_.GetAllocator(), reader, layout, tree.compression,
                                        TreePass::Skip, unused);
                !skipped) {
                return skipped;
            }
        }

        tree.readable = true;
    }

    info.supported = map == MapKind::Linear;
    if (!hasOffsets) {
        position = reader.Position();
        reachable = true;
    }

    return Result<void>::Success();
}

// 인스턴스에 부모의 트리를 잇는다. 부모는 자기 트리를 가진 grid다.
Result<void> VdbFile::ResolveInstances() noexcept {
    for (usize index = 0; index < trees_.Size(); ++index) {
        Tree& tree = trees_[index];
        VdbGridInfo& info = infos_[index];
        if (tree.parentName.IsEmpty() || info.valueType == VdbValueType::Unknown) {
            continue;
        }

        usize parent = 0;
        while (parent < trees_.Size() && (!trees_[parent].parentName.IsEmpty() ||
                                          trees_[parent].uniqueName != tree.parentName)) {
            ++parent;
        }

        if (parent == trees_.Size() || infos_[parent].valueType != info.valueType ||
            infos_[parent].componentCount != info.componentCount) {
            return vdb::detail::Corrupt();
        }

        const Tree& source = trees_[parent];
        tree.compression = source.compression;
        tree.offset = source.offset;
        tree.savedAsHalf = source.savedAsHalf;
        tree.readable = source.readable;
        info.supported = info.supported && source.readable;
        for (uint32 component = 0; component < VdbMaxComponents; ++component) {
            info.background[component] = infos_[parent].background[component];
        }
    }

    return Result<void>::Success();
}

Result<void> VdbFile::ReadTreeAt(usize index, bool withValues, VdbGrid& out) const noexcept {
    using namespace vdb::detail;

    if (index >= infos_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!infos_[index].supported) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const Tree& tree = trees_[index];
    ByteReader reader(bytes_);
    reader.Seek(tree.offset);
    return ReadTree(infos_.GetAllocator(), reader, MakeValueLayout(infos_[index], tree.savedAsHalf),
                    tree.compression, withValues ? TreePass::Values : TreePass::Bounds, out);
}

Result<void> VdbFile::ReadGrid(usize index, VdbGrid& out) const noexcept {
    const auto clear = [&out]() noexcept {
        out.leaves.Clear();
        out.tiles.Clear();
        out.values.Clear();
        out.bounds = VdbBounds();
    };

    clear();
    auto read = ReadTreeAt(index, true, out);
    if (!read) {
        clear();
    }

    return read;
}

Result<VdbBounds> VdbFile::ReadBounds(usize index) const noexcept {
    VdbGrid scratch(infos_.GetAllocator());
    if (auto read = ReadTreeAt(index, false, scratch); !read) {
        return Result<VdbBounds>::Failure(read.Error());
    }

    return Result<VdbBounds>::Success(scratch.bounds);
}

} // namespace rocks
