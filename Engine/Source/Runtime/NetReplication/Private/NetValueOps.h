#pragma once

#include <NetReplication/NetSchema.h>

namespace rocks::net {

// 상태 밖에 두는 가변 길이 내용이다. 상태 칸은 이 블록의 주소를 담고, 내용이 비면 null이다.
// 문자열과 Text는 byte가, 컨테이너는 원소 칸이 바로 뒤에 이어진다.
struct alignas(NetStateAlignment) NetStateBlock {
    uint32 count = 0; // byte 수 또는 원소 수
    uint32 size = 0;  // 내용의 byte 수

    uint8* Data() noexcept {
        return reinterpret_cast<uint8*>(this + 1);
    }

    const uint8* Data() const noexcept {
        return reinterpret_cast<const uint8*>(this + 1);
    }

    Span<const uint8> Bytes() const noexcept {
        return Span<const uint8>(Data(), size);
    }
};

// 노드 나무를 따라가며 게임 값, 상태 칸, bit를 오가는 한 번의 작업이다. cell은 언제나 그 노드의
// 칸이다.
//
// 새 상태는 0으로 지운 칸에 만든다. 도중에 실패해도 그 칸에 Release를 부르면 만들던 블록이 모두
// 돌아간다.
class NetValueOps {
public:
    NetValueOps(Span<const NetValueNode> nodes, Allocator& allocator,
                const NetValueContext& context) noexcept
        : nodes_(nodes), allocator_(allocator), context_(context) {
    }

    // 0으로 지운 칸을 형식의 기본값으로 채운다: 0, 항등 회전, +X 방향, 첫 열거자, 빈
    // 문자열·컨테이너. 범위에 0이 없으면 가장 가까운 끝이다. 할당하지 않는다.
    void Initialize(const NetValueNode& node, uint8* cell) noexcept;
    Result<void> Quantize(const NetValueNode& node, const void* value, uint8* cell) noexcept;
    Result<void> Dequantize(const NetValueNode& node, const uint8* cell, void* value) noexcept;
    void Write(const NetValueNode& node, const uint8* cell, NetBitWriter& writer,
               NetAudience audience) noexcept;
    // 틀린 bit는 reader를 실패로 만들고 성공을 돌려준다. 오류는 할당 실패뿐이다.
    Result<void> Read(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                      NetAudience audience) noexcept;
    bool IsSame(const NetValueNode& node, const uint8* left, const uint8* right) const noexcept;
    void Release(const NetValueNode& node, uint8* cell) noexcept;

    // 이 작업에서 범위 밖 값을 잘랐는지다.
    bool Clamped() const noexcept {
        return clamped_;
    }

private:
    struct EntryVisit;

    const NetValueNode& Child(const NetValueNode& node, uint32 index) const noexcept {
        return nodes_[node.firstChild + index];
    }

    NetReferenceCodec& References() const noexcept;
    Result<NetStateBlock*> AllocateBlock(uint32 count, usize size) noexcept;
    void FreeBlock(NetStateBlock* block) noexcept;
    Result<void> StoreBytes(Span<const uint8> bytes, uint8* cell) noexcept;

    Result<void> QuantizeText(const NetValueNode& node, const void* value, uint8* cell) noexcept;
    Result<void> QuantizeEntries(const NetValueNode& node, const void* value, uint8* cell) noexcept;
    Result<void> SortEntries(const NetValueNode& node, uint8* cell) noexcept;
    Result<void> DequantizeEntries(const NetValueNode& node, const uint8* entries, usize count,
                                   void* value) noexcept;

    void WriteBytes(const NetValueNode& node, const uint8* cell, NetBitWriter& writer) noexcept;
    Result<void> ReadBytes(const NetValueNode& node, NetBitReader& reader, uint8* cell) noexcept;
    Result<void> ReadEntries(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                             NetAudience audience) noexcept;

    // Map·Set 원소의 순서다(키의 상태로 정한다).
    int CompareKeys(const NetValueNode& key, const uint8* left, const uint8* right) const noexcept;

    Span<const NetValueNode> nodes_;
    Allocator& allocator_;
    const NetValueContext& context_;
    bool clamped_ = false;
};

// 상태 칸의 SoftObject다.
struct NetSoftCell {
    AssetId asset{};
    NetStateBlock* path = nullptr;
};

// soft 참조 경로의 byte 상한이다.
inline constexpr uint32 NetMaxSoftPathBytes = NetDefaultStringBytes;

} // namespace rocks::net
