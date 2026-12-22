#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <MaterialSchema/ToonProfileDefaults.h>
#include <Platform/Fatal.h>
#include <Renderer/RenderToonProfileTable.h>

namespace rocks::render {

namespace {

// 에셋이 없는 기본 profile의 표본이다. ramp는 색이 없는 밝기다.
RenderToonRampSample DefaultToonRampSample(uint32 index) noexcept {
    const float position =
        static_cast<float>(index) / static_cast<float>(RenderToonRampSamples - 1);
    const float diffuse =
        material::EvaluateToonRampKeys(material::ToonDefaultDiffuseRamp(), position);
    const float specular =
        material::EvaluateToonRampKeys(material::ToonDefaultSpecularRamp(), position);
    const float linear =
        material::EvaluateToonRampKeys(material::ToonDefaultLinearRamp(), position);
    return RenderToonRampSample{
        {diffuse, diffuse, diffuse}, linear, {specular, specular, specular}, linear};
}

} // namespace

RenderToonProfileTable::RenderToonProfileTable(Allocator& allocator) noexcept
    : allocator_(&allocator), rows_(allocator, MaxToonProfiles), values_(allocator) {
    // 할당 실패면 비워 두고 처음 Reserve가 다시 시도한다(실패를 그 Result로 알린다).
    (void)EnsureDefaultRow();
}

Result<void> RenderToonProfileTable::EnsureDefaultRow() noexcept {
    if (rows_.Ready()) {
        return Result<void>::Success();
    }

    RenderToonProfileRow row(*allocator_);
    if (auto sized = row.ramp.TryResize(RenderToonRampSamples); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < RenderToonRampSamples; ++index) {
        row.ramp[index] = DefaultToonRampSample(index);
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

Result<void> RenderToonProfileTable::Reserve(Span<const RenderToonProfileAdd> adds) noexcept {
    if (auto ensured = EnsureDefaultRow(); !ensured) {
        return ensured;
    }

    usize ids = 0;
    for (const RenderToonProfileAdd& add : adds) {
        ids = RenderProfileRows::IdCountFor(ids, add.id.slot);
    }

    const usize rows = math::Min(values_.Size() + adds.Size(), static_cast<usize>(MaxToonProfiles));
    if (auto reserved = values_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    return rows_.Reserve(ids, adds.Size());
}

Result<void> RenderToonProfileTable::FillRow(const RenderToonProfileDesc& desc,
                                             RenderToonProfileRow& out) noexcept {
    out.ramp.Clear();
    if (auto copied = out.ramp.TryAppend(desc.ramp); !copied) {
        return copied;
    }

    out.settings = desc.settings;
    out.diffuseOffset = desc.diffuseOffset;
    out.specularOffset = desc.specularOffset;
    out.hatching = desc.hatching;
    return Result<void>::Success();
}

Result<void> RenderToonProfileTable::Add(RenderToonProfileId id,
                                         const RenderToonProfileDesc& desc) noexcept {
    if (desc.ramp.Size() != RenderToonRampSamples) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 렌더러는 packet 전체를 먼저 Reserve한다. 따로 부른 Add는 여기서 늘린다.
    const RenderToonProfileAdd one{id, desc};
    if (auto reserved = Reserve(Span<const RenderToonProfileAdd>(&one, 1)); !reserved) {
        return reserved;
    }

    RenderToonProfileRow value(*allocator_);
    if (auto filled = FillRow(desc, value); !filled) {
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

Result<void> RenderToonProfileTable::Update(RenderToonProfileId id,
                                            const RenderToonProfileDesc& desc) noexcept {
    if (!Contains(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (desc.ramp.Size() != RenderToonRampSamples) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 표본 수가 늘 같아서 새로 할당하지 않는다.
    if (auto filled = FillRow(desc, values_[rows_.RowOf(id.slot)]); !filled) {
        return filled;
    }

    ++revision_;
    return Result<void>::Success();
}

Result<void> RenderToonProfileTable::Remove(RenderToonProfileId id) noexcept {
    auto row = rows_.Remove(id.slot);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    // 빈 행이 놓은 텍스처를 계속 가리키지 않게 기본 profile 값으로 되돌린다(할당 없음).
    RenderToonProfileDesc desc;
    desc.ramp = values_[DefaultToonProfileRow].ramp.View();
    (void)FillRow(desc, values_[row.Value()]);
    ++revision_;
    return Result<void>::Success();
}

const RenderToonProfileRow& RenderToonProfileTable::Row(uint32 row) const noexcept {
    if (row >= values_.Size()) {
        platform::Fatal("RenderToonProfileTable::Row row out of range");
    }

    return values_[row];
}

} // namespace rocks::render
