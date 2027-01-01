#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/AssetManager.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <FoliageTools/Actors/FoliageActorProbe.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

class FoliageTypeOpener;
struct FoliageOpenType;
class World;

// 식생 타입 하나의 놓는 규칙과 크기를 읽는다(Docs/Design/Foliage 11.7절, 13.8절). 메시 타입은
// 쿠킹한 판을 요청하고, 액터 타입은 보이지 않는 Actor를 하나 만들어 잰다. 그래서 여러 프레임이
// 걸린다. 칠하기 도구와 절차 배치가 함께 쓴다.
//
// 사용 예(프레임마다):
//   auto paint = reader.Read(world, opener, type);
//   if (!paint && paint.Error() == ErrorCode::NotReady) { return; } // 다음 프레임에 다시
//
// 수명: 메시와 재는 Actor를 이 객체가 붙잡는다. 타입마다 하나씩 둔다. 스레드: World의 게임 스레드
// 전용이다.
class FoliagePaintReader {
public:
    // type의 지금 값이다. 저장하지 않은 값도 읽는다. 늘 같은 world와 type으로 부른다. 오류: 아직
    // 읽는 중 NotReady, opener의 오류, 에셋을 읽지 못함, FoliageActorProbe와
    // FoliagePaintType::Capture의 오류.
    Result<FoliagePaintType> Read(World& world, FoliageTypeOpener& opener,
                                  const SoftObjectRef<FoliageType>& type) noexcept;

    // 마지막에 읽은 것이 액터를 놓는 타입(FoliageTypeActor)인지다. 한 번도 읽지 못했으면 거짓이다.
    bool IsActor() const noexcept {
        return isActor_;
    }

    // 앞에 실패한 요청을 다음 Read가 다시 하게 한다. 그사이 저장했을 수 있다.
    void Retry() noexcept;

private:
    // 쿠킹한 판을 읽는 요청의 끝이다. 요청보다 오래 살 수 있어 나눠 쥔다.
    struct LoadEnd {
        // 끝날 때까지 NotReady다.
        ErrorCode failure = ErrorCode::NotReady;
    };

    // 메시 타입이면 TypeMismatch다.
    Result<FoliagePaintType> ReadActor(World& world, const FoliageOpenType& source,
                                       const SoftObjectRef<FoliageType>& type) noexcept;
    Result<FoliagePaintType> ReadMesh(World& world, const FoliageOpenType& source,
                                      const SoftObjectRef<FoliageType>& type) noexcept;
    // 쿠킹한 판을 요청한다. 이미 했으면 그 요청의 끝을 답한다.
    Result<void> Load(World& world, const AssetId& type) noexcept;

    bool isActor_ = false;
    // 메시 타입의 쿠킹한 판을 메모리에 붙잡는다.
    LoadTicket ticket_;
    SharedPtr<LoadEnd> loadEnd_;
    // 액터 타입의 크기를 재는 Actor와 그 클래스다.
    UniquePtr<FoliageActorProbe> probe_;
    TypeId probedClass_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
