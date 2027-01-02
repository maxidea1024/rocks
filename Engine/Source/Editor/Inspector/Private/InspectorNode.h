#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorFieldOptions.h>
#include <Inspector/InspectorFieldToggle.h>
#include <Localization/Text.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <Object/EditCondition.h>
#include <Object/TypeLease.h>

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
// Container는 배열·정적 배열·Set·Map 머리(원소가 자식), More는 원소 행 상한 뒤 남은 원소 수 글자
// 행, Key는 Set 원소(값 칸은 지을 때 읽은 키 글자 — 키 바꾸기는 29.7절 후속)다(29장 ST6b3b
// 세부 3·4). Map 원소는 값 종류대로 Value·Struct다(경로 끝 단계가 키). Optional은 Optional 필드다
// (값 형식은 안쪽 형식 — 모든 대상이 set이면 안쪽 단일 값은 이 마디가 값 행, 안쪽 값 struct는
// 멤버가 자식, 29장 ST6b3c 세부 3). Instanced는 InstancedStruct 값(필드·배열 원소·Map 값)이다(값
// 형식은 그 InstancedStruct 형식 — 모든 대상이 같은 형으로 차 있으면 담긴 struct 멤버가 자식, 세부
// 4). Custom·CustomGroup은 배치가 더한 사용자 정의 행·묶음이다(29장 ST6d4 — 필드 없음, 칸은 배치
// 공장, custom이 원본 사용자 정의 저장소 번호).
enum class InspectorNodeKind : uint8 {
    Category,
    Group,
    Value,
    Struct,
    Container,
    More,
    Key,
    Optional,
    Instanced,
    Custom,
    CustomGroup
};

// 사용자 정의 행이 아님이다(InspectorNode::custom — 작성기 InspectorLayoutBuilder::NoCustomParent와
// 같은 값이다, InspectorSourceCustom.cpp static_assert).
inline constexpr uint32 InspectorNoCustom = NumericLimits<uint32>::Max();

// 행 마디 하나다(Docs/Design/RocksStrata 29.3절 InspectorNode). 경로는 표의 단계 저장소 안
// 범위(pathStart·pathCount — 기준 타입 기준 PropertyPath)이고, field·internalName은 기준 타입
// lease가 지키는 스키마를 가리킨다(원본이 lease를 쥐는 동안 유효하다).
struct InspectorNode {
    explicit InspectorNode(Allocator& allocator) noexcept
        : children(allocator), displayName(allocator), persistId(allocator), keyText(allocator),
          valueText(allocator) {
    }

