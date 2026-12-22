#pragma once

#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/TypeKey.h>
#include <Engine/Engine.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <SaveGame/SaveDataContent.h>
#include <SaveGame/SaveSlot.h>
#include <SaveGame/SaveSlotStore.h>
#include <SaveGame/SaveTicket.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

class FileSaveSlotStore;
class SaveRequestQueue;

// `save.*` CVar(`save.directory`)를 등록하고 콘솔 이름 영역 `save`를 더한다(이미 있으면 그대로).
// 모듈 RegisterSettings가 부르고, 호스트 없이 설정 문맥을 만드는 시험도 부른다. 오류는
// ConfigContext::Register·RegisterConsoleRegion과 같다.
ROCKS_SAVEGAME_API Result<void> RegisterSaveGameSettings(config::ConfigContext& context) noexcept;

// 저장 폴더를 정할 때 보는 값이다(Docs/Design/SaveGame.ko.md SV-D8).
struct SaveDirectoryInputs {
    // `save.directory`다. 비지 않았으면 이것을 그대로 쓴다.
    StringView configured;
    // 프로젝트 폴더다. 없는 실행이면 비어 있다.
    StringView projectDirectory;
    // OS의 사용자 데이터 폴더다.
    StringView userDataDirectory;
    // 사용자 데이터 폴더 아래에 둘 이름이다(프로젝트 이름, 없으면 실행 파일 이름).
    StringView applicationName;
    // Release 빌드인지다. 배포한 게임은 설치 폴더에 쓰지 않는다.
    bool release = false;
};

// 저장 폴더를 out에 쓴다. 폴더는 만들지 않는다. 오류: 쓸 값이 없으면 InvalidArgument, 할당 실패.
ROCKS_SAVEGAME_API Result<void> ResolveSaveDirectory(const SaveDirectoryInputs& inputs,
                                                     String& out) noexcept;

// 읽은 저장이다.
struct LoadedSave {
    explicit LoadedSave(Allocator& allocator) noexcept : issues(allocator) {
    }

    // 만든 객체다. 쥐고 있는 동안 GC가 회수하지 않는다.
    RootRef<SaveData> data;
    // 저장 시각과 저장할 때의 데이터 버전이다.
    SaveDescription description;
    // 본 파일이 없거나 깨져 백업에서 읽었다. 마지막 저장보다 한 번 앞의 내용이다. 플레이어에게
    // 알릴 만한 일이다.
    bool restoredFromBackup = false;
    // 저장한 뒤 클래스가 바뀌어 기본값이 된 필드다.
    SaveDataIssues issues;
};

using SaveWrittenCallback = Function<void(Result<SaveWriteOutcome>&&)>;
using SaveLoadedCallback = Function<void(Result<LoadedSave>&&)>;
// Exists는 저장이 있으면, Delete는 지운 것이 있으면 참을 받는다.
using SaveFoundCallback = Function<void(Result<bool>&&)>;
using SaveListCallback = Function<void(Result<Array<SaveSlotInfo>>&&)>;

// 게임 진행을 슬롯에 저장하고 읽는 엔진 Subsystem이다(UE UGameplayStatics의 SaveGameToSlot 계열 —
// Docs/Design/SaveGame.ko.md 6절). 파일 일은 전용 IO 스레드가 요청한 순서대로 하므로 게임 프레임을
// 막지 않고, 저장 바로 뒤에 요청한 읽기는 그 저장의 내용을 본다. 결과는 프레임 시작(World Tick
// 전)에 콜백으로 온다.
//
// 호스트 연결:
//   const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType(),
//                                             SaveGameSubsystem::Type()};
//   engineConfig.subsystems = subsystems;
//   engineConfig.settings = &hostSettings.Context();   // 필수 — save.directory를 읽는다
//
// 사용 예:
//   SaveGameSubsystem* saves = engine.GetSubsystem<SaveGameSubsystem>();
//   // 저장: 돌아온 뒤 hero를 고쳐도 저장 내용은 그대로다.
//   if (auto saved = saves->Save(world.Objects(), hero.Handle(), SaveSlot{"Main"}); !saved) { ... }
//   // 읽기: 티켓을 멤버로 둔다. 이 객체가 사라지면 콜백은 오지 않는다.
//   auto onLoaded = SaveLoadedCallback::TryCreate(allocator, [this](Result<LoadedSave>&& loaded) {
//       if (loaded) {
//           progress_ = Move(loaded.Value().data);
//       } else if (loaded.Error() == ErrorCode::NotFound) {
//           StartNewGame();        // 저장이 없다
//       } else if (loaded.Error() != ErrorCode::Cancelled) {   // World나 엔진이 끝나는 중이 아니다
//           ShowDamagedSave();     // 새 저장으로 덮지 않는다
//       }
//   });
//   auto ticket = saves->Load(world.Objects(), SaveSlot{"Main"},
//                             {.expectedType = ObjectTypeIdOf<HeroSave>()},
//                             Move(onLoaded.Value()));
//   loading_ = Move(ticket.Value());
//
// 요청 함수의 공통 오류: 슬롯 이름이 규칙에 어긋나거나 콜백이 비면 InvalidArgument, 엔진 종료의
// CompleteInFlightWork 뒤는 ShuttingDown, 할당 실패. 이때 콜백은 부르지 않는다. 저장소의
// 오류(SaveSlotStore)는 콜백이 받는다.
//
// 콜백이 붙잡는 것: World 객체의 RootRef나 Borrow를 콜백에 담지 않는다. 결과가 오기 전에 World가
// 끝나면 그 보유 때문에 World 정리와 엔진 종료가 Busy로 멈춘다. WeakObjectRef나 자기 자신(티켓을
// 멤버로 둔 객체)을 담는다.
//
// 종료: 엔진이 끝날 때 받아 둔 저장과 지우기를 모두 끝낸다. EndPlay나 OnEngineShutdown에서 한
// 마지막 저장도 파일에 남는다. 결과를 전하지 못한 읽기는 이미 읽었더라도 Cancelled다.
//
// 스레드: 게임 스레드 전용이다. 콜백 안에서 새 요청을 해도 된다. Load의 콜백은 객체를 만든
// Registry의 접근 문맥 안에서 부르므로 받은 객체를 바로 쓸 수 있다.
class ROCKS_SAVEGAME_API SaveGameSubsystem final : public EngineSubsystem {
public:
    static EngineSubsystemType Type() noexcept;

