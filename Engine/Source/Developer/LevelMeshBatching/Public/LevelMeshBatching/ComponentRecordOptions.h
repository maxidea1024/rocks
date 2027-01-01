#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::mesh_batch {

// ComponentRecorder가 record에 남길 것을 정한다. 기본값은 메시 묶기의 규칙이다.
struct ComponentRecordOptions {
    // 원본의 값 대신 클래스 기본값을 적을 최상위 필드의 이름이다(C++ 이름이 아니라 도구가 보는
    // 이름). 결과에 뜻이 없는 값 때문에 묶음이 나뉘지 않게 한다. Open을 부르는 동안만 빌린다.
    Span<const StringView> resetFields{};
    // 참이면 다른 객체를 가리키는 값은 비우고 이벤트 바인딩은 보지 않는다. 거짓이면 그런 컴포넌트를
    // 묶지 않는다.
    bool dropsReferences = false;
};

} // namespace rocks::mesh_batch
