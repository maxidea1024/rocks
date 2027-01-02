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

// 게임 값에서 이 필드가 있는 자리다. value는 원본 필드의 주소다.
inline const void* MemberOf(const NetSchemaField& field, const void* value) noexcept {
    return field.memberAddress != nullptr ? field.memberAddress(const_cast<void*>(value)) : value;
}

// 노드 나무를 따라가며 게임 값, 상태 칸, bit를 오가는 한 번의 작업이다. cell은 언제나 그 노드의
// 칸이다.
//
// 새 상태는 0으로 지운 칸에 만든다. 도중에 실패해도 그 칸에 Release를 부르면 만들던 블록이 모두
// 돌아간다.
class NetValueOps {
public:
    NetValueOps(Span<const NetValueNode> nodes, Allocator& allocator,
                const NetValueContext& context) noexcept
        : nodes_(nodes), allocator_(allocator), context_(context),
          owner_(context.owner != nullptr ? *context.owner : RuntimeReferenceOwner{}) {
    }

    // 0으로 지운 칸을 형식의 기본값으로 채운다: 0, 항등 회전, +X 방향, 첫 열거자, 빈
    // 문자열·컨테이너. 범위에 0이 없으면 가장 가까운 끝이다. 할당하지 않는다.
    void Initialize(const NetValueNode& node, uint8* cell) noexcept;
    // 정한 부동소수점 환경에서 한다.
    Result<void> Quantize(const NetValueNode& node, const void* value, uint8* cell) noexcept;
    Result<void> Dequantize(const NetValueNode& node, const uint8* cell, void* value) noexcept;
    void Write(const NetValueNode& node, const uint8* cell, NetBitWriter& writer,
               NetAudience audience) noexcept;
    // 틀린 bit는 reader를 실패로 만들고 성공을 돌려준다. 오류는 할당 실패뿐이다.
    Result<void> Read(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                      NetAudience audience) noexcept;

    // 원소 단위 컨테이너(IsKeyedForm)의 일이다.
    //
    // 새로 양자화한 칸 fresh로 cell을 바꾸고 바뀐 원소와 지운 키에 context의 순번을 적는다. 같으면
    // fresh를 버리고 거짓이다. 실패하면 fresh는 돌아가고 cell은 그대로다.
    Result<bool> AdoptKeyed(const NetValueNode& node, uint8* cell, uint8* fresh) noexcept;
    void WriteKeyed(const NetValueNode& node, const uint8* cell, uint32 since, NetBitWriter& writer,
                    NetAudience audience) noexcept;
    // 순번이 revision보다 앞선 상대에게는 전체를 싣게 한다.
    static void RaiseFloor(uint8* cell, uint32 revision) noexcept;
    // 전체나 delta를 읽어 cell을 바꾼다. 결과는 바뀌었는지다. 틀린 bit면 reader가 실패가 되고,
    // 실패하면 cell은 그대로다.
    Result<bool> ReadKeyed(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                           NetAudience audience) noexcept;

    // node를 양자화할 때 키 순서의 원소마다 순회한 순서를 order에 남긴다. 두 순서가 같으면 비워
    // 둔다. node 안의 다른 컨테이너는 남기지 않는다.
    void KeepOrder(const NetValueNode& node, Array<uint32>& order) noexcept {
        orderedNode_ = &node;
        order_ = &order;
    }

    // 양자화한 원소 단위 컨테이너와 KeepOrder가 남긴 순서다.
    struct OrderedCell {
        const uint8* cell;
        Span<const uint32> order;
    };

    // 두 값에서 다른 원소를 순회한 순서로 더한다. out에는 자리를 잡아 두었어야 한다.
    void DiffKeyed(const NetValueNode& node, const OrderedCell& before, const OrderedCell& after,
                   NetElementDiff& out) noexcept;

    // 이제 없는 대상을 가리키는 객체 참조를 null로 바꾼다. 결과는 바꾼 것이 있는지다.
    bool DropObjects(const NetValueNode& node, uint8* cell) noexcept;
    bool IsSame(const NetValueNode& node, const uint8* left, const uint8* right) const noexcept;
    // 게임 값을, 보냈다가 되돌리면 나올 값으로 그 자리에서 바꾼다. 결과는 바뀌었는지다. Map과 Set의
    // 키는 그대로 둔다. 할당하지 않는다.
    bool Settle(const NetValueNode& node, void* value) noexcept;
    // from을 0으로 지운 칸 cell에 복사한다. 원소 단위 컨테이너의 이력은 옮기지 않는다.
    Result<void> Copy(const NetValueNode& node, const uint8* from, uint8* cell) noexcept;
    // 객체 참조를, 그 객체를 지금 양자화하면 나올 값으로 바꾼다. 이쪽에 없는 대상은 null이다.
    Result<void> Renumber(const NetValueNode& node, uint8* cell) noexcept;
    void Release(const NetValueNode& node, uint8* cell) noexcept;

    // Quantize가 함께 쓰는 표를 읽기만 하게 한다. known이 모르는 참조·이름·에셋·클래스를 만나면
    // (null이면 비어 있지 않은 모든 것) 거기서 실패하고 NeedsTables가 참이다. 가리킨 대상은
    // context의 targets에 이미 있는 자리만큼만 적는다. 그래서 할당하지 않는다.
    void ReadTablesOnly(const NetReferenceCodec* known) noexcept {
        readsOnly_ = true;
        known_ = known;
    }

