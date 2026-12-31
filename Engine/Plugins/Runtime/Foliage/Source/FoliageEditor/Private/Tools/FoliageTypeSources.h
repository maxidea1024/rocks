#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;

// 열어 둔 편집하는 에셋이다. asset은 registry의 FoliageType이다.
struct FoliageTypeSource {
    ObjectRegistry* registry = nullptr;
    ObjectHandle asset;
};

// 식생 타입의 편집하는 판을 여는 곳이다(Docs/Design/Foliage 11.7절). 놓는 규칙은 편집 전용이라
// 쿠킹한 판에 없다. 편집기는 FoliagePackageTypeSources를, 시험은 만든 객체를 준다.
//
// 스레드: 게임 스레드 전용이다.
class FoliageTypeSources {
public:
    virtual ~FoliageTypeSources() = default;

    // type의 편집하는 판이다. 이미 열렸으면 그것이다. 다음에 에셋을 닫을 때까지 유효하므로 쥐지
    // 않고 쓸 때마다 부른다. 오류: 없는 에셋 NotFound, 여는 쪽의 오류.
    virtual Result<FoliageTypeSource> Open(const AssetId& type) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
