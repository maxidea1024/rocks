#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Platform/Fatal.h>
#include <Renderer/RenderProfileRows.h>

// atlas slice를 만드는 profile(toon, specular)의 표다. 렌더러 전역 표이고 행 번호가 atlas slice이자
// 머티리얼 상수에 쓰는 profile 번호(행/255)다. 행 0은 기본 profile이다. 행 배정·사용자 수·지우기
// 규칙은 RenderProfileRows와 같다. profile마다 다른 부분은 Traits가 준다:
//
//   using Id / Desc / AddChange / Row   // id, 기술, 추가 명령, 행 값. Row는 Allocator&로 만든다.
//   static constexpr uint32 MaxRows     // 기본 행을 포함한 상한(번호가 8 bit이라 256까지)
//   static bool IsValid(const Desc&)    // 기술의 표본 수가 맞는가
//   static Result<void> MakeDefault(Row& out)              // 기본 profile의 행 값
//   static Result<void> Fill(const Desc& desc, Row& out)   // desc를 복사한다
//   static Desc EmptyDesc(const Row& defaults)             // 지운 행에 담을 기본 profile 기술
//
// 사용 예(렌더러 적용 중):
//   if (auto added = toonProfiles.Add(change.id, change.desc); !added) { ... }
//   const uint32 slice = toonProfiles.RowOf(id);
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

template <typename Traits>
class RenderProfileTable {
public:
    using Id = typename Traits::Id;
    using Desc = typename Traits::Desc;
    using AddChange = typename Traits::AddChange;
    using RowValue = typename Traits::Row;

    explicit RenderProfileTable(Allocator& allocator) noexcept
        : allocator_(&allocator), rows_(allocator, Traits::MaxRows), values_(allocator) {
        // 할당 실패면 비워 두고 처음 Reserve가 다시 시도한다(실패를 그 Result로 알린다).
        (void)EnsureDefaultRow();
    }

    RenderProfileTable(const RenderProfileTable&) = delete;
    RenderProfileTable& operator=(const RenderProfileTable&) = delete;

    // 기본 행이 들어 있는가다(생성 때 할당에 실패했으면 다음 Reserve까지 거짓).
    bool Ready() const noexcept {
        return rows_.Ready();
    }

    // adds를 넣을 용량을 확보하고, 기본 행이 없으면 먼저 넣는다(렌더러는 packet마다 부른다). 오류:
    // 할당 실패(표는 그대로).
    Result<void> Reserve(Span<const AddChange> adds) noexcept {
        if (auto ensured = EnsureDefaultRow(); !ensured) {
            return ensured;
        }

        usize ids = 0;
        for (const AddChange& add : adds) {
            ids = RenderProfileRows::IdCountFor(ids, add.id.slot);
        }

        const usize rows =
            math::Min(values_.Size() + adds.Size(), static_cast<usize>(Traits::MaxRows));
        if (auto reserved = values_.TryEnsureCapacity(rows); !reserved) {
            return reserved;
        }

        return rows_.Reserve(ids, adds.Size());
    }

    // profile을 넣고 행을 준다. 오류: InvalidArgument(null id, RenderIdIndexLimit 이상 index, 표본
    // 수가 맞지 않음), AlreadyExists, StaleHandle, CapacityExceeded, 할당 실패(표는 그대로).
    Result<void> Add(Id id, const Desc& desc) noexcept {
        if (!Traits::IsValid(desc)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 렌더러는 packet 전체를 먼저 Reserve한다. 따로 부른 Add는 여기서 늘린다.
        const AddChange one{id, desc};
        if (auto reserved = Reserve(Span<const AddChange>(&one, 1)); !reserved) {
            return reserved;
        }

        RowValue value(*allocator_);
        if (auto filled = Traits::Fill(desc, value); !filled) {
            return filled;
        }

        auto row = rows_.Add(id.slot);
        if (!row) {
            return Result<void>::Failure(row.Error());
        }

        if (row.Value() == values_.Size()) {
            (void)values_.TryPushBack(Move(value));
        } else {
            values_[row.Value()] = Move(value);
        }

        ++revision_;
        return Result<void>::Success();
    }

    // 값을 바꾼다(행은 그대로). 오류: StaleHandle(살아 있지 않은 id), InvalidArgument(표본 수).
    Result<void> Update(Id id, const Desc& desc) noexcept {
        if (!Contains(id)) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (!Traits::IsValid(desc)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 표본 수가 늘 같아서 새로 할당하지 않는다.
        if (auto filled = Traits::Fill(desc, values_[rows_.RowOf(id.slot)]); !filled) {
            return filled;
        }

        ++revision_;
        return Result<void>::Success();
    }

    // profile을 지우고 행을 기본 profile 값으로 비운다. 오류: StaleHandle, Busy(머티리얼 사용자가
    // 남음 — 남는다).
    Result<void> Remove(Id id) noexcept {
        auto row = rows_.Remove(id.slot);
        if (!row) {
            return Result<void>::Failure(row.Error());
        }

        // 빈 행이 놓은 텍스처를 계속 가리키지 않게 기본 profile 값으로 되돌린다(할당 없음).
        (void)Traits::Fill(Traits::EmptyDesc(values_[DefaultProfileRow]), values_[row.Value()]);
        ++revision_;
        return Result<void>::Success();
    }

    bool Contains(Id id) const noexcept {
        return rows_.IsLive(id.slot);
    }

    // 살아 있는 id의 행이다(아니면 Fatal).
    uint32 RowOf(Id id) const noexcept {
        return rows_.RowOf(id.slot);
    }

    // 머티리얼 사용자 수를 올리고 내린다(살아 있는 id 전제 — 아니면 Fatal).
    void AddUser(Id id) noexcept {
        rows_.AddUser(id.slot);
    }

    void RemoveUser(Id id) noexcept {
        rows_.RemoveUser(id.slot);
    }

    uint32 UserCount(Id id) const noexcept {
        return rows_.UserCount(id.slot);
    }

    // 살아 있는 profile 수다(기본 행 제외).
    uint32 LiveCount() const noexcept {
        return rows_.LiveCount();
    }

    // 행 수다(빈 행 포함, 기본 행이 있으면 최소 1).
    uint32 RowCount() const noexcept {
        return rows_.RowCount();
    }

    // 행의 값이다(빈 행은 기본 profile 값). row < RowCount() 전제(아니면 Fatal).
    const RowValue& Row(uint32 row) const noexcept {
        if (row >= values_.Size()) {
            platform::Fatal("RenderProfileTable::Row row out of range");
        }

        return values_[row];
    }

    // 행이나 값이 바뀔 때마다 오른다(atlas가 이 값으로 다시 만들지 정한다).
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    // 기본 행이 없으면 넣는다. 오류: 할당 실패.
    Result<void> EnsureDefaultRow() noexcept {
        if (rows_.Ready()) {
            return Result<void>::Success();
        }

        RowValue row(*allocator_);
        if (auto made = Traits::MakeDefault(row); !made) {
            return made;
        }

        if (auto reserved = values_.TryEnsureCapacity(1); !reserved) {
            return reserved;
        }

        if (auto ensured = rows_.EnsureDefaultRow(); !ensured) {
            return ensured;
        }

        (void)values_.TryPushBack(Move(row));
        ++revision_;
        return Result<void>::Success();
    }

    Allocator* allocator_;
    RenderProfileRows rows_;
    // 행마다의 값이다(수가 행 수와 같다).
    Array<RowValue> values_;
    uint64 revision_ = 0;
};

} // namespace rocks::render
