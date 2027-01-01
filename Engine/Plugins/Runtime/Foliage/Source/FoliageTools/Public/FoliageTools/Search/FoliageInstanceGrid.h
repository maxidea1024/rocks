#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

// 자리와 번호를 위에서 본 정사각형으로 나눠 담아, 상자 하나에 든 것을 빨리 찾는다(Docs/Design/
// Foliage 9.6절 — UE FFoliageInstanceHash). 높이로는 나누지 않는다.
//
// 사용 예:
//   FoliageInstanceGrid grid;
//   auto added = grid.Add(instance.id, instance.position);
//   grid.VisitInBox(low, high, [&](uint32 id, const Vector3<float>& position) noexcept {
//       return true; // 거짓이면 그만 찾는다
//   });
//
// 스레드: 바꾸지 않는 동안은 여러 스레드에서 함께 찾을 수 있다.
class ROCKS_FOLIAGETOOLS_API FoliageInstanceGrid {
public:
    // 정사각형 한 변(cm)이다.
    static constexpr double SquareSize = 128.0;

    FoliageInstanceGrid() noexcept;

    FoliageInstanceGrid(FoliageInstanceGrid&&) noexcept = default;
    FoliageInstanceGrid& operator=(FoliageInstanceGrid&&) noexcept = default;
    FoliageInstanceGrid(const FoliageInstanceGrid&) = delete;
    FoliageInstanceGrid& operator=(const FoliageInstanceGrid&) = delete;

    // 같은 번호를 두 번 넣지 않는다. 오류(그대로다): 할당 실패.
    Result<void> Add(uint32 id, const Vector3<float>& position) noexcept;

    // position은 넣을 때의 값이다. 없으면 거짓이다.
    bool Remove(uint32 id, const Vector3<float>& position) noexcept;

    void Clear() noexcept;

    usize Count() const noexcept {
        return count_;
    }

    // 자리가 low와 high 사이(양 끝 포함)인 것마다 visit(번호, 자리)를 부른다. visit이 거짓을 주면
    // 멈춘다. 끝까지 돌았으면 참이다. 차례는 정하지 않는다.
    template <class Visit>
    bool VisitInBox(const Vec3d& low, const Vec3d& high, Visit&& visit) const noexcept {
        const IntVec2 first = SquareAt(low.x, low.y);
        const IntVec2 last = SquareAt(high.x, high.y);
        const double squares = (static_cast<double>(last.x) - first.x + 1.0) *
                               (static_cast<double>(last.y) - first.y + 1.0);
        if (squares > static_cast<double>(heads_.Count())) {
            for (const auto& entry : heads_) {
                if (!VisitChain(entry.value, low, high, visit)) {
                    return false;
                }
            }

            return true;
        }

        for (int64 y = first.y; y <= last.y; ++y) {
            for (int64 x = first.x; x <= last.x; ++x) {
                const uint32* head =
                    heads_.Find(IntVec2(static_cast<int32>(x), static_cast<int32>(y)));
                if (head != nullptr && !VisitChain(*head, low, high, visit)) {
                    return false;
                }
            }
        }

        return true;
    }

private:
    static constexpr uint32 NoEntry = NumericLimits<uint32>::Max();

    struct Entry {
        Vector3<float> position{};
        uint32 id = 0;
        // 같은 정사각형의 다음 것이거나, 빈 자리면 다음 빈 자리다.
        uint32 next = NoEntry;
    };

    struct SquareHash {
        uint64 operator()(const IntVec2& square) const noexcept {
            return MixHash((static_cast<uint64>(static_cast<uint32>(square.x)) << 32) |
                           static_cast<uint32>(square.y));
        }
    };

    // int32를 넘는 자리는 끝의 정사각형에 모은다.
    static IntVec2 SquareAt(double x, double y) noexcept;

    template <class Visit>
    bool VisitChain(uint32 head, const Vec3d& low, const Vec3d& high, Visit& visit) const noexcept {
        for (uint32 index = head; index != NoEntry; index = entries_[index].next) {
            const Entry& entry = entries_[index];
            const Vec3d at(entry.position);
            const bool inside = at.x >= low.x && at.x <= high.x && at.y >= low.y &&
                                at.y <= high.y && at.z >= low.z && at.z <= high.z;
            if (inside && !visit(entry.id, entry.position)) {
                return false;
            }
        }

        return true;
    }

    Array<Entry> entries_;
    HashMap<IntVec2, uint32, SquareHash> heads_;
    uint32 free_ = NoEntry;
    usize count_ = 0;
};

} // namespace rocks
