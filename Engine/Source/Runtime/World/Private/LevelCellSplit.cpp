#include "LevelReferenceRows.h"
#include "LevelStripAccess.h"

#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <World/ActorReferences.h>
#include <World/Level.generated.h>
#include <World/LevelCellSplit.h>
#include <World/LevelStrip.h>
#include <World/WorldSettings.generated.h>

namespace rocks {

namespace level_cell_split {

// 나누기 하나의 상태다.
class Splitter {
public:
    Splitter(Allocator& allocator, ObjectRegistry& registry, const ObjectAccessContext& access,
             ObjectHandle level, const LevelCellSplit& split, Array<RootRef<Level>>& cells) noexcept
        : registry_(registry), access_(access), level_(level), split_(split), cells_(cells),
          actors_(allocator), referrers_(allocator), referenceCells_(allocator),
          actorCells_(allocator), links_(allocator), linkCells_(allocator) {
    }

    Result<void> Run() noexcept {
        if (auto read = ReadLevel(); !read) {
            return read;
        }

        if (auto checked = CheckActors(); !checked) {
            return checked;
        }

        // 옮기기 전에 행의 셀을 정하고 셀 사이 참조 행을 만든다(실패해도 level이 그대로이게).
        if (auto located = LocateReferences(); !located) {
            return located;
        }

        if (auto linked = LinkLooseReferences(); !linked) {
            return linked;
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
        if (level.IsAdopted() || !level.EntityLinks().IsEmpty() ||
            split_.actorCells.Size() != level.Actors().Size() ||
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

    // object가 든 Actor가 가는 셀이다. Level 자신처럼 Actor 아래가 아니면 남는다.
    Result<uint32> CellOf(ObjectHandle object) const noexcept {
        for (ObjectHandle current = object; !current.IsNull();) {
            if (const uint32* found = actorCells_.Find(current)) {
                return Result<uint32>::Success(*found);
            }

            auto outer = registry_.GetOuter(access_, current);
            if (!outer) {
                return Result<uint32>::Failure(outer.Error());
            }

            current = outer.Value();
        }

        return Result<uint32>::Success(LevelMainBodyCell);
    }

    // 느슨한 참조 가운데 대상이 다른 본문으로 가는 것을 셀 사이 참조 행으로 만든다(본문의 그 자리는
    // 인코딩이 null로 쓴다). 셀이 없으면 모두 한 본문이다.
    Result<void> LinkLooseReferences() noexcept {
        if (actorCells_.IsEmpty() && !HasPlacementCell()) {
            return Result<void>::Success();
        }

        HashMap<ObjectHandle, bool> own(actors_.GetAllocator());
        for (const ObjectHandle actor : actors_) {
            if (actor.IsNull()) {
                continue;
            }

            if (auto inserted = own.Insert(actor, true); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        Array<LooseActorReference> found(actors_.GetAllocator());
        for (const ObjectHandle actor : actors_) {
            if (actor.IsNull()) {
                continue;
            }

            found.Clear();
            if (auto collected = CollectLooseReferences(registry_, access_, actor, found);
                !collected) {
                return collected;
            }

            const uint32* moved = actorCells_.Find(actor);
            const uint32 cell = moved != nullptr ? *moved : LevelMainBodyCell;
            for (const LooseActorReference& reference : found) {
                if (auto linked = LinkReference(reference, cell, own); !linked) {
                    return linked;
                }
            }
        }

        return Result<void>::Success();
    }

    bool HasPlacementCell() const noexcept {
        for (const uint32 cell : split_.placementCells) {
            if (cell != LevelMainBodyCell) {
                return true;
            }
        }

        return false;
    }

    // cell 본문의 reference 하나다. own은 이 Level의 Actor다.
    Result<void> LinkReference(const LooseActorReference& reference, uint32 cell,
                               const HashMap<ObjectHandle, bool>& own) noexcept {
        auto other = CellOf(reference.target);
        if (!other) {
            return Result<void>::Failure(other.Error());
        }

        if (other.Value() == cell) {
            return Result<void>::Success();
        }

        level_reference_rows::Target target(links_.GetAllocator());
        auto described =
            level_reference_rows::DescribeTarget(registry_, access_, reference.target, target);
        if (!described) {
            return Result<void>::Failure(described.Error());
        }

        // 쿠킹에 없는 대상과 이 Level의 저장 Actor가 아닌 대상은 지금처럼 null이다.
        if (!described.Value() || target.editorOnly || !own.Contains(target.actor)) {
            return Result<void>::Success();
        }

        LevelEntityLink link(links_.GetAllocator());
        link.referrer = WeakObjectRef<Object>(reference.referrer);
        link.target = Move(target.id);
        if (auto saved = level_reference_rows::SavePath(reference.path.View(), link.path); !saved) {
            return saved;
        }

        if (auto counted = level_reference_rows::ReadCounts(registry_, access_, reference.referrer,
                                                            reference.path.View(), link.counts);
            !counted) {
            return counted;
        }

        return AddLink(Move(link), cell);
    }

    Result<void> AddLink(LevelEntityLink&& link, uint32 cell) noexcept {
        if (links_.Size() == MaxLevelEntityLinks) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto pushed = linkCells_.TryPushBack(cell); !pushed) {
            return pushed;
        }

        return links_.TryPushBack(Move(link));
    }

    // 행마다 참조하는 객체의 Actor가 가는 셀이다.
    Result<void> LocateReferences() noexcept {
        if (auto reserved = referenceCells_.TryReserve(referrers_.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle referrer : referrers_) {
            auto cell = CellOf(referrer);
            if (!cell) {
                return Result<void>::Failure(cell.Error());
            }

            (void)referenceCells_.TryPushBack(cell.Value());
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

        if (auto linked = LinkExpandedReferences(level); !linked) {
            return linked;
        }

        if (auto moved = MoveOut(detail::LevelStripAccess::References(level),
                                 referenceCells_.View(), &detail::LevelStripAccess::References);
            !moved) {
            return moved;
        }

        return PlaceLinks(level);
    }

    // 펼친 노드를 가리키는 느슨한 행을 셀 사이 참조 행으로 바꾼다: 배치가 어느 셀에 있는지 쿠킹은
    // 모른다. 같은 본문이면 편입 직후에 풀리므로 결과가 같다.
    Result<void> LinkExpandedReferences(Level& level) noexcept {
        if (actorCells_.IsEmpty() && !HasPlacementCell()) {
            return Result<void>::Success();
        }

        Array<LevelExpandedReference>& rows = detail::LevelStripAccess::References(level);
        PathStep steps[MaxPropertyPathSteps];
        usize kept = 0;
        for (usize index = 0; index < rows.Size(); ++index) {
            LevelExpandedReference& row = rows[index];
            const Span<const PathStep> path =
                level_reference_rows::LoadPath(row.path.View(), steps);
            if (!level_reference_rows::IsLoosePath(registry_, access_, row.referrer.Handle(),
                                                   path)) {
                if (kept != index) {
                    rows[kept] = Move(row);
                    referenceCells_[kept] = referenceCells_[index];
                }

                ++kept;
                continue;
            }

            LevelEntityLink link(links_.GetAllocator());
            link.referrer = row.referrer;
            if (auto counted = level_reference_rows::ReadCounts(
                    registry_, access_, row.referrer.Handle(), path, link.counts);
                !counted) {
                return counted;
            }

            link.path = Move(row.path);
            link.target = Move(row.target);
            if (auto added = AddLink(Move(link), referenceCells_[index]); !added) {
                return added;
            }
        }

        if (kept == rows.Size()) {
            return Result<void>::Success();
        }

        const usize removed = rows.Size() - kept;
        if (auto cut = rows.TryRemoveAt(kept, removed); !cut) {
            return cut;
        }

        return referenceCells_.TryRemoveAt(kept, removed);
    }

    // 만든 행을 가리키는 쪽 본문의 Level에 넣는다.
    Result<void> PlaceLinks(Level& level) noexcept {
        for (usize index = 0; index < links_.Size(); ++index) {
            if (linkCells_[index] == LevelMainBodyCell) {
                if (auto pushed = detail::LevelStripAccess::EntityLinks(level).TryPushBack(
                        Move(links_[index]));
                    !pushed) {
                    return pushed;
                }

                continue;
            }

            auto borrowed = registry_.Resolve<Level>(access_, Target(linkCells_[index]));
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto owner = borrowed.Value().Get();
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (auto pushed = detail::LevelStripAccess::EntityLinks(*owner.Value())
                                  .TryPushBack(Move(links_[index]));
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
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
    // 만든 셀 사이 참조 행과 그 행이 갈 셀이다.
    Array<LevelEntityLink> links_;
    Array<uint32> linkCells_;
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
