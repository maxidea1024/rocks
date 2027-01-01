#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// 열어 둔 편집하는 에셋이다. asset은 registry의 FoliageType이다.
struct FoliageOpenType {
    ObjectRegistry* registry = nullptr;
    ObjectHandle asset;
};

// 식생 타입의 편집하는 판을 여는 곳이다(Docs/Design/Foliage 11.7절). 놓는 규칙은 편집 전용이라
// 쿠킹한 판에 없다. 편집기는 FoliagePackageTypeOpener를, 시험은 만든 객체를 준다.
//
// 스레드: 게임 스레드 전용이다.
class FoliageTypeOpener {
public:
    virtual ~FoliageTypeOpener() = default;

    // type의 편집하는 판이다. 이미 열렸으면 그것이다. 다음에 에셋을 닫을 때까지 유효하므로 쥐지
    // 않고 쓸 때마다 부른다. 오류: 없는 에셋 NotFound, 여는 쪽의 오류.
    virtual Result<FoliageOpenType> Open(const AssetId& type) noexcept = 0;
};

// source의 객체를 Type으로 빌려 read를 부른다. read의 결과(Result<void>)를 그대로 준다. Type의
// 생성 헤더가 있어야 한다. 오류: 다른 타입 TypeMismatch, 그사이 닫힌 에셋(Registry의 오류).
//
// 사용 예:
//   auto read = WithOpenFoliageType<FoliageTypeActor>(source, [&](const FoliageTypeActor& type) {
//       actorClass = type.actorClass;
//       return Result<void>::Success();
//   });
template <class Type, class Read>
Result<void> WithOpenFoliageType(const FoliageOpenType& source, Read&& read) noexcept {
    ObjectRegistry& registry = *source.registry;
    auto pointer = registry.Resolve<Type>(registry.OwnerAccess(), source.asset);
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    auto borrowed = pointer.Value().Get();
    return borrowed ? read(*borrowed.Value()) : Result<void>::Failure(borrowed.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
