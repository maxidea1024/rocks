#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRefs.h>
#include <SaveGame/SaveGameSubsystem.h>
#include <SaveGame/SaveTicket.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ScriptRuntime;
class WorldSaveEngineSubsystem;

// 스크립트가 더 쥐지 않는 저장 객체를 프레임 끝 몇 번마다 놓는지다(SV-D19).
inline constexpr uint32 ScriptSaveCollectInterval = 60;

// Sparks 저장 bridge다(Docs/Design/SaveGame.ko.md 8절): ScriptSession 하나의 확장으로 runtime에
// 언어 함수 `Saves.*`와 host 값 종류 `SaveRequest`(저장 요청 handle)를 넣는다.
// - 요청: 파일 일은 SaveGameSubsystem이 한다. 끝나면 프레임 시작에 VM의 기다림을 깨운다. handle을
//   놓으면 결과만 받지 않고, 저장과 지우기는 끝까지 한다.
// - 객체: `New`·`Load`·`LoadOrNew`가 만든 객체는 스크립트 값이 가리키는 동안 bridge가 루트로 쥔다.
//   스크립트의 객체 필드는 약한 참조라 bridge가 쥐지 않으면 GC가 회수한다(SV-D19).
// - 오류: 슬롯 이름이 틀리면 `Error.InvalidArgument`, 저장이 없으면 `NotFound`, 새 엔진의 형식이면
//   `Unsupported`, 그 밖의 읽기 실패는 `LoadFailed`, 쓰기·지우기·목록 실패는 `Failed`다. 원인은
//   Warning 로그에 남긴다(SV-D18). 읽은 객체의 `OnLoaded` 재정의가 fault로 끝나면 `LoadFailed`,
//   저장할 객체의 `DataVersion` 재정의가 fault로 끝나면 `Failed`다(SV-D21).
// - World 상태(SV-D38): `CaptureWorld`는 묶인 World의 상태를 저장 객체에 담고 결과를 바로 준다.
//   `RestoreWorld`는 저장 객체의 상태를 다음에 여는 World에 맡긴다. 요청 handle을 놓거나 World를
//   옮겨도 맡긴 것은 남는다.
//
// 사용 예:
//   ScriptSaveBridge saves(engine.GetSubsystem<SaveGameSubsystem>(),
//                          engine.GetSubsystem<WorldSaveEngineSubsystem>());
//   (void)session.AddExtension(saves.Extension());   // session BindWorld 전에
//
// subsystem이 null이면(쿠킹·레벨 편집) 모듈은 링크되고 요청은 `Failed`로 바로 끝난다. `New`는 된다.
// `CaptureWorld`는 World에 WorldSaveSubsystem이 있으면 엔진 subsystem 없이도 된다.
//
// 수명: subsystem은 bridge보다, bridge는 session보다 오래 산다. 한 bridge는 session 하나 전용이다.
// 스레드: 게임 스레드 전용이다.
class ROCKS_SCRIPTSAVE_API ScriptSaveBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptSave";

    // worldSaves는 `RestoreWorld`만 쓴다. null이면 그 요청이 `Failed`다.
    explicit ScriptSaveBridge(SaveGameSubsystem* saves,
                              WorldSaveEngineSubsystem* worldSaves = nullptr) noexcept;
    ~ScriptSaveBridge();
    ScriptSaveBridge(const ScriptSaveBridge&) = delete;
    ScriptSaveBridge& operator=(const ScriptSaveBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    // 루트로 쥔 저장 객체 수다(시험·진단).
    usize ObjectCount() const noexcept {
        return objectIndex_.Count();
    }

    // 살아 있는 요청 handle 수다(시험·진단 — 끝났지만 아직 놓이지 않은 요청 포함).
    usize RequestCount() const noexcept {
        return requestCount_;
    }

    // 스크립트 값에 더 없는 저장 객체의 루트를 놓는다. 프레임 끝 통지가 부르고 시험도 부른다.
    // 실패: install 전·runtime이 닫힘·VM 실행 중은 WrongContext.
    Result<void> Collect() noexcept;

    // 확장 install이다(ScriptSessionInstall). 다른 session이면 InvalidArgument, 등록 실패는 그
    // 오류이고 reason에 영어 한 줄 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

private:
    // 요청의 종류다. 실패 코드와 로그 문구를 정한다.
    enum class Operation : uint8 {
        Load,
        LoadOrNew,
        Save,
        Exists,
        Delete,
        List,
        RestoreWorld
    };

    // WorldSaveEngineSubsystem의 콜백이 쥐는 자리다. 그 콜백은 티켓이 없어 거둘 수 없으므로
    // bridge가 끝날 때 여기를 비운다.
    struct RestoreLink {
        ScriptSaveBridge* bridge = nullptr;
    };

    // 요청 테이블 칸이다. ticket을 놓으면 콜백이 오지 않으므로 콜백은 칸 번호만 쥔다.
    struct RequestSlot {
        RequestSlot() noexcept;
        SaveTicket ticket;
        // 슬롯 이름이다(로그).
        String slot;
        // 읽을 클래스다(Load·LoadOrNew).
        TypeId type;
        // 끝난 결과다. buffer는 참조 하나를 쥔다.
        sparks::VmLoadOutcome outcome;
        uint32 generation = 1;
        Operation operation = Operation::Load;
        bool used = false;
        bool done = false;
        bool taken = false;
    };

    // 루트로 쥔 저장 객체다. value는 그 객체의 VM handle이다.
    struct ObjectSlot {
        RootRef<SaveData> object;
        uint64 value = 0;
        bool marked = false;
    };

    struct ValueHash {
        uint64 operator()(uint64 value) const noexcept;
    };

    // host 값 종류 `SaveRequest`의 연산이다(ScriptHostValueQuery·ScriptHostValueOps).
    static bool IsLiveRequest(void* context, uint64 index) noexcept;
    static void ReleaseRequest(void* context, uint64 index) noexcept;
    static sparks::VmHost::LoadState WatchRequest(void* context, uint64 index, bool take,
                                                  sparks::VmLoadOutcome& out) noexcept;
    static bool RequestProgress(void* context, uint64 index, double& out) noexcept;
    // `Saves.*` 언어 함수다(ScriptLanguageFunction). bind 값은 함수 번호와 클래스 번호다.
    static Result<uint64> Bind(void* context, StringView name, StringView descriptor,
                               TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind Call(void* context, uint64 value, sparks::VmHostCall& call) noexcept;
    // runtime 수명 통지다(ScriptRuntimeListener).
    static void OnFrameEnd(void* context, ScriptRuntime& runtime) noexcept;
    static void OnWorldEnding(void* context, ScriptRuntime& runtime) noexcept;
    static void OnClosed(void* context, ScriptRuntime& runtime) noexcept;

    sparks::VmFaultKind CallNew(TypeId type, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallSaveAndForget(ObjectHandle data, StringView slot) noexcept;
    // 묶인 World의 상태를 data에 담고 `Result<void>`를 call의 Scalar 0번에 쓴다.
    sparks::VmFaultKind CallCaptureWorld(ObjectHandle data, sparks::VmHostCall& call) noexcept;
    // 요청을 만들고 handle을 call의 Ref 0번에 둔다. data는 Save와 RestoreWorld만 쓴다.
    sparks::VmFaultKind CallRequest(Operation operation, TypeId type, ObjectHandle data,
                                    StringView slot, sparks::VmHostCall& call) noexcept;
    // subsystem에 요청을 낸다. 받지 않으면 그 오류다.
    Result<SaveTicket> Submit(uint32 index, ObjectHandle data) noexcept;
    // data의 World 상태를 맡긴다. 끝나면 요청 index가 끝난다. 맡지 못하면 그 오류다.
    Result<void> SubmitRestore(uint32 index, ObjectHandle data) noexcept;

    // 새 저장 객체를 만들고 VM handle을 준다. VM 실행 중이면 spawn 범위에서 만든다.
    Result<uint64> CreateObject(TypeId type) noexcept;
    // 객체를 루트로 쥐고 VM handle을 준다. 이미 쥔 객체면 그대로다.
    Result<uint64> KeepObject(RootRef<SaveData>&& object) noexcept;
    // 읽은 객체의 `@edit(Min, Max)` 필드를 범위 안으로 고친다(SV-D20 —
    // SaveDataLoadOptions::beforeLoaded).
    static Result<void> BeforeLoaded(void* context, ObjectHandle object) noexcept;
    // `OnLoaded` 재정의가 끝까지 돌았는지 본다(SV-D21 — SaveDataLoadOptions::afterLoaded).
    static Result<void> AfterLoaded(void* context, ObjectHandle object) noexcept;
    // 저장하기 전에 `DataVersion` 재정의가 값을 주는지 본다(SV-D21).
    Result<void> CheckDataVersion(ObjectHandle data) noexcept;

    // 요청의 결과다. 어느 것이든 기다리는 실행을 깨운다.
    void FinishLoad(uint32 index, Result<LoadedSave>&& loaded) noexcept;
    void FinishList(uint32 index, Result<Array<SaveSlotInfo>>&& listed) noexcept;
    void Succeed(uint32 index, const sparks::VmLoadOutcome& outcome) noexcept;
    void SucceedEmpty(uint32 index) noexcept;
    void Fail(uint32 index, ErrorCode error) noexcept;
    // 슬롯 이름이 규칙에 어긋난 요청을 끝낸다. 이름 오류는 여기서만 스크립트에 알린다(SV-D18).
    void FailName(uint32 index) noexcept;
    void FinishFailed(uint32 index, sparks::VmScriptError code) noexcept;
    void NotifyDone(uint32 index) noexcept;
    // subsystem이 없다고 한 번 알린다.
    void ReportMissing() noexcept;
    // World 상태를 다룰 subsystem이 없다고 한 번 알린다.
    void ReportMissingWorldSave() noexcept;

    void MarkObject(uint64 value) noexcept;
    // 마지막 칸을 이 자리로 옮긴다.
    void ForgetObject(usize at) noexcept;

    RequestSlot* FindRequest(uint64 index) noexcept;
    Result<uint32> AcquireRequest() noexcept;
    void FreeRequest(uint32 index) noexcept;
    void ReleaseObjects() noexcept;
    void ReleaseAll() noexcept;

    SaveGameSubsystem* saves_ = nullptr;
    WorldSaveEngineSubsystem* worldSaves_ = nullptr;
    // 끝나지 않은 RestoreWorld의 콜백과 나눠 쥔다. 처음 쓸 때 만든다.
    SharedPtr<RestoreLink> restoreLink_;
    ScriptSession* session_ = nullptr;
    ScriptRuntime* runtime_ = nullptr;
    Array<RequestSlot> requests_;
    Array<uint32> freeRequests_;
    Array<ObjectSlot> objects_;
    // VM handle → objects_ 번호다.
    HashMap<uint64, uint32, ValueHash> objectIndex_;
    // 묶은 `T`들이다(bind 값이 이 번호를 가리킨다).
    Array<TypeId> types_;
    usize requestCount_ = 0;
    uint32 framesSinceCollect_ = 0;
    // BeforeLoaded가 적은 그 객체의 재정의 실패 수다(AfterLoaded가 견준다).
    uint32 failuresBeforeLoaded_ = 0;
    bool missingReported_ = false;
    bool missingWorldSaveReported_ = false;
};

} // namespace rocks
