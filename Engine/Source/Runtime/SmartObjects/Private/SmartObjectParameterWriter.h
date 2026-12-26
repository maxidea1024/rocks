#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/DetachedPath.h>
#include <Object/PropertyBag.h>
#include <Object/ValueLocation.h>
#include <PropertyBinding/PropertyBindingPath.h>
#include <SmartObjects/SmartObjectDefinitionIssue.h>

namespace rocks {

class ConstructionContext;
struct ObjectAccessContext;
class ObjectRegistry;
struct SmartObjectParameterBinding;
class TypeLease;

// 아직 공개하지 않은 정의 사본에 매개변수 값을 쓴다(Docs/Design/SmartObject 7.3절).
//
// 사용 예:
//   SmartObjectParameterWriter writer(registry, access, transaction, parameters, allocator);
//   auto written = writer.Write(binding, target, targetType);
//   if (written && !written.Value().written) { /* written.Value().issue를 알린다 */ }
class SmartObjectParameterWriter {
public:
    using IssueKind = SmartObjectDefinitionIssue::Kind;

    // 쓰지 못했으면 issue가 까닭이다.
    struct Outcome {
        bool written = false;
        IssueKind issue = IssueKind::InvalidBindingPath;
    };

    // parameters는 이 객체보다 오래 살아야 한다.
    SmartObjectParameterWriter(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ConstructionContext& transaction, const PropertyBag& parameters,
                               Allocator& allocator) noexcept
        : registry_(registry), access_(access), transaction_(transaction), parameters_(parameters),
          allocator_(allocator) {
    }

    // binding의 값을 target(형식 targetType)에 쓴다. 오류: 할당 실패처럼 데이터의 잘못이 아닌 것.
    Result<Outcome> Write(const SmartObjectParameterBinding& binding, ObjectHandle target,
                          const TypeLease& targetType) noexcept;

private:
    // 경로 한쪽과 그 값이다.
    struct End {
        PropertyBindingPath path;
        ValueLocation location;
        void* value = nullptr;
        // value가 bit를 담은 struct가 아니라 bool 하나인지다(bit 필드 하나를 꺼낸 상자).
        bool boxedBit = false;
    };

    static Result<Outcome> Rejected(IssueKind issue) noexcept;
    // 데이터의 잘못이면 issue, 아니면 실패다. 예: 메모리 부족.
    static Result<Outcome> Reject(IssueKind issue, ErrorCode error) noexcept;

    Result<Outcome> OpenSource(const SmartObjectParameterBinding& binding, End& source) noexcept;
    // 대상 필드를 상자에 꺼내고 끝 값의 자리를 찾는다. unitSteps는 상자에 든 경로의 길이다.
    Result<Outcome> OpenTarget(const SmartObjectParameterBinding& binding, ObjectHandle object,
                               const TypeLease& type, End& target, DetachedValue& box,
                               usize& unitSteps) noexcept;
    Result<Outcome> CopyValue(End& source, End& target) noexcept;

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ConstructionContext& transaction_;
    const PropertyBag& parameters_;
    Allocator& allocator_;
};

} // namespace rocks
