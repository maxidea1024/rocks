#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelCellSplit.h>
#include <World/WorldSettings.generated.h>

#include "LevelStripAccess.h"

namespace rocks {

namespace level_cell_split {

// 나누기 하나의 상태다.
class Splitter {
public:
    Splitter(Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
             ObjectHandle level, const LevelCellSplit& split, Array<RootRef<Level>>& cells) noexcept
        : registry_(registry), access_(access), level_(level), split_(split), cells_(cells),
          actors_(allocator), referrers_(allocator), referenceCells_(allocator),
          actorCells_(allocator) {
    }

    Result<void> Run() noexcept {
        if (auto read = ReadLevel(); !read) {
            return read;
        }

        if (auto checked = CheckActors(); !checked) {
            return checked;
        }

        // 옮기기 전에 행의 셀을 정한다(실패해도 level이 그대로이게).
        if (auto located = LocateReferences(); !located) {
            return located;
        }

        first_ = cells_.Size();
        if (auto created = CreateCells(); !created) {
            return created;
        }

        if (auto moved = MoveActors(); !moved) {
            return moved;
        }

        return MoveRecords();
    }

private:
    bool IsCellNumber(uint32 cell) const noexcept {
        return cell == LevelMainBodyCell || cell < split_.cellCount;
    }

