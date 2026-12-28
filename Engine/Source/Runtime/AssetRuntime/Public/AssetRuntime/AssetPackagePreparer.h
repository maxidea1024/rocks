#pragma once

#include <AssetRuntime/AssetEntrySink.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

// 패키지 준비자다(Docs/Design/AssetSystem 22.4절 2 — SP-AS5 EPS5). 에디터 소스(EditorAssetSource)이
// 구현하고 AssetManager가 요청 앞에서 부른다: 아직 쿠킹하지 않은 에디터 패키지를 쿠킹해 그 항목을
// AssetManager 테이블로 넘긴 뒤 로더가 지금처럼 읽는다.
namespace rocks {

class DerivedAssetRecipes;

// 준비 handle이다(Begin이 주고 Release로 돌려준다).
struct AssetPrepareHandle {
    uint32 index = 0;
    uint32 generation = 0;
};

enum class AssetPrepareState : uint8 {
    // 쿠킹 또는 넘기기를 기다린다.
    Pending,
    // 이 handle의 client sink로 넘기기를 마쳤다(또는 같은 항목이라 넘길 것 없음, 또는 handle 에셋이
    // Held라 지금 항목으로 진행) — 로더에 요청할 수 있다. 쿠킹이 끝났어도 넘기기 전·Draining 미룸
    // 동안은 Pending이다.
    Ready,
    // 준비가 실패했다(error·diagnostic — 판정은 handle마다라 같은 기록에서도 handle마다 다를 수
    // 있다. 예: 경로 충돌로 빠진 구성원 handle만 Busy).
    Failed
};

struct AssetPrepareStatus {
    AssetPrepareState state = AssetPrepareState::Pending;
    ErrorCode error = ErrorCode::None;
    // Failed면 쿠킹 진단의 코드·asset·related다.
    AssetDiagnostic diagnostic;
};

// PrimaryAsset의 bundle 하나다(색인의 bundle 태그 `Bundle.<이름>` = 구성원 — 쿠킹하면 매니페스트
// bundle과 같다).
struct AssetPrimaryBundle {
    explicit AssetPrimaryBundle(Allocator& allocator) noexcept
        : name(allocator), members(allocator) {
    }

    String name;
    Array<AssetId> members;
};

// PrimaryAsset 판정(CookSettings 규칙)과 bundle이다(쿠킹 없이 색인에서 안다).
struct AssetPrimaryInfo {
    explicit AssetPrimaryInfo(Allocator& allocator) noexcept : bundles(allocator) {
    }

    bool primary = false;
    Array<AssetPrimaryBundle> bundles;
};

// Pump의 일이다.
enum class AssetPrepareWork : uint8 {
    // 끝난 준비를 넘기기만 한다(AssetManager Pump — 쿠킹은 소스가 프레임 밖 Tick에서 한다).
    Deliver,
    // 이 client의 Pending 준비를 모두 쿠킹하고 넘긴다(LoadBlocking 호출 자리 — 게임 코드면 프레임
    // 안일 수 있다). 넘기기가 Draining으로 미뤄진 것 말고는 모두 Ready·Failed가 된다.
    CookAndDeliver
};

// AssetManager가 쓰는 준비자다. 모든 함수는 AssetManager 소유 스레드(Game 스레드)에서 불린다.
// AssetManager보다 오래 산다(AssetManagerConfig::preparer — 빌림).
class AssetPackagePreparer {
public:
    // asset을 준비한다. 오류(동기): 색인에 없으면 NotFound, EditorOnly 클래스면 InvalidArgument,
    // 할당 실패. 아직 쿠킹하지 않은(Pending) 기록 중 그 폐포(Hard·bundle 구성원)에 asset이 든
    // 것이 있으면 함께 쓰고, 끝난 기록에는 붙지 않는다. 내용을 이미 읽기 시작한 기록에도 붙지
    // 않는다 — AssetManager::RefreshAssets 뒤의 Begin이 바뀌기 전 내용을 받지 않게 한다(22.9절).
    virtual Result<AssetPrepareHandle> Begin(AssetId asset, LoadPriority priority) noexcept = 0;

    // handle의 우선순위를 바꾼다. 아직 시작하지 않은 준비의 순서에만 듣고, 시작했거나 끝난 준비에는
    // 아무것도 하지 않는다. priority는 AssetManager가 확인한 LoadPriority 값이다. 오류: 준비자가
    // 부른 callback 안 WrongContext.
    virtual Result<void> SetPriority(AssetPrepareHandle handle, LoadPriority priority) noexcept = 0;

