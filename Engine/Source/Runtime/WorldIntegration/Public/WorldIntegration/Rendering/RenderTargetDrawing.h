#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/RenderIds.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Rendering/RenderTargetDrawQueue.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>

namespace rocks::render {

struct RendererFramePacket;
struct RenderTargetDrawRequest;

} // namespace rocks::render

namespace rocks {

class FrameArena;
class RenderSceneConnection;
class RenderTargetScene;
class RuntimeMaterialStore;
class World;

// World 하나가 머티리얼을 render target에 그리는 요청을 받아 packet에 싣고 끝낸다
// (Docs/Design/RenderTargetTexture 7장). 게임 코드는 이것이 아니라 RenderTargetScene의
// DrawMaterial, CancelDraw, Clear를 부른다.
//
// - 요청이 끝날 때까지 대상과 머티리얼의 사용자다.
// - 런타임 머티리얼은 부른 때의 값을 사본에 담아 그 사본으로 그린다. 사본과 머티리얼의 사용은
//   모아 두고 다시 쓰며, MaterialIdleFrames 동안 쓰지 않으면 놓는다. 프레임마다 그리는 머티리얼을
//   매번 렌더러에서 지우고 다시 더하지 않는다.
//
// 스레드: 게임 lane 전용이다. 수명: RenderTargetScene이 갖는다. 연결과 저장소는 Detach까지 산다.
class ROCKS_WORLDINTEGRATION_API RenderTargetDrawing {
public:
    static constexpr uint32 MaterialIdleFrames = 120;
    // 가장 오래된 요청이 이 프레임 수를 기다리면 Warning을 한 번 남긴다.
    static constexpr uint32 WaitWarningFrames = 600;

    RenderTargetDrawing(Allocator& allocator, RenderTargetScene& targets) noexcept;
    ~RenderTargetDrawing() noexcept;

    RenderTargetDrawing(const RenderTargetDrawing&) = delete;
    RenderTargetDrawing& operator=(const RenderTargetDrawing&) = delete;

    // 장면 연결을 잇는다. materials는 이 World의 저장소이고 이미 연결에 이어져 있다. world는 장면의
    // 시간을 읽을 때 쓴다(null이면 0초다).
    void Attach(RenderSceneConnection& connection, RuntimeMaterialStore& materials,
                const World* world) noexcept;
    // 연결을 떼기 전에 부른다. 남은 요청을 Cancelled로 끝내고 잡은 것을 모두 놓는다. callsDone이
    // 거짓이면(World를 닫는다) done을 부르지 않는다. 그 안에서 부른 Draw는 Unsupported다.
    void Detach(bool callsDone) noexcept;

    // RenderTargetScene::DrawMaterial, CancelDraw다.
    Result<uint64> Draw(const RenderTargetRef& target, const SceneMaterialRef& material,
                        RenderTargetDrawDone&& done) noexcept;
    // RenderTargetScene::DrawPasses다.
    Result<uint64> DrawPasses(const RenderTargetRef& target,
                              UniquePtr<RenderTargetPassSource>&& passes,
                              RenderTargetDrawDone&& done) noexcept;
    void Cancel(uint64 number) noexcept;
    // 지우기를 줄의 끝에 넣는다. 읽는 중인 대상은 기다린다. 오류: 대상을 쓸 수 없는
    // 까닭(WriteTarget — NotReady는 아니다), CapacityExceeded, 할당 실패.
    Result<void> Clear(const RenderTargetRef& target, const LinearColor& color) noexcept;
    // RenderTargetScene::Copy다.
    Result<void> Copy(const RenderTargetRef& destination, const RenderTargetRef& source) noexcept;
    // 끝나지 않은 요청이 있는가다. 그동안 lane 작업으로 쓰면 순서가 어긋난다.
    bool IsBusy() const noexcept {
        return queue_.LiveCount() != 0;
    }