    uint64 key = 0;
    uint32 parent = InspectorNoNode;
    InspectorNodeKind kind = InspectorNodeKind::Value;
    Array<uint32> children;
    uint32 pathStart = 0;
    uint32 pathCount = 0;
    // 경로 키 범위다(표 keys 안 — Set·Map 원소와 그 아래 마디).
    uint32 keyStart = 0;
    uint32 keyCount = 0;
    const FieldSchema* field = nullptr;
    // 행 값 형식이다(필드는 field->value, 원소 행은 field->element — field는 컨테이너 필드).
    ValueType value{};
    // 배치가 좁힌 ClassReference 후보 기반이다(InspectorLayoutBuilder::RestrictFieldClass — 최상위
    // 필드와 그 아래 마디, 없으면 빈 TypeId).
    TypeId fieldClass{};
    // 같은 후보에 배치가 더한 조건이다(InspectorLayoutBuilder::FilterFieldClasses — 없으면 null).
    SharedPtr<Delegate<bool(const TypeLease&)>> classFilter{};
    // 배치가 좁힌 에셋 참조의 형이다(InspectorLayoutBuilder::RestrictFieldAsset — 규칙이 같다).
    TypeId fieldAsset{};
    // 원소 행의 번호다(아니면 InspectorNoElement).
    uint32 element = InspectorNoElement;
    // Container: 지을 때 본 원소 수(countKnown — 모든 대상이 같은 수였음), More: 남은 원소 수.
    uint32 count = 0;
    bool countKnown = false;
    // Optional·Instanced 마디의 지을 때 모양이다(다시 읽기가 견준다 — 29장 ST6b3c 세부 3·4).
    InspectorShape shape{};
    // 원문 이름 글자다(묶음 찾기·편집 Transaction 제목·구획 이름·struct 글자 복사의 성분 이름 —
    // 표시는 nameText). 남은 원소 수 행은 비어 있다.
    String displayName;
    String persistId;
    // Key 마디(Set 원소)의 키 글자다(값 칸 — 지을 때 읽은 키).
    String keyText;
    StringView internalName{};
    // 격자에 넘기는 이름·툴팁 Text다(짓기가 마디를 만들 때 한 번 — Describe마다 만들지 않는다,
    // Docs/Design/Localization 6.2절 "LZ5a3 구현 규칙" LZ5a3b1): 필드는 메타데이터 Text, 범주·
    // 묶음은 CategoryText(범주 없는 필드의 범주는 TypeDisplayName), 객체 구획 행은 레이아웃 Loc,
    // 원소·키 행은 값 Text, 남은 원소 수 행은 복수 서식. 툴팁이 없으면 빈 Text다.
    Text nameText{};
    Text toolTipText{};
    bool advanced = false;
    bool readOnly = false;
    // 행 hook 상태다(InspectorEditGate — ReadValues가 채운다, 31장 세부 14 c1): hook이 읽기
    // 전용이라 함, 툴팁 끝 안내(첫 대상의 것).
    bool gateReadOnly = false;
    // gateReadOnly여도 기본값으로 되돌릴 수 있는지다(막은 대상이 모두 허락할 때).
    bool gateAllowsReset = true;
    Text gateNote{};
    // 대상 하나라도 타입의 CanEdit가 사용자 편집을 거부했는지다(29장 ST6d14 — ReadValues가
    // 채운다).
    bool typeLocked = false;
    // 배치가 준 툴팁 안내와 체크 상자다(SetFieldNote·SetFieldToggle — 최상위 필드 마디만).
    // layoutState는 마지막으로 읽은 상자의 상태다.
    Text layoutNote{};
    SharedPtr<InspectorFieldToggle> layoutToggle{};
    ui::CheckState layoutState = ui::CheckState::Checked;
    // 배치가 준 후보다(SetFieldOptions — struct 멤버 필드 마디까지).
    SharedPtr<InspectorFieldOptions> layoutOptions{};
    // 자기나 위 마디의 그 상자가 Unchecked인지다(ReadValues가 채운다).
    bool toggledOff = false;
    // 인라인 토글 bool이다(29장 ST6c1 세부 5 — 토글 행이면 그 필드, 아니면 null). toggleWhenTrue는
    // 그 bool이 참일 때 EnableIf 값이다(거짓일 때는 반대).
    const FieldSchema* toggle = nullptr;
    bool toggleWhenTrue = true;
    // 읽기 상태다(InspectorSource::ReadValues가 채운다): 대상마다 값이 다름, 읽지 못한 대상이 있음.
    bool undetermined = false;
    bool unreadable = false;
    // 편집 조건이다(ReadValues — 세부 4): 자기 EnableIf(없음·평가 실패는 True, 필드 마디만), 꺼짐은
    // 자기 조건 False이거나 부모 마디 꺼짐.
    EditConditionResult condition = EditConditionResult::True;
    bool conditionOff = false;
    // 검색용 값 글자다(ReadValues — 세부 7, 값 행이 아니거나 미정·읽기 실패면 빈 글자).
    String valueText;
    // PropertyBag 값 행의 서술 수다(ReadValues — 리플렉션 B9n4b, 대상마다 같을 때만 뜻이 있다).
    uint32 bagCount = 0;
    // 기본값이다(29장 ST6c2 세부 4): resettable은 저장 차이 단위 행(짓기 뒤 MarkResettable),
    // differs는 대상 하나라도 노드 기준과 다름(ReadValues).
    bool resettable = false;
    bool differs = false;
    // 대상 묶음 번호다(29장 ST6d 세부 3 — 0은 원본 대상, 1부터는 객체 구획 묶음, 자식은 부모 것).
    // 경로는 그 묶음 객체 기준이다.
    uint32 group = 0;
    // 객체 필드 묶음의 머리 행이다(47장 CT2 — 한 범주에 컴포넌트가 둘 이상일 때의 Group 마디).
    // 같은 이름의 하위 범주 묶음과 섞이지 않게 한다.
    bool instanceGroup = false;
    // 객체 구획 행이다(Transaction 제목이 "Set {이름}"·"Reset {이름}" — 그 자식은 이 행 이름을
    // 쓴다).
    bool sectionRow = false;
    // 비율 행이다(29장 ST6d2c2 — 구획 행의 keepsRatio, 값 칸은 배율 칸이고 잠금이면 멤버 쓰기가
    // 대상마다 다른 멤버를 비율로 맞춘다).
    bool keepsRatio = false;
    // 사용자 정의 행·묶음의 원본 저장소 번호다(29장 ST6d4 — 아니면 InspectorNoCustom).
    uint32 custom = InspectorNoCustom;
    // 필드 경로 행의 원본 저장소 번호다(29장 ST6d7 — 보통 필드 마디지만 이름·활성·검색 글은 기록을
    // 따른다. 그 자식과 다른 마디는 InspectorNoCustom). 제자리에서 꾸민 필드·원소 행(ST6d25)이면
    // 그 기록 번호다.
    uint32 pathCustom = InspectorNoCustom;
    // 필드 경로 행이 Atomic struct 안의 멤버인지다(되돌리기 단위가 아니다 — 표에 그 struct 마디가
    // 없다).
    bool insideAtomic = false;
    // pathCustom이 제자리에서 꾸민 기록인지다(보통 행 그대로라 행을 찾을 때는 필드 행이다).
    bool editedInPlace = false;
    // 필드 경로 행(과 그 자식)의 읽기 상태다(ReadPathRows): rowOff는 배치의 enabled가 거짓,
    // pathStale은 경로가 지나는 배열의 원소 수가 지을 때와 달라 다시 짓기를 기다림.
    bool rowOff = false;
    bool pathStale = false;
    // 플랫폼별 값(PerPlatformFloat·Int32·Bool) 머리 행이다(29장 ST6d8): 경로는 그 struct의
    // defaultValue까지라 단일 값 행으로 읽고 쓰고(값 자리의 경로는 InspectorTable::FieldPathOf),
    // 덮어쓰기 행이 자식이다. platformMap은 덮어쓰기 Map 필드, platformNames는 지을 때의 대상별
    // 이름 목록 해시(0은 읽지 못함), platformUnreadable은 마지막 읽기에서 목록을 읽지 못했는지다.
    bool platformHeader = false;
    const FieldSchema* platformMap = nullptr;
    uint64 platformNames = 0;
    bool platformUnreadable = false;
    // 플랫폼 덮어쓰기 행이다(경로는 머리 struct의 perPlatform[이름]). platformPartial은 그 이름이
    // 일부 대상에만 있는지다 — 값은 읽지도 쓰지도 않고 지우기만 된다.
    bool platformOverride = false;
    bool platformPartial = false;
    // 범주 마디의 고급 펼침이다(29장 ST6d7 InspectorLayoutBuilder::SetShowAdvanced — 없으면 값
    // 없음).
    Optional<bool> showAdvanced{};
    // 범주 마디를 처음에 접는다(29장 ST6d13 InspectorLayoutBuilder::SetInitiallyCollapsed).
    bool initiallyCollapsed = false;
};