    // 준비 상태다. AssetManager는 Begin이 준 handle을 Release 전까지만 넘긴다. 다른 값은 준비자
    // 구현이 계약 위반으로 크게(platform::Fatal) 다룬다 — 오류 상태로 조용히 답하지 않는다.
    virtual AssetPrepareStatus Status(AssetPrepareHandle handle) const noexcept = 0;

    // 관심을 놓는다(Ready·Failed·Pending 어느 때나). 같은 기록을 기다리는 다른 handle이 있으면
    // 준비는 계속된다.
    virtual void Release(AssetPrepareHandle handle) noexcept = 0;

    // 끝난 준비의 항목을 sink로 넘긴다(work가 CookAndDeliver면 기다리는 준비를 먼저 쿠킹한다).
    // AssetManager는 이 동안 콜백 중 표시를 세운다(AssetManager 공개 상태 변경 API는 WrongContext
    // — sink는 된다). 오류는 준비자 단위의 자원 실패뿐이다(준비 하나의 실패는 그 준비의 Failed).
    // AssetManager는 오류가 나도 나머지 Pump 단계를 돌고 처음 오류를 돌려준다. LoadBlocking은 그
    // Pump에서 대상이 Ready·Failed가 됐으면 그 결과를 따르고, 아니면 그 오류로 끝난다.
    virtual Result<void> Pump(AssetEntrySink& sink, AssetPrepareWork work) noexcept = 0;

    // 로드 없이 읽는 조회다(소스 모드에서는 로더 테이블보다 먼저 본다 — 색인이 권위다). 없으면
    // NotFound. AssetType은 저장하지 않은 파생 에셋도 답하며 그때 할당 실패가 날 수 있다.
    virtual Result<AssetId> FindByPath(StringView path) const noexcept = 0;
    virtual Result<TypeId> AssetType(AssetId asset) const noexcept = 0;

    // PrimaryAsset 판정과 bundle을 out에 채운다(out은 호출자 allocator — 실패하면 비운다). 오류:
    // 색인에 없으면 NotFound, 할당 실패.
    virtual Result<void> PrimaryInfo(AssetId asset, AssetPrimaryInfo& out) const noexcept = 0;

    // 대표 타입이 type이거나 그 등록된 파생인 PrimaryAsset을 out에 AssetId 순으로 붙인다. 색인에
    // 있는 것을 모두 보므로 쿠킹에서 빼는 에셋(neverCook 폴더, 대상에서 꺼진 플러그인)도 들 수
    // 있다. 실패하면 out은 그대로다. 오류: type이 0이면 InvalidArgument, 할당 실패, 타입 조회의
    // 오류.
    virtual Result<void> ListPrimaryAssets(TypeId type, Array<AssetId>& out) const noexcept = 0;

    // 저장하지 않은 파생 에셋 레시피의 창구다(24.7절). 파생 에셋을 만들지 못하는 준비자는 null이다.
    virtual DerivedAssetRecipes* DerivedRecipes() noexcept {
        return nullptr;
    }

    // 상주한 entries가 곧 지난 판이 된다(22.9절 — RefreshAssets 적용 직전, 포인터는 호출 동안만
    // 유효하다). 지난 판은 새 항목을 넘긴 뒤에도 lease가 남아 있는 동안 쓰이므로, 항목에 딸린 것
    // (개발 셰이더 묶음 등)을 붙드는 준비자는 여기서 한 번 더 붙든다. 실패하면 AssetManager는
    // 아무것도 바꾸지 않고 다음 Pump에 다시 부른다. 딸린 것이 없는 준비자는 그대로 둔다. 이 함수와
    // ReleaseSuperseded 안에서 AssetManager 공개 상태 변경 API는 WrongContext다.
    virtual Result<void> HoldSuperseded(Span<const CookedManifestEntry* const> entries) noexcept {
        (void)entries;
        return Result<void>::Success();
    }

    // HoldSuperseded로 붙든 지난 판 하나가 내려갔다(패키지마다 한 번). AssetManager Shutdown으로
    // 사라진 지난 판에는 부르지 않을 수 있다.
    virtual void ReleaseSuperseded(AssetId asset, const ContentHash& cookKey) noexcept {
        (void)asset;
        (void)cookKey;
    }

protected:
    ~AssetPackagePreparer() = default;
};

} // namespace rocks
