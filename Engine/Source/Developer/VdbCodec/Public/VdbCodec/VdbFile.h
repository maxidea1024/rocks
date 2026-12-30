#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// OpenVDB 파일(.vdb) 읽기다(Docs/Design/Renderer 48.11절 3 — SVT5a). 연기·불·구름 시뮬레이션이
// 내보내는 희소 볼륨을 sparse volume texture 임포터가 가져올 때 쓴다. OpenVDB 라이브러리를 쓰지
// 않으므로 모든 호스트에서 같은 값이 나온다.
//
// 읽는 것: 파일 판 222 이상, 5-4-3 트리(32³·16³·8³ 노드), half·float·double의 스칼라와 2–4성분
// 벡터, 압축 없음·ZIP·Blosc(LZ4), mask 압축, half로 저장한 값, 트리를 같이 쓰는 인스턴스, 선형
// 변환. 비활성 voxel에 저장된 값은 주지 않는다(표본에 쓰이지 않는다 — active가 아닌 곳은
// background다).
//
// 사용 예:
//   auto opened = VdbFile::Open(allocator, fileBytes);
//   if (!opened) { return Result<void>::Failure(opened.Error()); }
//
//   const VdbFile& file = opened.Value();
//   VdbGrid grid(allocator);
//   for (usize index = 0; index < file.Grids().Size(); ++index) {
//       const VdbGridInfo& info = file.Grids()[index];
//       if (!info.supported || info.name != "density") { continue; }
//
//       if (auto read = file.ReadGrid(index, grid); !read) { ... }
//       for (const VdbLeaf& leaf : grid.leaves) {
//           const float* value = grid.values.Data() + leaf.firstValue;
//           for (uint32 voxel = 0; voxel < VdbLeafVoxels; ++voxel) {
//               if (leaf.IsActive(voxel)) {
//                   Use(leaf.VoxelPosition(voxel), value);
//                   value += info.componentCount;
//               }
//           }
//       }
//   }
namespace rocks {

// leaf 노드 한 변과 voxel 수다.
inline constexpr int32 VdbLeafSize = 8;
inline constexpr uint32 VdbLeafVoxels = 512;
// 벡터 grid의 최대 성분 수다.
inline constexpr uint32 VdbMaxComponents = 4;

enum class VdbValueType : uint8 {
    // 읽지 않는 타입이다(bool·정수·문자열·점).
    Unknown,
    Half,
    Float,
    Double
};

// 파일에 든 grid 하나의 정보다. 문자열은 파일 byte를 가리킨다(Open에 준 byte가 살아 있는 동안).
struct VdbGridInfo {
    // 저장한 이름이다. 비거나 서로 같을 수 있고, UTF-8인지 검사하지 않는다.
    StringView name;
    // 파일이 적은 트리 타입이다(예: "Tree_float_5_4_3" — 진단용).
    StringView typeName;
    VdbValueType valueType = VdbValueType::Unknown;
    // 값의 성분 수(1–4)다. 모르는 타입이면 0이다.
    uint32 componentCount = 0;
    // active가 아닌 곳의 값이다. 쓰지 않는 성분은 0이다.
    float background[VdbMaxComponents] = {};
    // grid 좌표(voxel 번호)에서 월드로 가는 변환이다(행 벡터 — Matrix4 규칙과 같다). 절두체
    // 변환이나 모르는 타입이면 단위 행렬이다.
    Mat4d transform;
    // ReadGrid·ReadBounds로 읽을 수 있는지다.
    bool supported = false;
};

// active voxel이 있는 8³ 노드다.
struct VdbLeaf {
    IntVec3 origin;
    // voxel 번호 = x × 64 + y × 8 + z(노드 안 좌표)인 active bit다.
    uint64 active[VdbLeafVoxels / 64] = {};
    // 첫 active voxel의 값이 있는 VdbGrid::values의 원소 번호다. 이어서 active voxel의 값이 voxel
    // 번호 순서로 성분 수만큼씩 놓인다.
    usize firstValue = 0;

    constexpr bool IsActive(uint32 voxel) const noexcept {
        return ((active[voxel / 64] >> (voxel % 64)) & 1u) != 0;
    }

