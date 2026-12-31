#pragma once

#include <Serialization/Record.h>

// 묶음 배열(WireType::PackedRecords = 20)의 원소 구성이다(설계: Docs/Design/PackedStructArray.ko.md
// 3.1절). 원소 struct의 필드 ID·wire tag·중첩 struct를 앞순서로 한 번만 적고, 원소마다 숫자 잎의
// 값만 이어 붙인다.
namespace rocks {

// 구성 노드 수의 상한이다(원소 struct 자신은 세지 않는다).
inline constexpr uint32 MaxPackedRecordNodes = 4096;

// 원소 struct를 1로 세는 중첩 깊이의 상한이다.
inline constexpr uint32 MaxPackedRecordDepth = 16;

// 노드의 부모가 원소 struct 자신이라는 표시다.
inline constexpr uint32 PackedRecordRoot = NumericLimits<uint32>::Max();

// 구성 노드 하나다. 잎이면 wireType이 숫자 tag이고 structure·version·childCount는 0이다. 중첩
// struct면 wireType이 Record이고 자식이 바로 뒤에 이어진다.
struct PackedRecordNode {
    Guid field;
    uint32 wireType = 0;
    Guid structure;
    uint32 version = 0;
    uint32 childCount = 0;
    // 부모 노드 번호다(원소 struct 바로 아래면 PackedRecordRoot).
    uint32 parent = PackedRecordRoot;
    // 이 노드와 그 아래를 건너뛴 다음 노드 번호다.
    uint32 next = 0;
    // 행 안에서 이 노드의 값이 시작하는 byte다.
    uint32 rowOffset = 0;
};

// 숫자 잎 tag의 byte 수다(Bool 1, U32·F32 4, U64·I64·F64 8). 잎이 될 수 없는 tag는 0이다.
//
// 사용 예:
//   PackedRecordLeafBytes(static_cast<uint32>(WireType::F64)); // 8
ROCKS_SERIALIZATION_API uint32 PackedRecordLeafBytes(uint32 wireType) noexcept;

// 원소 구성을 앞순서로 쌓는다. 이동만 된다. allocator는 이 값보다 오래 살아야 한다.
//
// 사용 예(Transform처럼 중첩 struct가 있는 원소):
//   PackedRecordLayout layout(allocator);
//   layout.Begin(itemStruct, 1);
//   layout.BeginStruct(positionField, vectorStruct, 1);
//   layout.AddLeaf(xField, WireType::F64);
//   layout.EndStruct();
//   layout.AddLeaf(flagsField, WireType::U32);
//   layout.Finish();
//   // layout.RowBytes() == 12
//
// 오류: 0인 ID·버전, 잎이 될 수 없는 tag, 자식 없는 struct, 순서가 맞지 않는 호출은
// InvalidArgument, 노드 수·깊이 초과는 CapacityExceeded, 같은 부모 안의 중복 필드 ID는 Finish가
// AlreadyExists, 할당 실패는 OutOfMemory다. 실패하면 구성을 버리고 Begin부터 다시 한다.
class ROCKS_SERIALIZATION_API PackedRecordLayout {
public:
    explicit PackedRecordLayout(Allocator& allocator) noexcept;
    PackedRecordLayout(PackedRecordLayout&&) noexcept = default;
    PackedRecordLayout& operator=(PackedRecordLayout&&) noexcept = default;
    PackedRecordLayout(const PackedRecordLayout&) = delete;
    PackedRecordLayout& operator=(const PackedRecordLayout&) = delete;

    // 앞 구성을 비우고 원소 struct를 연다.
    Result<void> Begin(Guid structure, uint32 version) noexcept;
    // 지금 struct에 숫자 잎을 더한다.
    Result<void> AddLeaf(Guid field, uint32 wireType) noexcept;

    Result<void> AddLeaf(Guid field, WireType wireType) noexcept {
        return AddLeaf(field, static_cast<uint32>(wireType));
    }

    // 지금 struct에 중첩 struct 필드를 더하고 그 안으로 들어간다.
    Result<void> BeginStruct(Guid field, Guid structure, uint32 version) noexcept;
    // 중첩 struct 하나를 닫는다. 원소 struct는 Finish가 닫는다.
    Result<void> EndStruct() noexcept;
    // 구성을 끝낸다. 중첩 struct가 모두 닫혀 있어야 한다.
    Result<void> Finish() noexcept;

    bool IsFinished() const noexcept {
        return finished_;
    }

    Guid Structure() const noexcept {
        return structure_;
    }

    uint32 Version() const noexcept {
        return version_;
    }

    // 원소 struct 바로 아래의 필드 수다.
    uint32 ChildCount() const noexcept {
        return childCount_;
    }

    Span<const PackedRecordNode> Nodes() const noexcept {
        return nodes_.View();
    }

    // 원소 하나의 값 byte 수다(잎 폭의 합).
    uint32 RowBytes() const noexcept {
        return rowBytes_;
    }

    // 이 구성을 적은 묶음 머리(형식 번호부터 마지막 노드까지)의 byte 수다.
    usize HeaderBytes() const noexcept;

private:
    // 지금 열린 struct의 자식 수를 하나 늘리고 노드를 붙인다.
    Result<void> Append(PackedRecordNode node) noexcept;
    Result<void> CheckFieldIds() const noexcept;

    Array<PackedRecordNode> nodes_;
    Guid structure_;
    uint32 version_ = 0;
    uint32 childCount_ = 0;
    uint32 rowBytes_ = 0;
    // 열린 struct 수다(원소 struct 포함, 0이면 Begin 전이거나 끝났다).
    uint32 depth_ = 0;
    // 가장 안쪽에 열린 struct의 노드 번호다.
    uint32 open_ = PackedRecordRoot;
    bool finished_ = false;
};

} // namespace rocks
