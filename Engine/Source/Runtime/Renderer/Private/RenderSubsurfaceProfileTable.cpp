#include <Renderer/RenderSubsurfaceProfileTable.h>

#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <Platform/Fatal.h>

namespace rocks::render {

namespace {

// 행에 profile이 없음을 뜻하는 rowOf_ 값이다.
constexpr uint32 NoProfileRow = MaxSubsurfaceProfiles;

} // namespace

RenderSubsurfaceProfileTable::RenderSubsurfaceProfileTable(Allocator& allocator) noexcept
    : generations_(allocator), alive_(allocator), users_(allocator), rowOf_(allocator),
      rows_(allocator), changedRows_(allocator) {
    // 할당 실패면 비워 두고 처음 Reserve가 다시 시도한다(실패를 그 Result로 알린다).
    (void)EnsureDefaultRow();
}

Result<void> RenderSubsurfaceProfileTable::EnsureDefaultRow() noexcept {
    if (!rows_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = changedRows_.TryEnsureCapacity(changedRows_.Size() + 1); !reserved) {
        return reserved;
    }

    Row defaultRow;
    defaultRow.settings = material::DefaultSkinSubsurfaceProfile();
    defaultRow.used = true;
    if (auto pushed = rows_.TryPushBack(defaultRow); !pushed) {
        return pushed;
    }

    MarkChanged(DefaultSubsurfaceProfileRow);
    return Result<void>::Success();
}

Result<void>
RenderSubsurfaceProfileTable::Reserve(Span<const RenderSubsurfaceProfileAdd> adds) noexcept {
    if (auto ensured = EnsureDefaultRow(); !ensured) {
        return ensured;
    }

    usize ids = alive_.Size();
    for (const RenderSubsurfaceProfileAdd& add : adds) {
        if (!add.id.IsNull() && add.id.slot.index < RenderIdIndexLimit &&
            add.id.slot.index >= ids) {
            ids = static_cast<usize>(add.id.slot.index) + 1;
        }
    }

    if (auto reserved = generations_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = alive_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = users_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = rowOf_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    // 행은 상한까지만 늘고 바뀐 행은 행마다 한 번이다.
    const usize rows = rows_.Size() + adds.Size() < MaxSubsurfaceProfiles
                           ? rows_.Size() + adds.Size()
                           : MaxSubsurfaceProfiles;
    if (auto reserved = rows_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = changedRows_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    while (alive_.Size() < ids) {
        (void)generations_.TryPushBack(0);
        (void)alive_.TryPushBack(false);
        (void)users_.TryPushBack(0);
        (void)rowOf_.TryPushBack(NoProfileRow);
    }

    return Result<void>::Success();
}

Result<void> RenderSubsurfaceProfileTable::Add(RenderSubsurfaceProfileId id,
                                               const RenderSubsurfaceProfileDesc& desc) noexcept {
    if (id.IsNull() || id.slot.index >= RenderIdIndexLimit || desc.settings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 렌더러는 packet 전체를 먼저 Reserve한다. 따로 부른 Add는 여기서 늘린다.
    const RenderSubsurfaceProfileAdd one{id, desc};
    if (auto reserved = Reserve(Span<const RenderSubsurfaceProfileAdd>(&one, 1)); !reserved) {
        return reserved;
    }

    const uint32 index = id.slot.index;
    if (alive_[index]) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (id.slot.generation <= generations_[index]) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint32 row = FreeRow();
    if (row == NoProfileRow) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (row == rows_.Size()) {
        if (auto pushed = rows_.TryPushBack(Row{}); !pushed) {
            return pushed;
        }
    }

    rows_[row].settings = *desc.settings;
    rows_[row].used = true;
    generations_[index] = id.slot.generation;
    alive_[index] = true;
    users_[index] = 0;
    rowOf_[index] = row;
    ++liveCount_;
    MarkChanged(row);
    return Result<void>::Success();
}

Result<void>
RenderSubsurfaceProfileTable::Update(RenderSubsurfaceProfileId id,
                                     const RenderSubsurfaceProfileDesc& desc) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (desc.settings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 바뀐 행 용량은 늘 행 수 이상이다(Reserve·EnsureDefaultRow — 같은 행은 한 번만 든다).
    const uint32 row = rowOf_[id.slot.index];
    rows_[row].settings = *desc.settings;
    MarkChanged(row);
    return Result<void>::Success();
}

Result<void> RenderSubsurfaceProfileTable::Remove(RenderSubsurfaceProfileId id) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint32 index = id.slot.index;
    if (users_[index] != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 빈 행은 설정 구조체 기본값으로 둔다(atlas가 빈 행도 결정적으로 채운다). UE RemoveProfile은
    // Settings.Invalidate()로 생성자 값을 두고 atlas가 행마다 업그레이드하므로, 업그레이드한 생성자
    // 값인 Rocks 기본값과 같은 행이 나온다(SubsurfaceProfile.cpp:235, 525).
    const uint32 row = rowOf_[index];
    rows_[row].settings = material::SubsurfaceProfileSettings{};
    rows_[row].used = false;
    alive_[index] = false;
    rowOf_[index] = NoProfileRow;
    --liveCount_;
    MarkChanged(row);
    return Result<void>::Success();
}

bool RenderSubsurfaceProfileTable::Contains(RenderSubsurfaceProfileId id) const noexcept {
    return IsLive(id);
}

uint32 RenderSubsurfaceProfileTable::RowOf(RenderSubsurfaceProfileId id) const noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderSubsurfaceProfileTable::RowOf on a profile that is not live");
    }

    return rowOf_[id.slot.index];
}

void RenderSubsurfaceProfileTable::AddUser(RenderSubsurfaceProfileId id) noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderSubsurfaceProfileTable::AddUser on a profile that is not live");
    }

    ++users_[id.slot.index];
}

void RenderSubsurfaceProfileTable::RemoveUser(RenderSubsurfaceProfileId id) noexcept {
    if (!IsLive(id) || users_[id.slot.index] == 0) {
        platform::Fatal("RenderSubsurfaceProfileTable::RemoveUser without a matching AddUser");
    }

    --users_[id.slot.index];
}

uint32 RenderSubsurfaceProfileTable::UserCount(RenderSubsurfaceProfileId id) const noexcept {
    return IsLive(id) ? users_[id.slot.index] : 0;
}

const material::SubsurfaceProfileSettings&
RenderSubsurfaceProfileTable::RowSettings(uint32 row) const noexcept {
    if (row >= rows_.Size()) {
        platform::Fatal("RenderSubsurfaceProfileTable::RowSettings row out of range");
    }

    return rows_[row].settings;
}

bool RenderSubsurfaceProfileTable::RowUsed(uint32 row) const noexcept {
    return row < rows_.Size() && rows_[row].used;
}

bool RenderSubsurfaceProfileTable::IsLive(RenderSubsurfaceProfileId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

uint32 RenderSubsurfaceProfileTable::FreeRow() const noexcept {
    for (uint32 row = DefaultSubsurfaceProfileRow + 1; row < rows_.Size(); ++row) {
        if (!rows_[row].used) {
            return row;
        }
    }

    return rows_.Size() < MaxSubsurfaceProfiles ? static_cast<uint32>(rows_.Size()) : NoProfileRow;
}

void RenderSubsurfaceProfileTable::MarkChanged(uint32 row) noexcept {
    for (const uint32 changed : changedRows_) {
        if (changed == row) {
            return;
        }
    }

    (void)changedRows_.TryPushBack(row);
}

} // namespace rocks::render
