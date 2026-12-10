#pragma once

#include "InspectorNode.h"

#include <Core/Containers/HashSet.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorTargets.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

namespace rocks::editor {

// 리플렉션 격자 원본이다(Docs/Design/RocksStrata 29장 STD108·STD118 — UE SDetailsView의 원본 몫과
// IPropertyRowGenerator). 대상(InspectorTargets)을 받아 기준 타입(대상 타입들의 가장 깊은 공통
// 조상 — UE FObjectPropertyNode::SetBestBaseClass)의 노출 필드로 마디 표를 짓고(InspectorBuilder),
// 마디마다 모든 대상의 값을 읽어 같음·다름·읽기 실패를 둔다. Element 없이 쓸 수 있다(헤드리스 —
// 시험이 창 없이 행·읽기를 본다). 값 칸 공장(MakeValueElement)·쓰기·다시 읽기 연결은 ST6b2가
// 더한다. 소유 스레드(문서 스레드) 전용이고, 대상 문서보다 오래 살지 않는다.
//
// 사용 예:
//   InspectorSource source(allocator);
//   const ObjectHandle selected[] = {component};
//   if (auto set = source.SetTargets({.document = &document, .objects = selected}); set) {
//       for (uint32 index = 0; index < source.RootCount(); ++index) { ... }
//   }
class InspectorSource final : public ui::PropertyGridSource {
public:
    explicit InspectorSource(Allocator& allocator) noexcept;
    ~InspectorSource() override;

    InspectorSource(const InspectorSource&) = delete;
    InspectorSource& operator=(const InspectorSource&) = delete;

    // 대상을 바꾸고 표를 다시 지은 뒤 값을 읽는다(29.4절 1). 문서가 담지 않거나 타입을 얻지 못하는
    // handle은 빼고 Warning, InspectorMaxTargets를 넘는 대상은 버리고 Warning 한 번이다. 남은
    // 대상이 없으면 빈 원본이다. 마디가 InspectorMaxNodes에 이르면 자르고 Warning이다. 오류: 기준
    // 타입 조회·표 짓기 오류(원본은 빈 원본이 된다), 할당 실패.
    Result<void> SetTargets(const InspectorTargets& targets) noexcept;

    // 대상과 표를 비운다(빈 Inspector).
    void ClearTargets() noexcept;

    // 값 마디마다 모든 대상의 값을 다시 읽어 다름·읽기 실패를 고친다(표는 그대로 — STD113의 값
    // 몫). 읽기 실패는 한 번 읽기에 Warning 한 줄(첫 행·행 수 — 같은 첫 행·오류는 한 번만)이다.
    void ReadValues() noexcept;

    Span<const ObjectHandle> Targets() const noexcept {
        return targets_.View();
    }

    // 기준 타입이다(대상이 없으면 빈 lease — HasBaseType 거짓).
    bool HasBaseType() const noexcept;
    TypeId BaseType() const noexcept;

    // persistId가 같은 마디의 키다(없으면 0 — 시험·펼침 복원).
    uint64 FindKey(StringView persistId) const noexcept;

    // key 행의 값 연결이다(없는 키도 handle은 만든다 — IsValid가 거짓).
    FieldHandle Handle(uint64 key) noexcept {
        return FieldHandle(*this, key);
    }

    // FieldHandle의 몫이다(29장 STD109).
    const FieldSchema* FieldOf(uint64 key) const noexcept;
    Result<InspectorValueState> ReadField(uint64 key, FieldValue& out) const noexcept;

    // PropertyGridSource다(29.4절 — 범주 → 묶음 → 값·struct 마디).
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    bool Describe(uint64 key, ui::PropertyGridItem& out) const noexcept override;
    // 값 칸 공장은 ST6b2(값 칸 등록부)가 채운다. 지금은 Unsupported다.
    Result<SharedPtr<ui::Element>> MakeValueElement(const ui::PropertyGridItem& item,
                                                    Allocator& allocator) noexcept override;

private:
    ObjectRegistry& Registry() const noexcept;
    const ObjectAccessContext& Access() const noexcept;
    Result<void> AcceptTargets(const InspectorTargets& targets) noexcept;
    // 마디 하나를 대상마다 읽는다(첫 값은 out). 실패한 대상이 있으면 그 오류다.
    Result<InspectorValueState> ReadNode(const InspectorNode& node, FieldValue& out) const noexcept;
    void WarnReadFailure(const InspectorNode& node, ErrorCode error, uint32 rows) noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    Array<ObjectHandle> targets_;
    TypeLease base_;
    InspectorTable table_;
    // 읽기 실패 Warning을 한 번만 내려고 기억한 (첫 실패 행 키, 오류) 짝의 해시다.
    HashSet<uint64> warnedReads_;
};

} // namespace rocks::editor
