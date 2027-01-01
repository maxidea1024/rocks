#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelLoader.h>
#include <WorldStreaming/StreamingCellSource.h>

namespace rocks {

class Engine;
class World;

// 쿠킹한 스트리밍 레벨의 셀을 LevelLoader로 준비한다(Docs/Design/WorldStreaming 4.1.2절).
class CookedCellSource final : public StreamingCellSource {
public:
    // map은 이미 상주한 레벨 에셋이다(편입한 주 Level이 붙잡고 있다). loader는 world의 것이고 이
    // 객체보다 오래 산다. 오류: loader에 AssetManager가 없으면 Unsupported, map이 상주하지 않으면
    // NotReady, AssetManager::AcquireResidentLease의 오류, 할당 실패.
    static Result<UniquePtr<StreamingCellSource>> Create(Allocator& allocator, World& world,
                                                         LevelLoader& loader, AssetId map) noexcept;

    CookedCellSource(Allocator& allocator, LevelLoader& loader, Engine* engine) noexcept;
    ~CookedCellSource() override;
    CookedCellSource(const CookedCellSource&) = delete;
    CookedCellSource& operator=(const CookedCellSource&) = delete;

    Result<Array<StreamingCellInfo>> MakeCells(Allocator& allocator) noexcept override;
    Result<Array<WorldLayerType>> MakeLayerTypes(Allocator& allocator) noexcept override;
    Result<Array<StreamingGrid>> MakeHlodGrids(Allocator& allocator) noexcept override;
    Result<void> StartPrepare(uint32 cell, LoadPriority priority) noexcept override;
    void SetPreparePriority(uint32 cell, LoadPriority priority) noexcept override;
    void CancelPrepare(uint32 cell) noexcept override;
    bool TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept override;
    Result<void> FinishPrepare(uint32 cell) noexcept override;
    void SetPrepareBudget(uint64 nanoseconds) noexcept override;
    uint64 LastPrepareNanoseconds() const noexcept override;

private:
    // 걸린 준비 하나다. 결과 callback이 주소를 쥐므로 옮기지 않는다.
    struct Pending {
        uint32 cell = 0;
        LevelLoadTicket ticket;
        Optional<Result<PreparedLevel>> result;
    };

    // 상주한 레벨 에셋을 빌려 function(const LevelAsset&)을 부른다. function의 결과를 돌려준다.
    template <class Function>
    Result<void> ReadLevel(Function&& function) noexcept {
        AssetManager& manager = *loader_.Manager();
        auto read = Result<void>::Success();
        auto opened = manager.With(lease_, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = manager.Registry();
            auto asset = registry.Resolve<LevelAsset>(registry.OwnerAccess(), object);
            if (!asset) {
                read = Result<void>::Failure(asset.Error());
                return;
            }

            auto level = asset.Value().Get();
            read = level ? function(*level.Value()) : Result<void>::Failure(level.Error());
        });
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        return read;
    }

    // cell의 준비다(없으면 pending_.Size()).
    usize Find(uint32 cell) const noexcept;

    Allocator& allocator_;
    LevelLoader& loader_;
    // 엔진 없이 만든 World면 null이다.
    Engine* engine_ = nullptr;
    SoftObjectRef<LevelAsset> map_;
    // 셀 표를 읽는 동안과 셀을 준비하는 동안 레벨 에셋을 붙잡는다.
    AssetLease lease_;
    Array<UniquePtr<Pending>> pending_;
};

} // namespace rocks
