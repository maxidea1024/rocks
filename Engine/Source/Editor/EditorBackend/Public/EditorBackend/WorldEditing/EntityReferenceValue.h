#pragma once

#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 저장되는 객체 참조(SoftEntityId) 하나를 지금의 World에서 푼 결과다(ReadEntityReference).
struct EntityReferenceValue {
    // 가리키는 객체다. 비었거나 풀리지 않으면 null이다.
    ObjectHandle object{};
    // 값은 있지만 풀리지 않는다. 그 레벨이 로드되지 않았거나 객체를 지웠다.
    bool isMissing = false;

    bool operator==(const EntityReferenceValue&) const noexcept = default;
};

} // namespace rocks::editor
