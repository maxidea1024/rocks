#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 마디 번호가 없음이다(루트의 부모).
inline constexpr uint32 InspectorNoNode = NumericLimits<uint32>::Max();

// 원본 하나가 짓는 마디 수 상한이다(Docs/Design/RocksStrata 29.4절 2 — 넘으면 자르고 Warning 한
// 번).
inline constexpr uint32 InspectorMaxNodes = 100000;

// 원소 행이 아님이다(InspectorNode::element).
inline constexpr uint32 InspectorNoElement = NumericLimits<uint32>::Max();

// 컨테이너 하나가 보이는 원소 행 수 상한이다(29.4절 2 — 넘으면 남은 수 글자 행 하나).
inline constexpr uint32 InspectorMaxElementRows = 1000;

// 마디 종류다(Docs/Design/RocksStrata 29장 STD111). Category·Group은 범주 경로의 첫 마디·나머지
// 마디, Value는 단일 값 필드·원소(FieldValue로 읽고 쓴다), Struct는 펼침 마디(멤버가 자식),
// Container는 배열·정적 배열 머리(원소가 자식), More는 원소 행 상한 뒤 남은 원소 수 글자 행이다
// (29장 ST6b3b 세부 3).
enum class InspectorNodeKind : uint8 {
    Category,
    Group,
    Value,
    Struct,
    Container,
    More
};

// 행 마디 하나다(Docs/Design/RocksStrata 29.3절 InspectorNode). 경로는 표의 단계 저장소 안
// 범위(pathStart·pathCount — 기준 타입 기준 PropertyPath)이고, field·toolTip·internalName은 기준
// 타입 lease가 지키는 스키마를 가리킨다(원본이 lease를 쥐는 동안 유효하다).
struct InspectorNode {
    explicit InspectorNode(Allocator& allocator) noexcept
        : children(allocator), displayName(allocator), persistId(allocator) {
    }

    uint64 key = 0;
    uint32 parent = InspectorNoNode;
    InspectorNodeKind kind = InspectorNodeKind::Value;
    Array<uint32> children;
    uint32 pathStart = 0;
    uint32 pathCount = 0;
    const FieldSchema* field = nullptr;
    // 행 값 형식이다(필드는 field->value, 원소 행은 field->element — field는 컨테이너 필드).
    ValueType value{};
    // 원소 행의 번호다(아니면 InspectorNoElement).
    uint32 element = InspectorNoElement;
    // Container: 지을 때 본 원소 수(countKnown — 모든 대상이 같은 수였음), More: 남은 원소 수.
    uint32 count = 0;
    bool countKnown = false;
    String displayName;
    String persistId;
    StringView internalName{};
    StringView toolTip{};
    bool advanced = false;
    bool readOnly = false;
    // 읽기 상태다(InspectorSource::ReadValues가 채운다): 대상마다 값이 다름, 읽지 못한 대상이 있음.
    bool undetermined = false;
    bool unreadable = false;
};

// 원본이 쥐는 마디 표다: 마디, 루트 마디 번호(표시 순서), 경로 단계 저장소, 키 → 마디 번호.
struct InspectorTable {
    explicit InspectorTable(Allocator& allocator) noexcept
        : nodes(allocator), roots(allocator), steps(allocator), index(allocator) {
    }

    void Clear() noexcept {
        nodes.Clear();
        roots.Clear();
        steps.Clear();
        index.Clear();
    }

    // key의 마디다(없으면 null).
    const InspectorNode* Find(uint64 key) const noexcept {
        const uint32* found = index.Find(key);
        return found != nullptr ? &nodes[*found] : nullptr;
    }

    InspectorNode* Find(uint64 key) noexcept {
        const uint32* found = index.Find(key);
        return found != nullptr ? &nodes[*found] : nullptr;
    }

    // node의 경로다(표가 바뀔 때까지 유효하다).
    PropertyPath PathOf(const InspectorNode& node) const noexcept {
        return PropertyPath{Span<const PathStep>(steps.Data() + node.pathStart, node.pathCount)};
    }

    Array<InspectorNode> nodes;
    Array<uint32> roots;
    Array<PathStep> steps;
    HashMap<uint64, uint32> index;
};

} // namespace rocks::editor
