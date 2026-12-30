#pragma once

// spline 시험의 메시 소스다(Docs/Design/Terrain 8.13.3절). 더한 메시만 답하고 나머지는 NotFound다.
//
// 사용 예:
//   TerrainFakeSplineMeshes meshes;
//   TerrainSplineMeshInfo info;
//   (void)info.sockets.TryPushBack(TerrainSplineSocket{north, Vec3d(100.0, 0.0, 0.0), {}});
//   REQUIRE(meshes.Set(Crossing, Move(info)));
//   auto edit = TerrainSplineEdit::Open(world, terrain, &meshes);
//   ...
//   TerrainEditorMerge merge(world, history, paintLayers, TerrainTestCollision(),
//                            TerrainTestSplineModulation(), TerrainTestSplineMeshes());

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshInfo.h>
#include <TerrainTools/Spline/TerrainSplineMeshSource.h>

namespace rocks::test {

class TerrainFakeSplineMeshes final : public TerrainSplineMeshSource {
public:
    // mesh의 답을 정한다. 이미 있으면 바꾼다. 자리를 못 잡으면 거짓이다.
    bool Set(const AssetId& mesh, TerrainSplineMeshInfo&& info) noexcept {
        for (Entry& entry : entries_) {
            if (entry.mesh == mesh) {
                entry.info = Move(info);
                return true;
            }
        }

        return entries_.TryPushBack(Entry{mesh, Move(info)}).IsOk();
    }

    // mesh를 읽지 못하는 것으로 한다.
    void Remove(const AssetId& mesh) noexcept {
        for (usize index = entries_.Size(); index > 0; --index) {
            if (entries_[index - 1].mesh == mesh) {
                (void)entries_.TryRemoveAt(index - 1, 1);
            }
        }
    }

    // 지금까지 불린 횟수다.
    uint32 Finds() const noexcept {
        return finds_;
    }

    Result<const TerrainSplineMeshInfo*>
    Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override {
        ++finds_;
        for (const Entry& entry : entries_) {
            if (entry.mesh == mesh.asset) {
                return Result<const TerrainSplineMeshInfo*>::Success(&entry.info);
            }
        }

        return Result<const TerrainSplineMeshInfo*>::Failure(ErrorCode::NotFound);
    }

private:
    struct Entry {
        AssetId mesh;
        TerrainSplineMeshInfo info;
    };

    Array<Entry> entries_{TerrainAllocator()};
    uint32 finds_ = 0;
};

// 메시가 없는 나눠 쓰는 소스다.
inline TerrainSplineMeshSource& TerrainTestSplineMeshes() noexcept {
    static TerrainFakeSplineMeshes source;
    return source;
}

} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