    // level의 원소 목록을 읽고 split의 모양을 확인한다.
    Result<void> ReadLevel() noexcept {
        auto borrowed = registry_.Resolve<Level>(access_, level_);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        const Level& level = *owner.Value();
        if (level.IsAdopted() || split_.actorCells.Size() != level.Actors().Size() ||
            split_.placementCells.Size() != level.Placements().Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const uint32 cell : split_.placementCells) {
            if (!IsCellNumber(cell)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        script_ = level.LevelScriptActor();
        if (auto copied = actors_.TryAppend(level.Actors()); !copied) {
            return copied;
        }

        if (auto reserved = referrers_.TryReserve(level.ExpandedReferences().Size()); !reserved) {
            return reserved;
        }

        for (const LevelExpandedReference& row : level.ExpandedReferences()) {
            (void)referrers_.TryPushBack(row.referrer.Handle());
        }

        return Result<void>::Success();
    }

    // Actor마다 셀 번호를 확인하고 표에 둔다.
    Result<void> CheckActors() noexcept {
        for (usize index = 0; index < actors_.Size(); ++index) {
            const ObjectHandle actor = actors_[index];
            const uint32 cell = split_.actorCells[index];
            if (actor.IsNull() || cell == LevelMainBodyCell) {
                continue;
            }

            if (!IsCellNumber(cell) || actor == script_) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto type = registry_.AcquireType(access_, actor);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            if (type.Value().IsA(ObjectTypeIdOf<WorldSettings>())) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto inserted = actorCells_.Insert(actor, cell); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return Result<void>::Success();
    }

    // 행마다 참조하는 객체의 Actor가 가는 셀이다. Level 자신처럼 Actor 아래가 아니면 남는다.
    Result<void> LocateReferences() noexcept {
        if (auto reserved = referenceCells_.TryReserve(referrers_.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle referrer : referrers_) {
            uint32 cell = LevelMainBodyCell;
            for (ObjectHandle current = referrer; !current.IsNull();) {
                if (const uint32* found = actorCells_.Find(current)) {
                    cell = *found;
                    break;
                }

                auto outer = registry_.GetOuter(access_, current);
                if (!outer) {
                    return Result<void>::Failure(outer.Error());
                }

                current = outer.Value();
            }

            (void)referenceCells_.TryPushBack(cell);
        }

        return Result<void>::Success();
    }

    Result<void> CreateCells() noexcept {
        if (auto reserved = cells_.TryReserve(first_ + split_.cellCount); !reserved) {
            return reserved;
        }

        for (uint32 index = 0; index < split_.cellCount; ++index) {
            auto created = registry_.NewObject<Level>(access_, GeneratedType<Level>::Id());
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            (void)cells_.TryPushBack(Move(created.Value()));
        }

        return Result<void>::Success();
    }

    ObjectHandle Target(uint32 cell) const noexcept {
        return cell == LevelMainBodyCell ? level_ : cells_[first_ + cell].Handle();
    }

    Result<void> AddActor(ObjectHandle target, ObjectHandle actor) noexcept {
        auto borrowed = registry_.Resolve<Level>(access_, target);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        return registry_.AddReference(access_, target,
                                      detail::LevelStripAccess::Actors(*owner.Value()), actor);
    }

    // 셀 Actor를 먼저 새 Level에 넣고(강한 간선이 끊기지 않게) level의 목록을 다시 채운다. 하나씩
    // 빼면 큰 레벨에서 원소 수의 제곱으로 느려진다.
    Result<void> MoveActors() noexcept {
        for (usize index = 0; index < actors_.Size(); ++index) {
            const uint32 cell = split_.actorCells[index];
            if (actors_[index].IsNull() || cell == LevelMainBodyCell) {
                continue;
            }

            if (auto added = AddActor(Target(cell), actors_[index]); !added) {
                return added;
            }
        }

        auto borrowed = registry_.Resolve<Level>(access_, level_);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        ObjectRefArray<Actor>& kept = detail::LevelStripAccess::Actors(*owner.Value());
        if (auto cleared = registry_.ClearReferences(access_, level_, kept); !cleared) {
            return cleared;
        }

        for (usize index = 0; index < actors_.Size(); ++index) {
            if (!actors_[index].IsNull() && split_.actorCells[index] != LevelMainBodyCell) {
                continue;
            }

            if (auto added = registry_.AddReference(access_, level_, kept, actors_[index]);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 배치 기록과 펼친 노드 참조 행을 옮긴다(GC 간선이 아니라 값이다).
    Result<void> MoveRecords() noexcept {
        auto borrowed = registry_.Resolve<Level>(access_, level_);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        Level& level = *owner.Value();
        if (auto moved = MoveOut(detail::LevelStripAccess::Placements(level), split_.placementCells,
                                 &detail::LevelStripAccess::Placements);
            !moved) {
            return moved;
        }

        return MoveOut(detail::LevelStripAccess::References(level), referenceCells_.View(),
                       &detail::LevelStripAccess::References);
    }

    // values의 셀 원소를 그 셀 Level의 배열(field) 끝으로 옮기고 남은 원소를 당긴다.
    template <class T>
    Result<void> MoveOut(Array<T>& values, Span<const uint32> cells,
                         Array<T>& (*field)(Level&) noexcept) noexcept {
        usize kept = 0;
        for (usize index = 0; index < values.Size(); ++index) {
            if (cells[index] == LevelMainBodyCell) {
                if (kept != index) {
                    values[kept] = Move(values[index]);
                }

                ++kept;
                continue;
            }

            auto borrowed = registry_.Resolve<Level>(access_, Target(cells[index]));
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto owner = borrowed.Value().Get();
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (auto pushed = field(*owner.Value()).TryPushBack(Move(values[index])); !pushed) {
                return pushed;
            }
        }

        return kept == values.Size() ? Result<void>::Success()
                                     : values.TryRemoveAt(kept, values.Size() - kept);
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle level_;
    const LevelCellSplit& split_;
    Array<RootRef<Level>>& cells_;
    // cells_에서 이번에 만든 첫 Level의 자리다.
    usize first_ = 0;
    ObjectHandle script_;
    Array<ObjectHandle> actors_;
    // 펼친 노드 참조 행마다 참조하는 객체와 그 행이 갈 셀이다.
    Array<ObjectHandle> referrers_;
    Array<uint32> referenceCells_;
    // 셀로 옮기는 Actor만 든다.
    HashMap<ObjectHandle, uint32> actorCells_;
};

} // namespace level_cell_split

Result<void> SplitLevelForCells(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle level, const LevelCellSplit& split,
                                Array<RootRef<Level>>& cells) noexcept {
    ObjectAccessScope scope(access);
    level_cell_split::Splitter splitter(cells.GetAllocator(), registry, access, level, split,
                                        cells);
    return splitter.Run();
}

} // namespace rocks
