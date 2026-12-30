#pragma once

#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/PropertyBag.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.h>

namespace rocks::reflection_fixture {

// 에셋 범위 경계 시험의 레코드다(Docs/Design/ScriptRuntime/47-EI10f.ko.md 33.13절 f-D2 —
// e10-D14). 에셋 범위 Registry에는 Sparks 객체가 없으므로 노드를 클래스 참조(node — Sparks 클래스
// TypeId)와 값 묶음(values — Sparks 필드 값)으로 저장하고, World 범위가 그 클래스의 객체를 만들어
// 값을 적용한다(UE BT 노드 템플릿 → instance 대응). 스크립트 노출은 없다.
ROCKS_CLASS()
class ScriptNodeSpec : public Object {
    ROCKS_GENERATED_BODY()

public:
    ROCKS_PROPERTY() ClassRef<ScriptObjectProbe> node;
    ROCKS_PROPERTY() PropertyBag values;
};

} // namespace rocks::reflection_fixture
