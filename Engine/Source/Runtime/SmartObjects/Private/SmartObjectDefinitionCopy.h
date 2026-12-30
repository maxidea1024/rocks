#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <SmartObjects/SmartObjectDefinitionIssue.h>

namespace rocks {

class ObjectGraphStage;
class ConstructionContext;
class Object;
struct ObjectAccessContext;
class ObjectRegistry;

// 매개변수 값을 넣은 정의의 임시 사본이다(Docs/Design/SmartObject 7.3절). 정의와 그 하위 객체를
// 같은 Registry의 새 패키지에 복제한다. 정의 밖을 가리키는 참조는 그대로다. 이 객체가 소멸하면
// 사본도 버린다.
//
// 사용 예:
//   SmartObjectDefinitionCopy copy(assets, access, allocator);
//   if (auto made = copy.Make(definition, parameters, issues); !made) { return made; }
//   /* issues가 비었으면 copy.Definition()으로 실행 사본을 만든다 */
class SmartObjectDefinitionCopy {
public:
    SmartObjectDefinitionCopy(ObjectRegistry& assets, const ObjectAccessContext& access,
                              Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator) {
    }

    ~SmartObjectDefinitionCopy();

    SmartObjectDefinitionCopy(const SmartObjectDefinitionCopy&) = delete;
    SmartObjectDefinitionCopy& operator=(const SmartObjectDefinitionCopy&) = delete;

    // source를 복제하고 parameters의 값을 binding 순서대로 넣는다. 잘못된 binding은 건너뛰고
    // issues에 더한다. 한 번만 부른다. 오류: 정의를 복제하지 못함, 할당 실패.
    Result<void> Make(ObjectHandle source, const PropertyBag& parameters,
                      Array<SmartObjectDefinitionIssue>& issues) noexcept;

    // 복제한 정의다. Make가 성공하기 전에는 빈 값이다.
    ObjectHandle Definition() const noexcept {
        return definition_;
    }

private:
    Result<void> ApplyBindings(ConstructionContext& transaction, const ObjectGraphStage& stage,
                               const PropertyBag& parameters,
                               Array<SmartObjectDefinitionIssue>& issues) noexcept;

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    RootRef<Object> package_;
    ObjectHandle definition_;
};

} // namespace rocks
