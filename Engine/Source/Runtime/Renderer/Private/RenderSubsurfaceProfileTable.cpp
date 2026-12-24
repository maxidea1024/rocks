#include <Core/Math/MathUtility.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <Platform/Fatal.h>
#include <Renderer/RenderSubsurfaceProfileTable.h>

namespace rocks::render {

RenderSubsurfaceProfileTable::RenderSubsurfaceProfileTable(Allocator& allocator) noexcept
    : rows_(allocator, MaxSubsurfaceProfiles), settings_(allocator) {
    // 할당 실패면 비워 두고 처음 Reserve가 다시 시도한다(실패를 그 Result로 알린다).
    (void)EnsureDefaultRow();
}

Result<void> RenderSubsurfaceProfileTable::EnsureDefaultRow() noexcept {
    if (rows_.Ready()) {
        return Result<void>::Success();
    }

    if (auto reserved = settings_.TryEnsureCapacity(1); !reserved) {
        return reserved;
    }

    if (auto ensured = rows_.EnsureDefaultRow(); !ensured) {
        return ensured;
    }

    (void)settings_.TryPushBack(material::DefaultSkinSubsurfaceProfile());
    return Result<void>::Success();
}

Result<void>
RenderSubsurfaceProfileTable::Reserve(Span<const RenderSubsurfaceProfileAdd> adds) noexcept {
    if (auto ensured = EnsureDefaultRow(); !ensured) {
        return ensured;
    }

    usize ids = 0;
    for (const RenderSubsurfaceProfileAdd& add : adds) {
        ids = RenderProfileRows::IdCountFor(ids, add.id.slot);
    }

    const usize rows =
        math::Min(settings_.Size() + adds.Size(), static_cast<usize>(MaxSubsurfaceProfiles));
    if (auto reserved = settings_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    return rows_.Reserve(ids, adds.Size());
}

Result<void> RenderSubsurfaceProfileTable::Add(RenderSubsurfaceProfileId id,
                                               const RenderSubsurfaceProfileDesc& desc) noexcept {
    if (desc.settings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 렌더러는 packet 전체를 먼저 Reserve한다. 따로 부른 Add는 여기서 늘린다.
    const RenderSubsurfaceProfileAdd one{id, desc};
    if (auto reserved = Reserve(Span<const RenderSubsurfaceProfileAdd>(&one, 1)); !reserved) {
        return reserved;
    }

    auto row = rows_.Add(id.slot);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    if (row.Value() == settings_.Size()) {
        (void)settings_.TryPushBack(*desc.settings);
    } else {
        settings_[row.Value()] = *desc.settings;
    }

    return Result<void>::Success();
}

Result<void>
RenderSubsurfaceProfileTable::Update(RenderSubsurfaceProfileId id,
                                     const RenderSubsurfaceProfileDesc& desc) noexcept {
    if (!Contains(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (desc.settings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 row = rows_.RowOf(id.slot);
    settings_[row] = *desc.settings;
    rows_.MarkChanged(row);
    return Result<void>::Success();
}

Result<void> RenderSubsurfaceProfileTable::Remove(RenderSubsurfaceProfileId id) noexcept {
    auto row = rows_.Remove(id.slot);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    // 빈 행은 설정 구조체 기본값으로 둔다(atlas가 빈 행도 결정적으로 채운다). UE RemoveProfile은
    // Settings.Invalidate()로 생성자 값을 두고 atlas가 행마다 업그레이드하므로, 업그레이드한 생성자
    // 값인 Rocks 기본값과 같은 행이 나온다(SubsurfaceProfile.cpp:235, 525).
    settings_[row.Value()] = material::SubsurfaceProfileSettings{};
    return Result<void>::Success();
}

const material::SubsurfaceProfileSettings&
RenderSubsurfaceProfileTable::RowSettings(uint32 row) const noexcept {
    if (row >= settings_.Size()) {
        platform::Fatal("RenderSubsurfaceProfileTable::RowSettings row out of range");
    }

    return settings_[row];
}

} // namespace rocks::render
