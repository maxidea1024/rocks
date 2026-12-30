#pragma once

#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Engine/Engine.h>
#include <SaveGame/SaveData.h>

namespace rocks {

class WorldSaveSubsystem;

namespace world_save {
struct PendingWorldRestore;
} // namespace world_save

using WorldRestoreCallback = Function<void(Result<void>)>;

// 저장에 담긴 World 상태를 다음에 여는 World에 넘겨주는 엔진 Subsystem이다
// (Docs/Design/SaveGame.ko.md 7.1절 SV-D32). 담는 쪽은 WorldSaveSubsystem::Capture다.
//
// Restore는 저장에서 상태를 복사하고, 게임이 만들었던 prefab을 미리 올린다. 끝나면 콜백이 온다. 그
// 뒤 처음 여는 World가 상태를 가져가고, 자기 주 레벨의 것이 있으면 그대로 되돌린다. 없으면 평범하게
// 열린다. 이미 열린 World는 바뀌지 않는다. 클라이언트 World를 열면 경고를 남기고 버린다.
//
// 호스트 연결(EngineAssetsSubsystem보다 뒤에 둔다):
//   const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType(),
//                                             SaveGameSubsystem::Type(),
//                                             WorldSaveEngineSubsystem::Type()};
//
// 사용 예(슬롯에서 읽은 hero로 맵을 연다):
//   auto* worldSaves = engine.GetSubsystem<WorldSaveEngineSubsystem>();
//   auto onRestored = WorldRestoreCallback::TryCreate(allocator, [this](Result<void> restored) {
//       if (restored) {
//           OpenMap(savedMap_);
//       } else if (restored.Error() != ErrorCode::Cancelled) {
//           ShowDamagedSave();
//       }
//   });
//   if (auto started = worldSaves->Restore(hero, Move(onRestored.Value())); !started) { ... }
//
// 스레드: 게임 스레드 전용이다. 콜백 안에서 새 Restore를 불러도 된다.
class ROCKS_WORLDSAVE_API WorldSaveEngineSubsystem final : public EngineSubsystem {
public:
    static EngineSubsystemType Type() noexcept;

    explicit WorldSaveEngineSubsystem(Allocator& allocator) noexcept;
    ~WorldSaveEngineSubsystem() override;
    WorldSaveEngineSubsystem(const WorldSaveEngineSubsystem&) = delete;
    WorldSaveEngineSubsystem& operator=(const WorldSaveEngineSubsystem&) = delete;

    Result<void> Initialize(Engine& engine) noexcept override;
    // 끝난 Restore의 결과를 전한다.
    void OnFrameBegin(Engine& engine) noexcept override;
    // 진행 중인 Restore를 취소하고 맡아 둔 상태를 버린다.
    void BeginShutdown(Engine& engine) noexcept override;
    void Deinitialize(Engine& engine) noexcept override;

    // data의 World 상태를 맡긴다. data는 이 호출 안에서 복사한다. 결과는 늘 뒤 프레임의 시작에
    // 콜백으로 온다. 앞선 Restore는 새것이 대신한다: 끝나지 않았으면 그 콜백이 Cancelled를 받고,
    // 끝났지만 아직 World가 가져가지 않았으면 버린다. 올리지 못한 prefab은 Warning을 남기고
    // 넘어간다.
    //
    // 오류(콜백은 부르지 않고 앞선 Restore도 그대로다): 빈 콜백 InvalidArgument, 상태의 형식이
    // 틀리면 CorruptData, 다른 버전의 형식이면 Unsupported, 종료 중 ShuttingDown, 할당
    // 실패.
    Result<void> Restore(const SaveData& data, WorldRestoreCallback&& callback) noexcept;

    // 앞선 Restore를 없던 일로 한다. 끝나지 않았으면 그 콜백이 다음 프레임에 Cancelled를 받는다.
    // 없으면 아무것도 하지 않는다.
    void CancelRestore() noexcept;

    // Restore가 prefab을 올리는 중이거나 결과를 아직 전하지 않았는지다.
    bool IsRestoring() const noexcept {
        return loading_.Get() != nullptr;
    }

    // 끝난 Restore를 아직 어느 World도 가져가지 않았는지다.
    bool HasPendingState() const noexcept {
        return pending_.Get() != nullptr;
    }

private:
    friend class WorldSaveSubsystem;

    struct Loading;

    // 맡아 둔 상태를 World에 넘긴다. 없으면 null이다.
    UniquePtr<world_save::PendingWorldRestore> TakePending() noexcept;
    // 주 레벨을 열지 못하고 끝난 World가 돌려준다. 그 사이 새 Restore가 있었으면 버린다.
    void GiveBack(UniquePtr<world_save::PendingWorldRestore>&& pending) noexcept;

    Result<void> RequestPrefabs(const SharedPtr<Loading>& loading,
                                const Array<Guid>& prefabs) noexcept;
    void StopLoading() noexcept;

    Allocator& allocator_;
    Engine* engine_ = nullptr;
    SharedPtr<Loading> loading_;
    UniquePtr<world_save::PendingWorldRestore> pending_;
    // 새 Restore나 CancelRestore에 밀려난 콜백이다. 다음 프레임에 Cancelled를 받는다.
    Array<WorldRestoreCallback> cancelled_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::WorldSaveEngineSubsystem, ROCKS_WORLDSAVE_API)
