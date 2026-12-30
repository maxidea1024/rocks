#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTreeTemplate.h>
#include <Tags/Tag.h>

namespace rocks {

// StateTreeInstanceData가 가진 연결 에셋 바꾸기 항목이다(Docs/Design/StateTree 10.11절).
struct StateTreeLinkedOverrideEntry {
    tags::Tag stateTag;
    ObjectHandle asset;
    // 바꿀 값만 든 묶음이다.
    PropertyBag values;
    // parameters를 만든 template이다(아직 부르지 않았으면 비었다). 같은 에셋의 template을 바꿔
    // 넣으면 다시 만든다.
    SharedPtr<const StateTreeTemplate> templ;
    // templ의 기본값에 values를 얹은 전역 매개변수다. 부를 때마다 사본을 쓴다.
    PropertyBag parameters;
    // 매개변수에 binding이 있어 바꿀 수 없는 상태에 맞았음을 알렸다.
    bool boundStateReported = false;
};

} // namespace rocks
