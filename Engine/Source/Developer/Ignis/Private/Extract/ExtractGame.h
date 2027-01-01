#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::bake_extract {

// 창구의 일이 받는 것이다(ExtractGameLane). 추출 코드는 World와 패키지를 이것으로만 만진다. 빌린
// 객체와 handle은 일이 끝나기 전에 놓는다. 다음 일에서는 패키지가 닫혀 있을 수 있다(컴포넌트
// handle만 다음 일에서도 쓴다).
struct ExtractGame {
    World& world;
    EditorPackageSet& packages;
    // 이 일에서 패키지를 여는 데 든 시간이다(Open이 더한다).
    uint64 openNanoseconds = 0;

    // packages.Open과 같고, 걸린 시간을 적는다.
    Result<ObjectHandle> Open(AssetId asset) noexcept;
};

} // namespace rocks::bake_extract
