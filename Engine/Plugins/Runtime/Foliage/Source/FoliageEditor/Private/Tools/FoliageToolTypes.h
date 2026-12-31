#pragma once

#include "FoliageToolType.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

namespace rocks {

class FoliageTypeActor;
class FoliageTypeSources;
struct FoliageTypeSource;
class World;

// 식생 모드가 다루는 타입의 목록이다(Docs/Design/Foliage 11.7절). 타입마다 놓는 규칙과 크기를
// 읽는다. 메시와 Actor를 읽는 데 여러 프레임이 걸리므로 Tick마다 Update를 부른다.
//
// 사용 예:
//   FoliageToolTypes types(world, sources);
//   if (auto listed = types.Refresh(); !listed) { return listed; }
//   ...                                  // Tick마다
//   types.Update();
//   Array<const FoliagePaintType*> ready(FoliageAllocator());
//   auto added = types.AppendReady(ready, FoliageToolTypes::Which::Enabled);
//
// 수명: world와 sources를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliageToolTypes {
public:
    enum class Which : uint8 {
        All,
        Enabled
    };

    FoliageToolTypes(World& world, FoliageTypeSources& sources) noexcept;

    FoliageToolTypes(const FoliageToolTypes&) = delete;
    FoliageToolTypes& operator=(const FoliageToolTypes&) = delete;

    // World에 놓인 식생의 타입을 목록에 더한다. 이미 있는 것은 그대로 둔다. 오류: 할당 실패.
    Result<void> Refresh() noexcept;

    // type을 목록에 더하고 켠다. 이미 있으면 아무것도 하지 않는다. 오류: 빈 참조 InvalidArgument,
    // 할당 실패.
    Result<void> Add(const SoftObjectRef<FoliageType>& type) noexcept;

    usize Count() const noexcept {
        return types_.Size();
    }

    const FoliageToolType& At(usize index) const noexcept {
        return *types_[index];
    }

    // 없으면 null이다.
    const FoliageToolType* Find(const AssetId& type) const noexcept;

    // 모르는 타입이면 거짓이다.
    bool SetEnabled(const AssetId& type, bool isEnabled) noexcept;

    bool HasEnabled() const noexcept;

    // 다음 Update가 값을 모두 다시 읽게 한다. 새로 읽을 때까지 앞의 값을 쓴다. 획을 시작할 때마다
    // 불러 그사이 고친 에셋을 따른다.
    void Reread() noexcept;

    // 읽어야 하는 타입을 읽는다. 아직 준비되지 않은 것은 다음에 다시 한다. 읽지 못한 타입은
    // Warning을 까닭마다 한 번 남긴다.
    void Update() noexcept;

    // 다음 Update가 할 일이 있는지다.
    bool IsWaiting() const noexcept;

    // 값을 읽어 둔 타입을 목록의 차례로 out 뒤에 붙인다. 포인터는 다음 Update까지 유효하다. 오류:
    // 할당 실패.
    Result<void> AppendReady(Array<const FoliagePaintType*>& out, Which which) const noexcept;

    // 켜진 타입의 하나씩 놓을 때의 radius 가운데 가장 큰 것(cm)이다.
    double LargestSingleRadius() const noexcept;

private:
    Result<void> Read(FoliageToolType& entry) noexcept;
    Result<void> ReadMesh(FoliageToolType& entry, const FoliageTypeSource& source) noexcept;
    Result<void> ReadActor(FoliageToolType& entry, const FoliageTypeSource& source) noexcept;
    // 쿠킹한 판을 요청한다. 이미 했으면 그 요청이 실패했는지 답한다.
    Result<void> Load(FoliageToolType& entry) noexcept;

    World& world_;
    FoliageTypeSources& sources_;
    // 주소가 바뀌지 않게 하나씩 둔다.
    Array<UniquePtr<FoliageToolType>> types_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
