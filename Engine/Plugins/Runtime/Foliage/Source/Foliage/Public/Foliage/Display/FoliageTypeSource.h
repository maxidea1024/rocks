#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 열려 있는 식생 타입 에셋을 답하는 쪽이다(Docs/Design/Foliage 11.10절). 편집기가 구현한다:
// 저장하지 않은 편집이 저장하기 전에 화면에 보인다.
//
// 사용 예(구현):
//   Result<bool> Read(const AssetId& type, const Visitor& visit) noexcept override {
//       const ObjectHandle open = FindOpenType(type);
//       if (open.IsNull()) {
//           return Result<bool>::Success(false);   // 저장된 에셋을 보인다
//       }
//
//       visit.Execute(registry_, registry_.OwnerAccess(), open);
//       return Result<bool>::Success(true);
//   }
//
// 스레드: World의 게임 스레드에서만 부른다.
class FoliageTypeSource {
public:
    // 타입 에셋(FoliageType)이 있는 Registry, 그 접근 권한, 에셋의 핸들이다.
    using Visitor = Delegate<void(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle)>;

    virtual ~FoliageTypeSource() = default;

    // type이 열려 있으면 visit를 한 번 부르고 참을 준다. 열려 있지 않으면 부르지 않고 거짓이다.
    // 새로 열지 않는다. 오류: 열려 있지만 에셋을 찾지 못함. 그때는 visit를 부르지 않는다.
    virtual Result<bool> Read(const AssetId& type, const Visitor& visit) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
