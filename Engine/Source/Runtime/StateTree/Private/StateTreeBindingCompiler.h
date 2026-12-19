#pragma once

#include "StateTreeCompilerInternal.h"
#include "StateTreeCopyRules.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/ValueLocation.h>
#include <StateTree/StateTreeBindingSegment.h>
#include <StateTree/StateTreePropertyCopy.h>

namespace rocks {

// StateTree 컴파일 8a단계, property binding이다(UE StateTreePropertyBindingCompiler·
// GetAndValidateBindings — Docs/Design/StateTree 7.4–7.7절). StateTreeCompiler::Compile이 id 검사
// 뒤 스택에 하나 만들어 Compile을 한 번 부른다. 컴파일러·template·실행 노드의 friend다.
//
// 대상 노드 번호 순으로 그 노드의 binding을 풀고(소스 접근 규칙·경로·호환·출력 판정), 용도 검사
// (Input 필수·Context 자동 binding)를 한 뒤 입력·출력 복사 묶음을 template에 붙인다.
//
// 오류 규칙은 컴파일러와 같다: 데이터 오류는 로그하고 Fail로 첫 코드를 기억한 뒤 이어 가고(Compile
// 끝이 실패로 바꾼다), 할당 실패만 Failure로 돌려준다.
class StateTreeBindingCompiler {
public:
    explicit StateTreeBindingCompiler(StateTreeCompiler& compiler) noexcept;

    Result<void> Compile() noexcept;

private:
    // 경로 한쪽(소스 또는 대상)을 푼 결과다. instanced는 경로 단계마다 InstancedStruct 단계의 담긴
    // 형식이다.
    struct Side {
        TypeLease root;
        ValueLocation location;
        PathStep steps[MaxPropertyPathSteps];
        TypeId instanced[MaxPropertyPathSteps];
        usize stepCount = 0;
        // 객체 소스(문맥 data 클래스·interface) 통째다.
        bool object = false;
    };

    // 묶음에 넣을 복사 하나다. 정렬 키는 sortKeys_의 [keyBegin, keyBegin + keyCount)이고 order는
    // 같은 키의 안정 순서다.
    struct PendingCopy {
        StateTreePropertyCopy copy;
        uint32 keyBegin = 0;
        uint32 keyCount = 0;
        uint32 order = 0;
    };

    // 대상 노드 하나의 binding 입력이다(에셋 binding 또는 문맥 자동 binding).
    struct BindingInput {
        Guid sourceId;
        Span<const StateTreeBindingSegment> sourceSegments;
        Span<const StateTreeBindingSegment> targetSegments;
    };

    // InstancedStruct 단계 형식을 경로 글자 만들기에 준다(FormatPropertyPath — 진단 전용).
    class InstancedTypes final : public PathInstancedTypeResolver {
    public:
        InstancedTypes(TypeRegistry& types, const TypeId* instanced, usize count) noexcept
            : types_(types), instanced_(instanced), count_(count) {
        }

        Result<void> InstancedType(PropertyPath prefix, TypeLease& out) noexcept override;

    private:
        TypeRegistry& types_;
        const TypeId* instanced_;
        usize count_;
    };

    // 노드 하나의 binding을 풀고 묶음을 붙인다. bindings는 그 노드를 대상으로 하는 에셋 binding
    // 번호다(에셋 순).
    Result<void> CompileNode(uint16 nodeIndex, Span<const uint32> bindings) noexcept;
    // binding 하나를 풀어 inputs·outputs에 더한다. 데이터 오류는 로그·Fail 뒤 성공이다.
    Result<void> CompileBinding(uint16 nodeIndex, const BindingInput& binding,
                                Array<PendingCopy>& inputs, Array<PendingCopy>& outputs) noexcept;
    // 소스 id를 문맥 data·노드로 찾아 root lease와 자리를 정한다(sourceNode는 노드 소스의 번호 —
    // 문맥이면 무효 값). 데이터 오류는 거짓이다.
    Result<bool> OpenSource(uint16 targetNode, const BindingInput& binding, Side& source,
                            StateTreeDataHandle& handle, String& sourceName,
                            uint16& sourceNode) noexcept;
    // 세그먼트를 Core 경로로 바꾸고 InstancedStruct 단계 형식을 채운다(value가 있으면 값에서 —
    // 7.6절 0). 데이터 오류는 거짓이다.
    bool ConvertPath(uint16 targetNode, Span<const StateTreeBindingSegment> segments,
                     const void* value, Side& side) noexcept;
    void FillInstancedFromValue(Side& side, const void* value) noexcept;
    // 경로를 푼다. 데이터 실패는 로그·Fail 뒤 거짓, 할당 실패만 Failure다.
    Result<bool> ResolveSide(uint16 targetNode, Side& side) noexcept;
    // Input 필수·Context 자동 binding이다(대상 instance 형식의 최상위 멤버 — 7.6절).
    Result<void> CheckUsage(uint16 nodeIndex, const TypeLease& instanceType,
                            Span<const uint32> bindings, Array<PendingCopy>& inputs,
                            Array<PendingCopy>& outputs) noexcept;
    Result<void> BindContext(uint16 nodeIndex, const FieldSchema& field, Array<PendingCopy>& inputs,
                             Array<PendingCopy>& outputs) noexcept;
    // 정렬해 template 복사 표에 붙이고 묶음 번호를 준다(빈 목록은 무효 번호).
    Result<void> AppendBatch(uint16 nodeIndex, Array<PendingCopy>& copies,
                             StateTreeIndex16& batch) noexcept;
    // 값 자리 단계를 template pool에 붙이고 끝 값을 채운다. 데이터 오류(pool 상한)는 거짓이다.
    Result<bool> AppendEnd(uint16 nodeIndex, Side& side, StateTreeCopyEnd& end) noexcept;
    Result<void> AppendSortKeys(Side& target, PendingCopy& pending) noexcept;

    // 소스 노드가 대상 노드보다 먼저 갱신되는지다(UE GetBindableStructs — 7.5절).
    bool IsVisible(uint16 sourceNode, uint16 targetNode) const noexcept;
    // 끝 값의 판정 형식이다(enum은 underlying을 연다).
    StateTreeCopyRules::EndType EndTypeOf(const Side& side) noexcept;
    ValueKind EnumUnderlying(TypeId type) noexcept;

    // 진단 글자다(할당이 실패하면 짧아진다).
    String PathText(const Side& side) noexcept;
    String SideText(StringView owner, const Side& side) noexcept;
    StringView NodeName(uint16 nodeIndex) const noexcept;
    void ReportTooManyCopies(uint16 nodeIndex) noexcept;

    StateTreeCompiler& compiler_;
    StateTreeTemplate& template_;
    TypeRegistry& types_;
    Allocator& allocator_;
    // 대상 경로 정렬 키다(멤버 스키마 순번 << 32 | 원소 index + 1 — 원소 아님은 0).
    Array<uint64> sortKeys_;
    uint32 nextOrder_ = 0;
    // "too many property copies"를 이미 알렸는지다(한 번만 알린다).
    bool copiesExceeded_ = false;
};

} // namespace rocks
