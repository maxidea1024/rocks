#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainTargetRequest.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>

namespace rocks {

class TerrainCommandReport;
class TerrainEditorWorldService;
class TerrainTargetStore;
class TerrainToolTarget;
struct RenderTargetWriteTarget;
struct TerrainFileSize;

namespace editor {

class EditorAssetSession;
class EditorLevelSession;

} // namespace editor

// 열린 레벨의 지형과 render target 사이에서 높이와 weight를 주고받는다(Docs/Design/Terrain 17.7절).
// 요청은 한 번에 하나이고 프레임마다 Update로 나아간다. 결과와 까닭은 output에 쓴다.
//
// 가져오기는 undo 하나가 된다. 내보낸 render target은 Detach까지 잡고 있는다: 놓으면 내용이 GPU
// 텍스처와 함께 사라진다.
//
// 사용 예:
//   TerrainTargetTransfer transfer(service, store, output);
//   auto started = transfer.Start(Move(request));        // Busy면 앞의 것이 도는 중이다
//   ... 프레임마다 ...
//   transfer.Update({.levels = levels, .assets = assets, .isTryout = isTryout});
//   ... 셸이 떨어질 때 ...
//   transfer.Detach();
//
// 수명: service, store, output의 context가 더 오래 산다. 게임 스레드 전용이다.
class TerrainTargetTransfer final {
public:
    // Update가 보는 에디터의 지금 상태다. 부르는 동안만 빌린다.
    struct Scene {
        editor::EditorLevelSession* levels = nullptr;
        editor::EditorAssetSession* assets = nullptr;
        bool isTryout = false;
    };

    TerrainTargetTransfer(TerrainEditorWorldService& service, TerrainTargetStore& store,
                          const CommandletOutput& output) noexcept;
    // Detach를 부른다.
    ~TerrainTargetTransfer();

    TerrainTargetTransfer(const TerrainTargetTransfer&) = delete;
    TerrainTargetTransfer& operator=(const TerrainTargetTransfer&) = delete;

    // 요청을 받아 둔다. 검사는 다음 Update가 한다. 오류: 앞의 요청이 도는 중이면 Busy.
    Result<void> Start(TerrainTargetRequest&& request) noexcept;

    // 요청이 끝나지 않았는지다.
    bool IsBusy() const noexcept {
        return step_ != Step::Idle;
    }

    // 요청을 할 수 있는 데까지 진행한다. 요청이 없으면 아무것도 하지 않는다.
    void Update(const Scene& scene) noexcept;

    // 도는 요청을 그만두고 잡은 render target을 모두 놓는다.
    void Detach() noexcept;

private:
    enum class Step : uint8 {
        Idle,
        // Update를 기다린다.
        Requested,
        // render target의 텍스처를 기다린다.
        Loading,
        // 읽은 값을 기다린다.
        Reading,
        // 값이 왔고, 열린 Transaction이 닫히기를 기다린다.
        Applying,
        Finished
    };

    bool IsImport() const noexcept {
        return IsTerrainTargetImport(request_.operation);
    }

    bool IsWeights() const noexcept {
        return IsTerrainTargetWeights(request_.operation);
    }

    // 아래 함수는 종료 코드를 돌려준다(TerrainCommandReport). 성공이 아니면 까닭을 이미 썼고 요청은
    // 끝난다. 오류는 출력 실패와 할당 실패다.
    Result<int32> Advance(const TerrainCommandReport& report, const Scene& scene) noexcept;
    Result<int32> CheckScene(const TerrainCommandReport& report, const Scene& scene) const noexcept;
    Result<int32> Begin(const TerrainCommandReport& report, const Scene& scene) noexcept;
    Result<int32> FindTarget(const TerrainCommandReport& report,
                             editor::EditorAssetSession& assets) noexcept;
    Result<int32> ChooseTerrain(const TerrainCommandReport& report,
                                editor::EditorLevelSession& levels) noexcept;
    Result<int32> Prepare(const TerrainCommandReport& report, const Scene& scene) noexcept;
    Result<int32> CheckTarget(const TerrainCommandReport& report,
                              const RenderTargetWriteTarget& target) const noexcept;
    // 고른 지형과 layer가 아직 있는지 보고 지형의 정점 사각형을 extent에 준다.
    Result<int32> CheckTerrain(const TerrainCommandReport& report, const TerrainToolTarget& tool,
                               IntRect& extent) const noexcept;
    Result<int32> CheckWeightSize(const TerrainCommandReport& report, const TerrainFileSize& target,
                                  const IntRect& extent) const noexcept;
    Result<int32> Export(const TerrainCommandReport& report, TerrainToolTarget& tool,
                         const IntRect& extent, const RenderTargetWriteTarget& target) noexcept;
    // 지형의 vertices를 target의 형식으로 bytes에 담는다.
    Result<void> EncodeTerrain(TerrainToolTarget& tool, const IntRect& vertices,
                               const RenderTargetWriteTarget& target,
                               Array<uint8>& bytes) const noexcept;
    Result<void> WriteTarget(const TerrainFileSize& size, Span<const uint8> bytes) noexcept;
    Result<int32> Receive(const TerrainCommandReport& report) noexcept;
    Result<int32> Apply(const TerrainCommandReport& report, const Scene& scene) noexcept;
    Result<int32> Import(const TerrainCommandReport& report, TerrainToolTarget& tool,
                         const IntRect& extent) noexcept;

    // 내보낸 render target을 Detach까지 잡는다. 이미 잡았으면 이번 것은 놓는다.
    void Hold() noexcept;
    // 요청이 잡은 것을 놓고 다음 요청을 받는다.
    void End() noexcept;

    TerrainEditorWorldService& service_;
    TerrainTargetStore& store_;
    CommandletOutput output_;
    Step step_ = Step::Idle;
    TerrainTargetRequest request_;
    // 아래는 Begin이 정한다. 기다리는 동안 레벨이 바뀔 수 있어 객체 대신 번호를 기억한다.
    uint64 generation_ = 0;
    AssetId target_;
    bool isAcquired_ = false;
    Guid terrainGuid_{};
    Guid layerGuid_{};
    AssetId paintLayer_;
    // 병합한 값을 내보낸다(edit layer를 고르지 않았다).
    bool isMerged_ = false;
    String terrainName_{TerrainAllocator()};
    String layerName_{TerrainAllocator()};
    Optional<uint64> readNumber_;
    RenderTargetRead read_;
    // 내보내고 잡고 있는 render target이다. 하나에 한 번이다.
    Array<AssetId> held_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