// 행이 편집을 막는지다: 필드 메타(DisplayOnly·ReadOnly — 지을 때), 행 hook(InspectorEditGate —
// 읽을 때, 31장 세부 14 c1), 타입의 CanEdit(읽을 때, 29장 ST6d14).
inline bool IsReadOnlyNode(const InspectorNode& node) noexcept {
    return node.readOnly || node.gateReadOnly || node.typeLocked;
}

// 행이 쓰기를 거절하는지다: 읽기 전용이거나 필드 경로 행이 꺼졌거나 다시 짓기를 기다린다(29장
// ST6d7), 일부 대상에만 있는 플랫폼 덮어쓰기다(ST6d8), 배치의 상자가 꺼졌다(ST6d14).
inline bool RefusesWrite(const InspectorNode& node) noexcept {
    return IsReadOnlyNode(node) || node.rowOff || node.pathStale || node.platformPartial ||
           node.toggledOff;
}

// 행이 기본값으로 되돌리기를 거절하는지다. 행 hook이 되돌리기만 허락한 행은 받는다.
inline bool RefusesReset(const InspectorNode& node) noexcept {
    return node.readOnly || (node.gateReadOnly && !node.gateAllowsReset) || node.typeLocked ||
           node.rowOff || node.pathStale || node.platformPartial || node.toggledOff;
}

// FieldValue로 읽고 쓰는 값 행인지다(Value, 모든 대상이 set인 안쪽 단일 값 Optional — 29장
// ST6b3c 세부 3). Instanced는 값 행이 아니다(통째 읽기·쓰기는 Unsupported — 형 콤보와 멤버 행).
inline bool IsValueNode(const InspectorNode& node) noexcept {
    if (node.kind == InspectorNodeKind::Value) {
        return true;
    }

    return node.kind == InspectorNodeKind::Optional && node.value.kind != ValueKind::Struct &&
           node.shape.state == InspectorShapeState::Same && node.shape.set;
}

// 멤버 행이 자식인 마디인지다(struct, 모든 대상이 set인 안쪽 값 struct Optional, 모든 대상이 같은
// 형으로 찬 InstancedStruct).
inline bool HasMemberNodes(const InspectorNode& node) noexcept {
    if (node.kind == InspectorNodeKind::Struct) {
        return true;
    }

    const bool same = node.shape.state == InspectorShapeState::Same && node.shape.set;
    if (node.kind == InspectorNodeKind::Instanced) {
        return same;
    }

    return node.kind == InspectorNodeKind::Optional && node.value.kind == ValueKind::Struct && same;
}

