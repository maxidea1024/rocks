#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// WriteMeshSource의 설정이다.
struct MeshWriteOptions {
    // 머티리얼 번호마다의 슬롯 이름이다. 정적 메시 빌드가 이 이름으로 에셋의 머티리얼 슬롯을
    // 찾는다. 메시가 쓰는 번호보다 적어도 되고, 그러면 나머지의 이름은 비어 있다. 많으면 쓰지 않는
    // 묶음도 만든다. 부르는 동안만 읽는다.
    Span<const StringView> materialSlotNames;
};

} // namespace rocks
