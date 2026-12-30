#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <Meta/TypeSchema.h>
#include <Object/ClassRef.h>

// 아직 등록되지 않았지만 World를 열 때 등록될 클래스를 미리 찾는 엔진 계약이다(Docs/Design/
// ScriptRuntime/54-EI11.ko.md 54.8절 11c-D4). 스크립트 클래스는 첫 World에 묶일 때 등록되는데,
// 설정의 기본 GameDirector는 그보다 앞인 엔진 시작 때 이름을 확인한다. 스크립트 프로그램을 가진
// EngineSubsystem(ScriptGameSubsystem)이 내놓고, 없으면 등록된 클래스만 있는 것이다.
namespace rocks {

// EngineSubsystem이 OuterObjectKeys로 내놓는 계약이다. 게임 스레드에서 부른다.
//
// 사용 예:
//   auto type = ParseClassReferenceText(types, text, base, &why);
//   if (!type && why == ClassReferenceTextFailure::UnknownClass) {
//       auto* source = static_cast<PendingClassSource*>(
//           engine.FindOuterObject(SubsystemKeyOf<PendingClassSource>()));
//       if (source != nullptr) { type = source->FindPendingClass(text, base, why); }
//   }
class ROCKS_ENGINE_API PendingClassSource {
public:
    // text(도구 이름 또는 TypeId 텍스트 — ParseClassReferenceText와 같은 규칙)가 가리키는 클래스의
    // TypeId다. base 자신이거나 파생이어야 한다(base는 등록된 클래스). 돌려준 타입은 World가 묶일
    // 때까지 TypeRegistry에 없다. 오류(why에 종류): 그런 클래스가 없음 NotFound(UnknownClass),
    // base 밖 InvalidArgument(NotDerived), 그 밖 조회 오류와 할당 실패는 그대로(why는 None).
    virtual Result<TypeId> FindPendingClass(StringView text, TypeId base,
                                            ClassReferenceTextFailure& why) const noexcept = 0;

protected:
    PendingClassSource() noexcept = default;
    ~PendingClassSource() = default;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PendingClassSource, ROCKS_ENGINE_API)