// 자기 마디가 없는 InstancedStruct 자리 하나의 지을 때 모양이다(FlattenStruct 필드 — RocksStrata
// 31장 ST5g2, 필드 경로 행이 지나는 필드 — 29장 ST6d9). 다시 읽기가 이 기록으로 형 바뀜을 본다.
// 경로는 표의 단계·키 저장소 안 범위다.
struct InspectorFlatShape {
    uint32 group = 0;
    uint32 pathStart = 0;
    uint32 pathCount = 0;
    uint32 keyStart = 0;
    uint32 keyCount = 0;
    InspectorShape shape{};
};

// 필드 경로 행 하나가 지나는 배열 하나다(29장 ST6d7): custom은 그 행의 기록 번호, 경로는 배열
// 필드까지(표 단계 저장소 안 범위 — 키 단계는 없다), counts는 지을 때의 대상별 원소 수 해시다.
// 번호가 없어 행을 만들지 못한 배열도 남긴다(원소가 생기면 다시 짓는다).
struct InspectorPathArray {
    uint32 custom = InspectorNoCustom;
    uint32 group = 0;
    uint32 pathStart = 0;
    uint32 pathCount = 0;
    uint64 counts = 0;
    // 마지막 읽기에서 원소 수가 지을 때와 달랐는지다.
    bool changed = false;
};

// 원본이 쥐는 마디 표다: 마디, 루트 마디 번호(표시 순서), 경로 단계·경로 키 저장소, 키 → 마디 번호.
// 경로 키는 키마다 자기 wire 버퍼(keyWires — 바깥 배열이 자라도 안쪽 버퍼는 옮겨질 뿐 주소가
// 그대로라 keys의 wire 뷰가 유효하다)와 마디별 PathKey 복사(keys)다(29장 ST6b3b 세부 4).
// leases는 InstancedStruct에 담긴 struct lease다(그 멤버 마디의 field·이름이 가리키는 스키마를
// 지킨다 — 마디보다 늦게 소멸하도록 먼저 둔다, 세부 4).
struct InspectorTable {
    explicit InspectorTable(Allocator& allocator) noexcept
        : leases(allocator), nodes(allocator), roots(allocator), steps(allocator),
          keyWires(allocator), keys(allocator), index(allocator), flatShapes(allocator),
          pathArrays(allocator) {
    }

    void Clear() noexcept {
        pathArrays.Clear();
        flatShapes.Clear();
        nodes.Clear();
        roots.Clear();
        steps.Clear();
        keys.Clear();
        keyWires.Clear();
        index.Clear();
        leases.Clear();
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
        return PropertyPath{Span<const PathStep>(steps.Data() + node.pathStart, node.pathCount),
                            Span<const PathKey>(keys.Data() + node.keyStart, node.keyCount)};
    }

    // node가 보이는 필드·원소 값의 경로다: 플랫폼별 값 행(29장 ST6d8 — 머리·덮어쓰기)은 그 struct
    // 값까지(끝 단계와 덮어쓰기의 키를 뗀다), 다른 행은 PathOf와 같다. 기본값 비교·되돌리기·행
    // hook·모양·컨테이너 명령·편집 조건처럼 필드 하나를 단위로 보는 곳이 쓴다.
    PropertyPath FieldPathOf(const InspectorNode& node) const noexcept {
        const PropertyPath path = PathOf(node);
        if (!node.platformHeader && !node.platformOverride) {
            return path;
        }

        const usize keys = path.keys.Size() - (node.platformOverride ? 1 : 0);
        return PropertyPath{Span<const PathStep>(path.steps.Data(), path.steps.Size() - 1),
                            Span<const PathKey>(path.keys.Data(), keys)};
    }

    PropertyPath PathOf(const InspectorFlatShape& flat) const noexcept {
        return PropertyPath{Span<const PathStep>(steps.Data() + flat.pathStart, flat.pathCount),
                            Span<const PathKey>(keys.Data() + flat.keyStart, flat.keyCount)};
    }

    PropertyPath PathOf(const InspectorPathArray& array) const noexcept {
        return PropertyPath{Span<const PathStep>(steps.Data() + array.pathStart, array.pathCount),
                            Span<const PathKey>()};
    }

    // node 경로의 마지막 키다(Set·Map 원소 — 키가 없으면 빈 키).
    PathKey LastKey(const InspectorNode& node) const noexcept {
        return node.keyCount != 0 ? keys[node.keyStart + node.keyCount - 1] : PathKey{};
    }

    Array<TypeLease> leases;
    Array<InspectorNode> nodes;
    Array<uint32> roots;
    Array<PathStep> steps;
    Array<Array<uint8>> keyWires;
    Array<PathKey> keys;
    HashMap<uint64, uint32> index;
    Array<InspectorFlatShape> flatShapes;
    Array<InspectorPathArray> pathArrays;
};

} // namespace rocks::editor