    bool NeedsTables() const noexcept {
        return needsTables_;
    }

    // 이 작업에서 범위 밖 값을 잘랐는지다.
    bool Clamped() const noexcept {
        return clamped_;
    }

private:
    struct EntryVisit;
    struct KeyCursor;

    const NetValueNode& Child(const NetValueNode& node, uint32 index) const noexcept {
        return nodes_[node.firstChild + index];
    }

    static constexpr usize MaxLeafBytes = 32;
    // 자식이 없는 노드의 Settle이다.
    bool SettleLeaf(const NetValueNode& node, void* value) noexcept;

    // 표를 읽기만 해서는 담을 수 없는 값이다.
    Result<void> LeaveForTables() noexcept {
        needsTables_ = true;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> QuantizeNode(const NetValueNode& node, const void* value, uint8* cell) noexcept;
    Result<void> QuantizeObject(const NetValueNode& node, ObjectHandle object,
                                uint8* cell) noexcept;

    NetReferenceCodec& References() const noexcept;
    RuntimeReferenceOwner& Owner() noexcept;
    Result<NetStateBlock*> AllocateBlock(uint32 count, usize size) noexcept;
    void FreeBlock(NetStateBlock* block) noexcept;
    // 담은 에셋을 번호의 표를 가진 쪽에 알린다. 없으면 아무것도 하지 않는다.
    void NoteAsset(AssetId asset) noexcept;
    Result<void> NoteTarget(const NetReferenceTarget& target) noexcept;
    Result<void> StoreBytes(Span<const uint8> bytes, uint8* cell) noexcept;

    Result<void> QuantizeText(const NetValueNode& node, const void* value, uint8* cell) noexcept;
    Result<void> QuantizeEntries(const NetValueNode& node, const void* value, uint8* cell) noexcept;
    Result<void> SortEntries(const NetValueNode& node, uint8* cell) noexcept;
    // 받은 값을 필드가 담을 수 없어 null로 썼다.
    void CountRejected() noexcept;
    Result<void> DequantizeObject(const NetValueNode& node, const uint8* cell,
                                  void* value) noexcept;
    // 이쪽이 받을 수 없는 클래스가 키인 원소의 자리를 모은다. 앞에서부터다.
    Result<void> FindRejectedKeys(const NetValueNode& node, const uint8* entries, usize count,
                                  Array<uint32>& rejected) noexcept;
    Result<void> DequantizeEntries(const NetValueNode& node, const uint8* entries, usize count,
                                   void* value) noexcept;

    void WriteBytes(const NetValueNode& node, const uint8* cell, NetBitWriter& writer) noexcept;
    Result<void> ReadBytes(const NetValueNode& node, NetBitReader& reader, uint8* cell) noexcept;
    Result<void> ReadEntries(const NetValueNode& node, NetBitReader& reader, uint8* cell,
                             NetAudience audience) noexcept;

    bool IsSameEntry(const NetValueNode& node, const uint8* left,
                     const uint8* right) const noexcept;
    bool NextKey(const NetValueNode& key, Span<KeyCursor> cursors) const noexcept;
    // cell의 옛 내용과 fresh의 새 원소를 견줘 이력 블록을 만든다. 성공하면 지운 키의 칸을 옛
    // 내용에서 옮겨 간다(옛 칸은 0이 된다).
    Result<NetStateBlock*> MakeHistory(const NetValueNode& node, uint8* cell,
                                       const uint8* fresh) noexcept;
    void ReleaseHistory(const NetValueNode& node, uint8* cell) noexcept;
    Result<bool> MergeDelta(const NetValueNode& node, uint8* cell, uint8* changed, uint8* removed,
                            NetBitReader& reader) noexcept;

    // Map·Set 원소의 순서다(키의 상태로 정한다).
    int CompareKeys(const NetValueNode& key, const uint8* left, const uint8* right) const noexcept;

    Span<const NetValueNode> nodes_;
    Allocator& allocator_;
    const NetValueContext& context_;
    // StructRefArray의 원소를 쓰는 동안 element가 그 원소다.
    RuntimeReferenceOwner owner_;
    bool clamped_ = false;
    bool readsOnly_ = false;
    bool needsTables_ = false;
    const NetReferenceCodec* known_ = nullptr;
    const NetValueNode* orderedNode_ = nullptr;
    Array<uint32>* order_ = nullptr;
};

// 상태 칸의 SoftObject다.
struct NetSoftCell {
    AssetId asset{};
    NetStateBlock* path = nullptr;
};

// 상태 칸의 원소 단위 컨테이너다. entries는 Map·Set의 블록과 같고, history는 권한 쪽에만 있다.
struct NetKeyedCell {
    NetStateBlock* entries = nullptr;
    NetStateBlock* history = nullptr;
};

// 원소가 entries개일 때 남겨 두는 지운 키(묘비)의 상한이다. 넘으면 오래된 것을 버린다.
constexpr uint32 NetTombstoneLimit(uint32 entries) noexcept {
    return entries > 16 ? entries : 16;
}

// soft 참조 경로의 byte 상한이다.
inline constexpr uint32 NetMaxSoftPathBytes = NetDefaultStringBytes;

} // namespace rocks::net