    constexpr IntVec3 VoxelPosition(uint32 voxel) const noexcept {
        return IntVec3(origin.x + static_cast<int32>(voxel / 64),
                       origin.y + static_cast<int32>(voxel / 8 % 8),
                       origin.z + static_cast<int32>(voxel % 8));
    }
};

// 안의 모든 voxel이 active이고 값이 같은 정육면체다. 한 변(size)은 8·128·4096이다.
struct VdbTile {
    IntVec3 origin;
    int32 size = 0;
    float value[VdbMaxComponents] = {};
};

// active voxel을 모두 담는 가장 작은 상자다(minimum 이상 maximum 미만). active voxel이 없으면
// IsEmpty이고 둘 다 0이다.
struct VdbBounds {
    IntVec3 minimum;
    IntVec3 maximum;

    constexpr bool IsEmpty() const noexcept {
        return minimum.x >= maximum.x;
    }

    friend constexpr bool operator==(const VdbBounds&, const VdbBounds&) noexcept = default;
};

// 읽은 grid다. leaf·tile은 겹치지 않는다. float 범위를 넘는 double은 무한대가 된다.
struct VdbGrid {
    explicit VdbGrid(Allocator& allocator) noexcept
        : leaves(allocator), tiles(allocator), values(allocator) {
    }

    Array<VdbLeaf> leaves;
    Array<VdbTile> tiles;
    Array<float> values;
    VdbBounds bounds;
};

// 연 VDB 파일이다. 파일 byte를 빌리므로 byte가 이 객체보다 오래 살아야 한다. const 함수는 여러
// 스레드가 함께 불러도 된다(allocator가 스레드 안전일 때).
class ROCKS_VDBCODEC_API VdbFile {
public:
    // 헤더와 grid 목록을 읽는다. 오류: VDB가 아니거나 손상(CorruptData), 판 222 미만(Unsupported),
    // grid가 4096개를 넘음(CapacityExceeded), 할당 실패.
    static Result<VdbFile> Open(Allocator& allocator, Span<const uint8> bytes) noexcept;

    // 파일에 적힌 순서의 grid다. 스트림으로 쓴 파일(grid 위치가 없는 것)에서 트리의 끝을 알 수 없는
    // grid(모르는 값 타입·변환·압축 bit, 버퍼가 하나가 아닌 트리)를 만나면 그 뒤는 찾을 수 없어,
    // 이름과 타입이 빈 항목(supported = false)으로 남는다. 절두체 변환의 grid는 읽지 않을 뿐 끝은
    // 알 수 있어 뒤를 막지 않는다.
    Span<const VdbGridInfo> Grids() const noexcept {
        return infos_.View();
    }

    // 이 코드가 아는 마지막 판(225)보다 새로운 파일이다. 읽기는 하지만 값이 틀릴 수 있어 부르는
    // 쪽이 알린다.
    bool IsNewerVersion() const noexcept;

    uint32 Version() const noexcept {
        return version_;
    }

    // grid의 active 값을 모두 읽어 out을 채운다(앞 내용은 지운다). 오류: 번호가 범위 밖
    // (InvalidArgument), supported가 아님(Unsupported), 손상(CorruptData), 지원하지 않는 Blosc
    // codec(Unsupported), 좌표가 int32 끝에 닿음(CapacityExceeded), 할당 실패. 실패하면 out은 비어
    // 있다.
    Result<void> ReadGrid(usize index, VdbGrid& out) const noexcept;

    // 값을 풀지 않고 active 범위만 구한다. 시퀀스의 전체 크기를 먼저 정할 때 쓴다. 오류는
    // ReadGrid와 같지만 leaf의 값 부분은 보지 않는다: 그 부분만 손상됐거나 지원하지 않는 Blosc
    // codec이면 여기서는 성공하고 ReadGrid가 실패한다.
    Result<VdbBounds> ReadBounds(usize index) const noexcept;

private:
    // grid의 트리가 놓인 자리다.
    struct Tree {
        StringView uniqueName;
        StringView parentName;
        uint32 compression = 0;
        // 배경값의 위치다(인스턴스면 부모의 것).
        usize offset = 0;
        bool savedAsHalf = false;
        bool readable = false;
    };

    explicit VdbFile(Allocator& allocator, Span<const uint8> bytes) noexcept
        : bytes_(bytes), infos_(allocator), trees_(allocator) {
    }

    Result<void> ReadHeader() noexcept;
    Result<void> ReadGridAt(usize index, bool hasOffsets, usize& position,
                            bool& reachable) noexcept;
    Result<void> ResolveInstances() noexcept;
    Result<void> ReadTreeAt(usize index, bool withValues, VdbGrid& out) const noexcept;

    Span<const uint8> bytes_;
    Array<VdbGridInfo> infos_;
    Array<Tree> trees_;
    uint32 version_ = 0;
};

} // namespace rocks
