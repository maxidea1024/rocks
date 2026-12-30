// segment 끝에 고를 socket의 이름(Docs/Design/Terrain 8.13.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSplineSocketChoices.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <TerrainTools/Spline/TerrainSplineMeshInfo.h>
#include <TerrainTools/Spline/TerrainSplineMeshSource.h>
#include <World/World.h>

namespace rocks {

namespace {

// Gap의 차례다.
constexpr TextLiteral SplineSocketGapTexts[] = {
    Loc("TerrainEditor.SplineDetails.SocketMissing", "{Name} (missing)"),
    Loc("TerrainEditor.SplineDetails.SocketNoMesh", "{Name} (no mesh)"),
    Loc("TerrainEditor.SplineDetails.SocketUnread", "{Name} (mesh not loaded)")};

} // namespace

Result<void> TerrainSplineSocketChoices::Merge(World& world, ObjectHandle point,
                                               TerrainSplineMeshSource& meshes,
                                               bool isFirst) noexcept {
    SoftObjectRef<StaticMesh> mesh(TerrainAllocator());
    if (auto read = world.With<TerrainSplinePoint>(
            point,
            [&](const TerrainSplinePoint& values) noexcept { return mesh.TryAssign(values.mesh); });
        !read) {
        return read;
    }

    if (mesh.IsNull()) {
        gap_ = gap_ == Gap::Unread ? gap_ : Gap::NoMesh;
        return Result<void>::Success();
    }

    const auto found = meshes.Find(mesh);
    if (!found) {
        gap_ = Gap::Unread;
        return found.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(found.Error())
                                                       : Result<void>::Success();
    }

    const TerrainSplineMeshInfo& info = *found.Value();
    if (isFirst) {
        for (const TerrainSplineSocket& socket : info.sockets) {
            if (socket.name.IsNone() || names_.Contains(socket.name)) {
                continue;
            }

            if (auto added = names_.TryPushBack(socket.name); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    for (usize index = names_.Size(); index > 0; --index) {
        if (info.FindSocket(names_[index - 1]) == nullptr) {
            (void)names_.TryRemoveAt(index - 1, 1);
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineSocketChoices::Read(World& world, TerrainSplineMeshSource& meshes,
                                              Array<String>& out) noexcept {
    names_.Clear();
    texts_.Clear();
    gap_ = Gap::None;
    ObjectHandle last;
    bool isFirst = true;
    for (const ObjectHandle segment : segments) {
        ObjectHandle point;
        if (auto read = world.With<TerrainSplineSegment>(
                segment,
                [&](const TerrainSplineSegment& values) noexcept {
                    point = (isEnd ? values.end : values.start).point.Handle();
                });
            !read) {
            return read;
        }

        // 한 점에 이어진 것을 많이 골라도 메시는 한 번만 본다.
        if (!isFirst && point == last) {
            continue;
        }

        if (auto merged = Merge(world, point, meshes, isFirst); !merged) {
            return merged;
        }

        last = point;
        isFirst = false;
    }

    NamePool* const pool = world.Objects().Names();
    if (gap_ != Gap::None || pool == nullptr) {
        names_.Clear();
    }

    for (const Name name : names_) {
        const auto text = pool->Acquire(name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        String kept(TerrainAllocator());
        String listed(out.GetAllocator());
        auto copied = kept.TryAssign(text.Value().View());
        if (copied) {
            copied = listed.TryAssign(text.Value().View());
        }

        if (copied) {
            copied = texts_.TryPushBack(Move(kept));
        }

        if (copied) {
            copied = out.TryPushBack(Move(listed));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainSplineSocketChoices::Describe(StringView name, String& out) const noexcept {
    for (const String& text : texts_) {
        if (text.View() == name) {
            return out.TryAssign(name);
        }
    }

    const Text shown =
        SplineSocketGapTexts[static_cast<usize>(gap_)].Format({{"Name", Text::FromValue(name)}});
    const TextContextProvider* const provider = DefaultTextContextProvider();
    const auto resolved = ResolveText(shown, provider != nullptr ? provider->Acquire()
                                                                 : TextContextSnapshot::Source());
    return resolved ? out.TryAssign(resolved.Value().value.View())
                    : Result<void>::Failure(resolved.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
