#pragma once

// spline에 놓을 메시의 상자를 정해 주는 곳이다(Docs/Design/Terrain 8.13.9절). 에셋을 읽지 않는
// 시험이 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Spline/TerrainSplineMeshBoxes.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_spline {

// 정해 준 상자나 오류로 답한다. 모르는 메시는 NotFound다.
class FakeSplineMeshBoxes final : public TerrainSplineMeshBoxes {
public:
    void Set(const AssetId& mesh, const Vec3d& origin, const Vec3d& extent,
             ErrorCode error = ErrorCode::None) noexcept {
        for (Entry& entry : entries_) {
            if (entry.mesh.IsNull() || entry.mesh == mesh) {
                entry = Entry{mesh, ComponentBounds{origin, extent, extent.Length()}, error};
                return;
            }
        }

        CHECK(false);
    }

    Result<ComponentBounds> Find(const SoftObjectRef<StaticMesh>& mesh) noexcept override {
        ++finds;
        for (const Entry& entry : entries_) {
            if (entry.mesh == mesh.asset) {
                // 기다릴 수 있으면 읽는 중인 것도 다 읽는다.
                const bool isRead = entry.error == ErrorCode::None ||
                                    (entry.error == ErrorCode::NotReady && isBlocking);
                return isRead ? Result<ComponentBounds>::Success(entry.box)
                              : Result<ComponentBounds>::Failure(entry.error);
            }
        }

        return Result<ComponentBounds>::Failure(ErrorCode::NotFound);
    }

    uint64 ReadySerial() const noexcept override {
        return readySerial;
    }

    void SetBlocking(bool isOn) noexcept override {
        isBlocking = isOn;
        blockings += isOn ? 1 : 0;
    }

    bool PackagesChanged(Span<const AssetId> packages) noexcept override {
        bool isListed = packages.IsEmpty();
        for (const AssetId& package : packages) {
            for (const Entry& entry : entries_) {
                isListed = isListed || (!package.IsNull() && entry.mesh == package);
            }
        }

        return isListed;
    }

    void Retry() noexcept override {
        ++retries;
    }

    uint64 readySerial = 0;
    usize finds = 0;
    usize retries = 0;
    // 기다리게 한 횟수와 지금 그런지다.
    usize blockings = 0;
    bool isBlocking = false;

private:
    struct Entry {
        AssetId mesh;
        ComponentBounds box;
        ErrorCode error = ErrorCode::None;
    };

    Entry entries_[4];
};

} // namespace rocks::test::terrain_spline

#endif // ROCKS_WITH_EDITOR_DATA