    // allocator는 요청과 내용을 할당한다. IO 스레드도 쓰므로 스레드 안전해야 한다(엔진 allocator).
    explicit SaveGameSubsystem(Allocator& allocator) noexcept;
    ~SaveGameSubsystem() override;
    SaveGameSubsystem(const SaveGameSubsystem&) = delete;
    SaveGameSubsystem& operator=(const SaveGameSubsystem&) = delete;

    // 저장 폴더를 정하고 IO 스레드를 연다. 폴더는 첫 저장 때 만든다. 오류(Error 로그): 엔진 설정
    // 문맥이 없거나 폴더를 정할 수 없으면 InvalidArgument, 스레드 만들기 실패, 할당 실패.
    Result<void> Initialize(Engine& engine) noexcept override;

    // 끝난 요청의 결과를 전한다.
    void OnFrameBegin(Engine& engine) noexcept override;

    // 그 World에 객체를 만들 읽기를 취소한다(콜백은 Cancelled).
    void OnWorldDestroyed(Engine& engine, World& world) noexcept override;

    // 저장과 지우기를 끝까지 하고 남은 결과를 전한다.
    Result<void> CompleteInFlightWork(Engine& engine) noexcept override;

    void Deinitialize(Engine& engine) noexcept override;

    // data를 slot에 저장한다. 객체는 이 호출 안에서 byte로 바꾼다. 결과를 콜백으로 받는다. 바꾸지
    // 못한 오류(EncodeSaveData)는 바로 돌려준다.
    Result<SaveTicket> Save(ObjectRegistry& registry, ObjectHandle data, const SaveSlot& slot,
                            SaveWrittenCallback&& callback) noexcept;

    // 결과를 받지 않는 저장이다. 파일에 쓰지 못하면 Error 로그를 남긴다.
    Result<void> Save(ObjectRegistry& registry, ObjectHandle data, const SaveSlot& slot) noexcept;

    // slot을 읽어 registry에 객체를 만든다. 콜백의 오류: 저장이 없으면 NotFound, 백업까지 깨졌으면
    // CorruptData, 그 밖은 SaveSlotStore::Read와 DecodeSaveData의 오류, World가 끝났거나 엔진이
    // 끝나면 Cancelled다. registry는 World의 것이거나 요청이 끝날 때까지 살아 있어야 한다.
    // registry의 정리가 이미 시작됐으면 요청을 받지 않고 ShuttingDown이다.
    Result<SaveTicket> Load(ObjectRegistry& registry, const SaveSlot& slot,
                            const SaveDataLoadOptions& options,
                            SaveLoadedCallback&& callback) noexcept;

    // slot에 저장이 있는지 본다. 깨진 저장도 있는 것이다.
    Result<SaveTicket> Exists(const SaveSlot& slot, SaveFoundCallback&& callback) noexcept;

    // slot의 저장과 백업을 지운다. 되돌릴 수 없다.
    Result<SaveTicket> Delete(const SaveSlot& slot, SaveFoundCallback&& callback) noexcept;

    // user의 슬롯 목록을 소문자 이름 순으로 받는다. 내용은 읽지 않는다.
    Result<SaveTicket> List(uint32 user, SaveListCallback&& callback) noexcept;

    // 지금까지 요청한 저장이 파일에 닿을 때까지 게임 스레드를 막는다. 다음 프레임이 없을 수 있는
    // 때(모바일 앱이 배경으로 감)에만 쓴다. 결과는 여전히 다음 프레임 시작에 온다. 오류: 종료
    // 뒤는 ShuttingDown.
    Result<void> Flush() noexcept;

    // 저장 폴더다(Initialize 뒤).
    StringView Directory() const noexcept;

private:
    Result<void> ResolveDirectory(Engine& engine, String& out) const noexcept;
    Result<void> SubmitSave(ObjectRegistry& registry, ObjectHandle data, const SaveSlot& slot,
                            SaveWrittenCallback&& callback, SaveTicket* ticket) noexcept;
    // 요청을 줄에 세우고 티켓을 준다.
    template <class Request, class... Args>
    Result<SaveTicket> Submit(Args&&... args) noexcept;

    Allocator& allocator_;
    UniquePtr<FileSaveSlotStore> store_;
    // 저장소를 쓰므로 store_보다 먼저 소멸한다. 종료 뒤에는 닫혀 새 요청을 받지 않는다.
    UniquePtr<SaveRequestQueue> queue_;
};

} // namespace rocks

// 게임 모듈이 GetSubsystem<SaveGameSubsystem>()으로 찾으므로 모듈 사이에 같은 키를 export한다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::SaveGameSubsystem, ROCKS_SAVEGAME_API)
