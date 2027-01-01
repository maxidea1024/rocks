#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Memory/FrameArena.h>
#include <RenderData/RenderParameterCollectionUpdate.h>
#include <RenderData/SceneChangeList.h>
#include <World/World.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>

// World가 가진 파라미터 컬렉션 값을 장면에 보내는 길이다(Docs/Design/MaterialSystem 9.9절). 값은
// packet을 만들 때 한 번 읽어 프레임 arena에 복사한다.
namespace rocks {

Result<void>
RenderSceneSubsystem::BuildParameterCollectionUpdates(FrameArena& arena,
                                                      render::SceneChangeList& out) noexcept {
    const auto* const collections =
        world_ != nullptr ? world_->GetSubsystem<ParameterCollectionSubsystem>() : nullptr;
    if (collections == nullptr) {
        return Result<void>::Success();
    }

    struct Work {
        RenderSceneSubsystem* owner;
        ErrorCode error = ErrorCode::None;
        usize changed = 0;
    } work{this};
    // 보낸 적 없거나 그 뒤에 값이 바뀐 컬렉션을 표시한다.
    collections->ForEachConstants(
        [](void* context, AssetId collection, const ParameterCollectionConstants& constants) {
            Work& state = *static_cast<Work*>(context);
            if (state.error != ErrorCode::None || constants.vectors.IsEmpty()) {
                return;
            }

            SentParameterCollection* row = nullptr;
            for (SentParameterCollection& known : state.owner->parameterCollections_) {
                row = known.collection == collection ? &known : row;
            }

            if (row == nullptr) {
                auto added =
                    state.owner->parameterCollections_.TryPushBack(SentParameterCollection{});
                if (!added) {
                    state.error = added.Error();
                    return;
                }

                row = &state.owner->parameterCollections_.Last();
                row->collection = collection;
            }

            if (!row->isSent || row->version != constants.version) {
                row->versionInFlight = constants.version;
                row->isInFlight = true;
                ++state.changed;
            }
        },
        &work);
    if (work.error != ErrorCode::None) {
        return Result<void>::Failure(work.error);
    }

    if (work.changed == 0) {
        return Result<void>::Success();
    }

    auto updates = arena.TryNewArray<render::RenderParameterCollectionUpdate>(work.changed);
    if (!updates) {
        return Result<void>::Failure(updates.Error());
    }

    usize count = 0;
    for (const SentParameterCollection& row : parameterCollections_) {
        if (!row.isInFlight) {
            continue;
        }

        auto constants = collections->Constants(row.collection);
        if (!constants) {
            return Result<void>::Failure(constants.Error());
        }

        const Span<const Vec4> source = constants.Value().vectors;
        auto values = arena.TryNewArray<Vec4>(source.Size());
        if (!values) {
            return Result<void>::Failure(values.Error());
        }

        for (usize index = 0; index < source.Size(); ++index) {
            values.Value()[index] = source[index];
        }

        updates.Value()[count++] = render::RenderParameterCollectionUpdate{
            row.collection, constants.Value().layout,
            Span<const Vec4>(values.Value().Data(), source.Size())};
    }

    out.parameterCollectionUpdates =
        Span<const render::RenderParameterCollectionUpdate>(updates.Value().Data(), count);
    return Result<void>::Success();
}

void RenderSceneSubsystem::CommitParameterCollections(bool accepted) noexcept {
    for (SentParameterCollection& row : parameterCollections_) {
        if (accepted && row.isInFlight) {
            row.version = row.versionInFlight;
            row.isSent = true;
        }

        row.isInFlight = false;
    }
}

} // namespace rocks
