#pragma once

#include "Details/FoliagePieceChecks.h"
#include "FoliageEditorTypeSource.h"
#include "FoliageEditorWorld.h"
#include "Volumes/FoliageSpawnWorker.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FoliageOpenType;
struct FoliageSettings;

namespace editor {

class EditorModeManager;
class EditorWorldServices;
struct PanelServices;

} // namespace editor

// 편집 World마다 식생 편집의 상태를 갖는 서비스다(Docs/Design/Foliage 11.4절). 모드가 아니라 여기에
// 두는 까닭은, 모드를 끈 뒤에도 되돌리기가 고른 것을 바꾸기 때문이다. 저장하지 않은 타입의 편집도
// 여기서 화면에 보이고, 액터 타입을 고치면 놓인 액터를 새 값에 맞춘다(11.10절).
//
// 사용 예(모듈 Startup과 Shutdown):
//   auto token = service.Register(shell->WorldServices(), context.Lease());
//   ...
//   token.Value().Reset(); // 열린 World를 뗀다. 서비스보다 먼저 놓는다.
//
// 수명: 토큰을 이 객체보다 먼저 놓는다. 스레드: 게임 스레드 전용이다.
class FoliageEditorWorldService {
public:
    // 서비스 목록에 등록하는 이름이다(로그용).
    static constexpr StringView ServiceName = "FoliageEditor";

    FoliageEditorWorldService() noexcept = default;
    FoliageEditorWorldService(const FoliageEditorWorldService&) = delete;
    FoliageEditorWorldService& operator=(const FoliageEditorWorldService&) = delete;

    // services에 등록한다. 한 번만 부른다. 열린 편집 World가 있으면 그 자리에서 붙는다. 오류:
    // EditorWorldServices::Add의 오류, Open의 오류.
    Result<editor::EditorWorldServiceToken> Register(editor::EditorWorldServices& services,
                                                     ModuleLease lease) noexcept;

    // 셸 재료와 편집할 수 있는지를 묻는 곳이다. 없으면 레벨을 고치지 않는다. modes는 토큰보다 오래
    // 산다.
    void SetModes(editor::EditorModeManager& modes) noexcept {
        modes_ = &modes;
    }

    // 지금 열린 레벨을 고칠 수 있는지다. Tryout 중이거나 읽기 전용이면 거짓이다.
    bool CanEditLevel() const noexcept;

    // 지금 열린 레벨에 쓸 수 있는지다. CanEditLevel과 달리 Tryout 중에도 참이다. "시뮬레이션 결과
    // 남기기"는 Tryout 중에 편집 World의 바위를 옮긴다.
    bool CanWriteLevel() const noexcept;

    // 에셋 패키지가 바뀔 때마다 부를 함수다. 빈 목록이면 무엇이 바뀌었는지 모른다. 켜진 모드가 하나
    // 달고, 끝날 때 빈 것을 준다.
    void SetPackagesListener(Delegate<void(Span<const AssetId>)>&& listener) noexcept;

    // 열린 편집 World가 있어 액터 타입의 메시를 다시 뽑을 수 있는지다. Tryout 동안은 거짓이다.
    bool CanUpdatePieces() const noexcept;
    // types 가운데 클래스의 지금 메시와 다른 것을 되돌리기 하나로 고친다(UpdateFoliagePieces).
    // 고친 수를 준다. 오류: CanUpdatePieces가 거짓이면 NotReady, 타입을 열지 못함,
    // UpdateFoliagePieces의 오류.
    Result<usize> UpdatePieces(Span<const AssetId> types) noexcept;
    // 세부 정보의 줄이 보는 것이다.
    FoliagePieceChecks& Pieces() noexcept {
        return pieces_;
    }

    // 열린 편집 World의 식생 볼륨을 다시 뿌리고 지우는 것이다. 열린 World가 없거나 Tryout 동안은
    // null이다. 다음 Open이나 Close까지 유효하다.
    FoliageVolumeSession* Volumes() noexcept;

    // 열린 레벨에서 고른 Actor다. 컴포넌트가 섞일 수 있다. 다음에 고를 때까지 유효하다.
    Span<const ObjectHandle> SelectedActors() const noexcept;

    // world를 열었다. 서비스 목록이 부른다. 오류: 이미 열림 InvalidArgument, 할당 실패.
    Result<void> Open(World& world, editor::TransactionHistory& history) noexcept;

    // world를 닫는다. 모르는 World면 아무것도 하지 않는다.
    void Close(const World& world) noexcept;

    // world의 상태다. 없으면 null이다. 포인터는 다음 Open이나 Close까지 유효하다.
    const FoliageEditorWorld* Find(const World& world) const noexcept;

private:
    static Result<void> Started(void* context, World& world,
                                editor::TransactionHistory& history) noexcept;
    static void Ended(void* context, World& world) noexcept;
    static void PackagesChanged(void* context, World& world, Span<const AssetId> packages) noexcept;
    static void Tick(void* context, World& world) noexcept;
    static void Suspended(void* context, World& world) noexcept;

    FoliageEditorWorld* FindMutable(const World& world) noexcept;
    // 셸의 재료다. 없으면 null이다.
    const editor::PanelServices* Shell() const noexcept;
    // 프로젝트의 식생 설정이다. 읽을 곳이 없으면 null이다.
    const FoliageSettings* ProjectSettings() const noexcept;
    // 새 칸의 크기(cm)다. 설정을 읽을 곳이 없으면 기본값이다.
    int32 GridSize() const noexcept;
    // 바뀐 땅에 식생을 붙이는지다(FoliageSettings::followTerrain). 설정을 읽을 곳이 없으면
    // 기본값이다.
    bool FollowsTerrain() const noexcept;
    // type의 편집하는 판이다. 오류: 에셋 세션이 없음 NotReady, FoliagePackageTypeOpener의 오류.
    Result<FoliageOpenType> OpenType(const AssetId& type) noexcept;
    // 에셋 편집의 기록부다. 없으면 null이다.
    editor::TransactionHistory* AssetHistory() const noexcept;

    // Register가 받는다.
    editor::EditorWorldServices* services_ = nullptr;
    editor::EditorModeManager* modes_ = nullptr;
    Delegate<void(Span<const AssetId>)> packagesListener_;
    // Register가 만든다.
    Optional<FoliageEditorTypeSource> typeSource_;
    // worlds_가 쓴다.
    FoliageSpawnWorker spawnWorker_;
    Array<FoliageEditorWorld> worlds_{FoliageAllocator()};
    // 첫 World에서 본다.
    FoliagePieceChecks pieces_;
    // Tryout 중이라 Tick이 오지 않는다.
    bool isSuspended_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
