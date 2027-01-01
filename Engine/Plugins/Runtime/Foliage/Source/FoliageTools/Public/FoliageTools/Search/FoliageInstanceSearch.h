#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Search/FoliageFoundInstance.h>
#include <FoliageTools/Search/FoliageInstanceGrid.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliageCellComponent;
class World;

// 자리로 놓은 식생을 찾는다(Docs/Design/Foliage 9.6절). 옮긴 칸, 크기가 다른 칸, 다른 레벨의 칸도
// 본다. 한 번 본 묶음의 자리를 기억하고 바뀐 묶음만 다시 읽으므로, 식생 모드가 켜진 동안 하나를
// 계속 쓴다.
//
// 먼저 Focus로 볼 종류와 범위를 정하고, 그 안을 여러 번 찾는다. 붓 한 번이 후보마다 수백 번 묻기
// 때문이다.
//
// 사용 예:
//   if (auto focused = search.Focus(grassType, brush.center, brush.radius + spacing); !focused) {
//       return focused;
//   }
//   Array<FoliageFoundInstance> found(FoliageAllocator());
//   auto collected = search.Collect(brush.center, brush.radius, found);
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageInstanceSearch {
public:
    explicit FoliageInstanceSearch(World& world) noexcept;
    ~FoliageInstanceSearch() noexcept;

    FoliageInstanceSearch(const FoliageInstanceSearch&) = delete;
    FoliageInstanceSearch& operator=(const FoliageInstanceSearch&) = delete;

    // type의 식생이 구(월드 cm)에 닿을 수 있는 묶음을 고른다. 다음 Focus까지 아래 둘이 이 묶음만
    // 본다. 오류(아무것도 고르지 않는다): World에 FoliageWorldSubsystem이 없으면 DependencyFailed,
    // 할당 실패.
    Result<void> Focus(const SoftObjectRef<FoliageType>& type, const Vec3d& center,
                       double radius) noexcept;

    // 구 안(경계 포함)의 식생을 out 뒤에 붙인다. 칸이 등록된 차례, 식생 번호 차례다. 구는 Focus의
    // 구 안이어야 한다. 오류: 할당 실패.
    Result<void> Collect(const Vec3d& center, double radius,
                         Array<FoliageFoundInstance>& out) const noexcept;

    // 구 안(경계 포함)에 except가 아닌 식생이 하나라도 있는지다. except가 null이면 모두 본다. 구는
    // Focus의 구 안이어야 한다.
    bool HasAny(const Vec3d& center, double radius,
                const HashSet<FoliageInstanceKey>* except = nullptr) const noexcept;

    // 묶음 하나를 바꾼 쪽이 바꾼 것만 알려, 묶음을 다시 읽지 않게 한다. 알리지 않아도 다음 Focus가
    // BlockRevision으로 바뀐 것을 안다. before와 after는 바꾸기 전과 뒤의 BlockRevision이고,
    // removed와 added는 칸 컴포넌트 공간의 값이다. 옮긴 식생은 둘 다에 넣는다.
    void NoteChange(ObjectHandle cell, uint32 block, uint64 before, uint64 after,
                    Span<const FoliageInstance> removed,
                    Span<const FoliageInstance> added) noexcept;

private:
    struct BlockKey {
        ObjectHandle cell;
        uint32 block = 0;

        bool operator==(const BlockKey&) const noexcept = default;
    };

    struct BlockKeyHash {
        uint64 operator()(const BlockKey& key) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(key.cell), key.block);
        }
    };

    // 묶음 하나의 기억이다. 범위만 먼저 구하고, 붓이 닿았을 때 grid를 채운다.
    struct Block {
        // 0이면 다시 읽어야 한다.
        uint64 revision = 0;
        bool isGridFilled = false;
        // 식생이 모두 든 상자(칸 컴포넌트 공간)다. 지워도 줄이지 않는다.
        Vec3d low{};
        Vec3d high{};
        FoliageInstanceGrid grid;
    };

    // Focus가 고른 묶음이다.
    struct Near {
        BlockKey key;
        const Block* block = nullptr;
        Mat4d toWorld;
        Mat4d toCell;
    };

    // 월드의 구를 감싸는 칸 공간의 상자다.
    struct CellBox {
        Vec3d low{};
        Vec3d high{};
    };

    static CellBox BoxOf(const Mat4d& toCell, const Vec3d& center, double radius) noexcept;
    Result<void> FocusCell(const FoliageCellComponent& cell, const SoftObjectRef<FoliageType>& type,
                           const Vec3d& center, double radius) noexcept;
    // 기억한 것을 cell의 지금 값에 맞춘다. 범위까지만 구한다.
    Result<Block*> FindBlock(const FoliageCellComponent& cell, uint32 block) noexcept;
    // 없어진 칸의 기억을 지운다.
    void ForgetGoneCells() noexcept;

    World* world_;
    HashMap<BlockKey, UniquePtr<Block>, BlockKeyHash> blocks_;
    Array<ObjectHandle> cells_;
    Array<Near> near_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