    // --- 묶음(7.7절). RenderTargetScene의 같은 이름 함수다 ---
    Result<uint64> BeginGroup() noexcept;
    Result<void> EndGroup(RenderTargetDrawDone&& done) noexcept;
    void CancelGroup(uint64 number) noexcept;
    void Protect(const RenderTargetRef& target) noexcept;
    bool IsGroupOpen() const noexcept {
        return openGroup_ != 0;
    }

    // 열린 묶음의 첫 오류다. 열린 묶음이 없거나 오류가 없으면 None이다.
    ErrorCode GroupError() const noexcept;

    // 끝나지 않은 묶음이 있는가다. 읽기만 남았어도 참이다.
    bool HasGroups() const noexcept {
        return !groups_.IsEmpty();
    }

    // 열린 묶음에 올리기나 읽기를 넣는다. read는 붙잡아 둔 읽기의 번호이고, 실패하면 부른 쪽이
    // 놓는다. 오류: Clear와 같다.
    Result<void> QueueUpload(const RenderTargetRef& target, uint32 mipLevel,
                             const graphics::TextureRegion2D& region, uint64 rowPitch,
                             render::RenderBlob&& pixels) noexcept;
    Result<void> QueueRead(const RenderTargetRef& target, uint64 read) noexcept;
    // 열린 묶음 안에서 부른 일이 곧바로 실패했다. 묶음이 없으면 아무 일도 하지 않는다.
    void NoteGroupError(ErrorCode error) noexcept;

    // --- RenderSceneSubsystem이 부른다 ---
    // 지금 보낼 수 있는 요청을 packet에 싣고, 그릴 수 없는 요청을 끝낸다. 이 World의
    // packet.changes를 만든 뒤에 부른다. 오류: arena 할당 실패.
    Result<void> Build(FrameArena& arena, render::RendererFramePacket& packet) noexcept;
    void Commit(bool accepted) noexcept;
    // 렌더러의 결과 하나를 받는다(RenderTargetDrawTag의 값). 이 World의 요청이 아니면 거짓이다.
    bool Deliver(uint64 number, ErrorCode error, bool isWritten) noexcept;
    // lane이 통지를 잃었다.
    void LoseSent() noexcept;
    // 장치를 잃었다. 결과가 더 오지 않으므로 기다리던 것까지 모두 Destroyed로 끝낸다.
    void LoseDevice() noexcept;
    // 끝난 요청의 쓰기를 마치고 done을 부른다. 프레임마다 한 번, packet을 만들지 않는 동안 부른다.
    // done이 이 World의 연결을 떼도 된다.
    void RunFinished() noexcept;

private:
    // 렌더러에 올려 둔 머티리얼 하나다.
    struct HeldMaterial {
        SceneMaterialRef material;
        // 런타임 사본의 부모다(에셋이면 null).
        AssetId parent;
        render::RenderMaterialId id;
        // 쓰는 요청 수다. 사본은 0이나 1이다.
        uint32 users = 0;
        uint32 idleFrames = 0;
    };

    // 알린 실패다. 같은 것을 되풀이해 알리지 않는다.
    struct Failure {
        RenderTargetRef target;
        SceneMaterialRef material;
        ErrorCode error = ErrorCode::None;

        bool operator==(const Failure&) const noexcept = default;
    };

    struct Group {
        uint64 number = 0;
        // 첫 오류다.
        ErrorCode error = ErrorCode::None;
        Array<uint64> reads;
        RenderTargetDrawDone done;
    };

