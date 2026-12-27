// 선의 중간에 닿은 끝점이다(Docs/Design/DynamicMesh 3.5절 2단계).
#include "PolygonMath.h"
#include "SliceContacts.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::detail {
namespace {

// 선의 시작에서 along만큼 간 자리에 닿은 끝점이다.
struct Contact {
    double along = 0.0;
    uint32 endpoint = 0;
};

class ContactFinder {
public:
    ContactFinder(Span<const Vec2d> endpoints, Array<uint32>& pieces) noexcept
        : endpoints_(endpoints), pieces_(pieces), byX_(pieces.GetAllocator()),
          contacts_(pieces.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        pieces_.Clear();
        if (auto reserved = pieces_.TryReserve(endpoints_.Size()); !reserved) {
            return reserved;
        }
        if (auto sorted = SortPlaces(); !sorted) {
            return sorted;
        }

        for (usize start = 0; start < endpoints_.Size(); start += 2) {
            if (auto found = FindContacts(static_cast<uint32>(start)); !found) {
                return found;
            }
            if (auto split = SplitEdge(static_cast<uint32>(start)); !split) {
                return split;
            }
        }

        return Result<void>::Success();
    }

private:
    // 서로 다른 자리의 끝점을 x의 차례로 놓는다.
    Result<void> SortPlaces() noexcept {
        Array<uint32> all(byX_.GetAllocator());
        if (auto resized = all.TryResize(endpoints_.Size()); !resized) {
            return resized;
        }
        for (usize index = 0; index < all.Size(); ++index) {
            all[index] = static_cast<uint32>(index);
        }

        const Span<const Vec2d> endpoints = endpoints_;
        algo::Sort(all.View(), [endpoints](uint32 a, uint32 b) noexcept {
            const Vec2d& left = endpoints[a];
            const Vec2d& right = endpoints[b];
            if (left.x != right.x) {
                return left.x < right.x;
            }
            return left.y != right.y ? left.y < right.y : a < b;
        });
        for (const uint32 endpoint : all) {
            if (!byX_.IsEmpty() && endpoints_[byX_.Last()] == endpoints_[endpoint]) {
                continue;
            }
            if (auto pushed = byX_.TryPushBack(endpoint); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> FindContacts(uint32 start) noexcept {
        contacts_.Clear();
        const Vec2d& from = endpoints_[start];
        const Vec2d& to = endpoints_[start + 1];
        const double length = (to - from).Length();
        if (length <= ContactTolerance * 2.0) {
            return Result<void>::Success();
        }

        const Vec2d direction = (to - from) / length;
        const double left = math::Min(from.x, to.x) - ContactTolerance;
        const double right = math::Max(from.x, to.x) + ContactTolerance;
        const double bottom = math::Min(from.y, to.y) - ContactTolerance;
        const double top = math::Max(from.y, to.y) + ContactTolerance;
        const Span<const Vec2d> endpoints = endpoints_;
        const usize first =
            algo::LowerBound(byX_.View(), left, [endpoints](uint32 place, double x) noexcept {
                return endpoints[place].x < x;
            });
        for (usize index = first; index < byX_.Size(); ++index) {
            const Vec2d& point = endpoints_[byX_[index]];
            if (point.x > right) {
                break;
            }
            if (point.y < bottom || point.y > top) {
                continue;
            }

            const double along = Dot(point - from, direction);
            if (along <= ContactTolerance || along >= length - ContactTolerance ||
                math::Abs(Cross(direction, point - from)) > ContactTolerance) {
                continue;
            }
            if (auto pushed = contacts_.TryPushBack(Contact{along, byX_[index]}); !pushed) {
                return pushed;
            }
        }

        algo::Sort(contacts_.View(), [](const Contact& a, const Contact& b) noexcept {
            return a.along != b.along ? a.along < b.along : a.endpoint < b.endpoint;
        });
        return Result<void>::Success();
    }

    Result<void> SplitEdge(uint32 start) noexcept {
        uint32 from = start;
        for (const Contact& contact : contacts_) {
            if (auto added = AddPiece(from, contact.endpoint); !added) {
                return added;
            }
            from = contact.endpoint;
        }

        return AddPiece(from, start + 1);
    }

    Result<void> AddPiece(uint32 from, uint32 to) noexcept {
        const uint32 piece[] = {from, to};
        return pieces_.TryAppend(Span<const uint32>(piece));
    }

    Span<const Vec2d> endpoints_;
    Array<uint32>& pieces_;
    Array<uint32> byX_;
    Array<Contact> contacts_;
};

} // namespace

Result<void> SplitAtContacts(Span<const Vec2d> endpoints, Array<uint32>& pieces) noexcept {
    return ContactFinder(endpoints, pieces).Run();
}

} // namespace rocks::detail