    // 쓸 대상이다. Material과 Passes면 블렌드하며 그릴 수 있는지, Copy면 2D인지도 본다.
    // 오류: 7.1절의 표, 대상을 읽는 중이면 NotReady.
    Result<RenderTargetWriteTarget> OpenTarget(const RenderTargetRef& target,
                                               RenderTargetDrawQueue::Kind kind) const noexcept;
    // 머티리얼이 아닌 요청을 줄에 넣는다. entry의 kind, target과 그 종류의 값이 차 있다. number를
    // 주면 요청의 번호를 적는다.
    Result<void> AddEntry(RenderTargetDrawQueue::Entry&& entry, uint64* number = nullptr) noexcept;
    // 열린 묶음이 지키는 대상인가다. 그러면 Warning을 남긴다.
    bool IsProtected(const RenderTargetRef& target) const noexcept;
    Group* FindGroup(uint64 number) noexcept;
    // 묶음의 첫 오류를 적고, 보내지 않은 요청을 버린다.
    void FailGroup(uint64 number, ErrorCode error) noexcept;
    // group의 읽기를 모두 놓는다.
    void DropReads(const Group& group) noexcept;
    // limit보다 작은 번호의 묶음 가운데 다 끝난 것을 지우고 done을 부른다.
    void FinishGroups(uint64 limit) noexcept;
    // 맨 앞에 온 올리기와 읽기를 lane에 올린다. 하나라도 끝났으면 참이다.
    bool RunTransfers() noexcept;
    Result<void> RunTransfer(RenderTargetDrawQueue::Entry& entry) noexcept;
    // material로 그릴 렌더러 머티리얼을 잡는다. 런타임이면 지금 값을 담은 사본이다.
    Result<SceneMaterialRef> HoldMaterial(const SceneMaterialRef& material) noexcept;
    Result<usize> HoldCopy(RuntimeMaterialId source) noexcept;
    Result<usize> AddHeld(const SceneMaterialRef& material, AssetId parent) noexcept;
    HeldMaterial* FindHeld(const SceneMaterialRef& material) noexcept;
    void DropMaterial(const SceneMaterialRef& material) noexcept;
    // 렌더러에서 내린다.
    void ReleaseHeld(usize index) noexcept;
    // 요청을 지금 보낼 수 있는지 보고 out을 채운다. 오류: NotReady면 다음 프레임에 다시 보고, 그
    // 밖이면 그 오류로 끝낸다.
    Result<void> Prepare(RenderTargetDrawQueue::Entry& entry, FrameArena& arena,
                         render::RenderTargetDrawRequest& out) noexcept;
    Result<void> PrepareCopy(RenderTargetDrawQueue::Entry& entry,
                             const RenderTargetWriteTarget& target,
                             render::RenderTargetDrawRequest& out) noexcept;
    Result<void> PreparePasses(RenderTargetDrawQueue::Entry& entry, FrameArena& arena,
                               render::RenderTargetDrawRequest& out) noexcept;
    // 끝난 요청 하나를 마무리한다.
    void Finish(RenderTargetDrawQueue::Entry& entry, bool callsDone) noexcept;
    void ReportFailure(const RenderTargetDrawQueue::Entry& entry, ErrorCode error) noexcept;
    // 가장 오래된 요청이 기다린 프레임을 센다.
    void CountWait() noexcept;
    // 로그에 적을 머티리얼 에셋이다. 런타임 머티리얼이면 부모다.
    AssetId LoggedMaterial(const RenderTargetDrawQueue::Entry& entry) const noexcept;
    void FillTime(RenderTargetDrawQueue::Entry& entry) const noexcept;
    // packet을 만드는 동안 부르면 치명 오류다.
    void RequireClosedFrame() const noexcept;

    Allocator& allocator_;
    RenderTargetScene& targets_;
    RenderSceneConnection* connection_ = nullptr;
    RuntimeMaterialStore* materials_ = nullptr;
    const World* world_ = nullptr;
    RenderTargetDrawQueue queue_;
    Array<HeldMaterial> held_;
    Array<Failure> reported_;
    // 열린 묶음과, 끝냈지만 결과를 기다리는 묶음이다. 번호가 커지는 순서다.
    Array<Group> groups_;
    // 열린 묶음의 번호다(없으면 0).
    uint64 openGroup_ = 0;
    // 열린 묶음이 쓰지 못하는 대상이다.
    RenderTargetRef protected_;
    // 앞 프레임에 가장 오래된 요청의 번호와, 그 요청이 가장 앞에서 기다린 프레임 수다.
    uint64 waitedNumber_ = 0;
    uint32 waitedFrames_ = 0;
    // Detach 중이다. 새 요청을 받지 않는다.
    bool isClosing_ = false;
};

} // namespace rocks
