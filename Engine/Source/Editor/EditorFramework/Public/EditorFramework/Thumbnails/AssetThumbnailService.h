#pragma once

#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <EditorFramework/Thumbnails/AssetThumbnailToken.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Function.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Task/WorkerScheduler.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

class AssetIndex;
class AssetManager;
class EditorPackageSet;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

namespace rocks::ui {

class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class AssetThumbnailStore;
class ShellExtensions;

// 메모리에 두는 그림 수다(쓰는 그림이 더 많으면 넘는다 — 약 64 MB).
inline constexpr usize AssetThumbnailCacheCount = 256;

// 무대를 쓰는 일감 없이 이만큼(초) 지나면 무대를 놓는다(52.4절 3).
inline constexpr double AssetThumbnailStageIdleSeconds = 30.0;

// 썸네일의 상태다.
enum class AssetThumbnailState : uint8 {
    // 읽거나 만드는 중이다.
    Pending,
    // 그림이 있다.
    Ready,
    // 그림이 없는 종류이거나 만들지 못했다 — 종류 그림을 보인다.
    Unavailable
};

// 지금 보일 그림이다. 내용이 바뀌어 새로 만드는 동안에는 앞의 그림이 그대로 Ready다.
struct AssetThumbnailView {
    AssetThumbnailState state = AssetThumbnailState::Unavailable;
    ui::UiTextureId texture{};
    uint32 width = 0;
    uint32 height = 0;
};

// 에셋 썸네일 서비스다(Docs/Design/RocksStrata 52장). 요청한 에셋의 그림을 저장소(파일)에서 읽고,
// 없으면 편집기 모듈이 등록한 법으로 한 번에 하나씩 만든다. 그림은 에셋 내용이 바뀌면(색인 지문)
// 스스로 바뀐다. 먼저 요청한 것부터 만든다.
//
// 사용 예(타일):
//   auto token = thumbnails.Request(asset, AssetThumbnailService::ChangeHandler::CreateLambda(
//       [this]() noexcept { InvalidatePaint(); }));   // 타일이 사는 동안 쥔다
//   ... 그릴 때 ...
//   const AssetThumbnailView view = thumbnails.Find(asset);
//   if (view.state == AssetThumbnailState::Ready) { /* view.texture를 그린다 */ }
//
// 수명: 만들던 일감이 미리보기 서비스를 쓰므로 Sources가 가리키는
// 것은 이 객체보다 오래 산다. 토큰은 먼저 놓지 않아도 된다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API AssetThumbnailService {
public:
    // 지금 새로 만들기를 시작해도 되는가다(52장 STD343).
    using PaintGate = Delegate<bool()>;
    // 화면이 저장된 내용 대신 보이는 편집본의 번호다. 0이면 저장된 내용이다(52장 STD345).
    using EditVersion = Delegate<uint64(AssetId)>;
    // EditVersion의 답이 바뀔 때마다 달라지는 값이다.
    using EditRevision = Delegate<uint64()>;
    // 요청한 그림이 바뀌었다는 알림이다.
    using ChangeHandler = Delegate<void()>;

    // 일감이 그릴 렌더 타깃을 만들고 놓는다. 셸에서는 장면 렌더 서비스의 타깃이다 — 장면·텍스처
    // 그리기는 그 서비스가 만든 타깃에만 그린다. 읽기(RequestCapture)는 renderer로 한다.
    using TargetMaker = Delegate<Result<ui::UiTextureId>(uint32 width, uint32 height)>;
    using TargetRelease = Delegate<void(ui::UiTextureId target)>;

    // 지금의 viewport AssetManager를 찾는다(아직 서지 않았으면 null).
    using AssetManagerFinder = Delegate<AssetManager*()>;

    // canPaint는 비워도 된다(막지 않음). assets·packages도 비워도 된다(그것을 쓰는 일감은
    // 실패한다). editVersion·editRevision은 함께 비워도 된다(편집본 없음). 나머지는 있어야 한다.
    struct Sources {
        const AssetIndex& index;
        const AssetKindRegistry& kinds;
        const ShellExtensions& extensions;
        ui::UiRenderer& renderer;
        AssetThumbnailStore& store;
        TargetMaker makeTarget{};
        TargetRelease releaseTarget{};
        AssetEditorPreviewArgs preview{};
        AssetManagerFinder assets{};
        // 원본을 읽는 일감이 쓰는 편집 패키지다.
        EditorPackageSet* packages = nullptr;
        PaintGate canPaint{};
        EditVersion editVersion{};
        EditRevision editRevision{};
    };

    AssetThumbnailService(Allocator& allocator, Sources&& sources) noexcept;
    ~AssetThumbnailService() noexcept;

    AssetThumbnailService(const AssetThumbnailService&) = delete;
    AssetThumbnailService& operator=(const AssetThumbnailService&) = delete;

    // asset의 그림을 쓴다. 그림은 뒤의 Tick들이 준비한다. onChanged는 토큰이 사는 동안 Find의 답이
    // 바뀐 Tick의 끝에 한 번 부른다(그 안에서 요청하거나 토큰을 놓지 않는다). 오류: 빈 id
    // InvalidArgument, 할당 실패.
    Result<AssetThumbnailToken> Request(AssetId asset, ChangeHandler&& onChanged = {}) noexcept;
    // asset의 그림을 지금 모습으로 새로 만든다(찍어 두는 그림 — AssetThumbnailExtension::
    // isSnapshot). 쥔 쪽이 없어도 끝까지 만들어 파일에 둔다. 만들 때까지, 그리고 만들지 못하면
    // 앞의 그림이 남는다. 오류: 빈 id InvalidArgument, 할당 실패.
    //   (void)thumbnails.Refresh(level);   // 레벨을 저장한 뒤
    Result<void> Refresh(AssetId asset) noexcept;
    // 지금 보일 그림이다. 요청한 적이 없는 에셋은 Unavailable이다.
    AssetThumbnailView Find(AssetId asset) const noexcept;

    // 프레임마다 한 번, 색인 변경을 받은 뒤에 부른다. now는 단조 시각(초)이다(쉬는 무대를 놓는다).
    void Tick(double now) noexcept;
    // 읽거나 만들 것이 남았는가다(셸이 유휴 대기를 줄인다). 만들기가 막혀 있으면(PaintGate) 만들
    // 것은 세지 않는다.
    bool HasPendingWork() const noexcept {
        return hasPendingWork_;
    }

    // 만들지 못해 종류 아이콘으로 남은 일의 수다(시험·진단). 섬네일이 없는 종류는 세지 않는다.
    uint32 FailureCount() const noexcept {
        return failureCount_;
    }

    // 무대를 쥐고 있는가다(시험·진단).
    bool HasStage() const noexcept {
        return static_cast<bool>(stage_);
    }

    // 지금까지 그려서 만든 그림 수다(시험·진단).
    uint64 PaintedCount() const noexcept {
        return painted_;
    }

private:
    friend class AssetThumbnailToken;

    enum class Stage : uint8 {
        // 할 일이 없다(그림이 최신이거나 없는 것이 답이다).
        Settled,
        // 파일을 읽어야 한다.
        Wanted,
        // 파일을 읽는 중이다(readKey).
        Reading,
        // 만들어야 한다.
        Unpainted
    };

    // 한 번이라도 요청한 에셋 하나다.
    struct Entry {
        AssetId asset{};
        uint32 holders = 0;
        // 요청 순서다(작을수록 먼저).
        uint64 order = 0;
        // 마지막으로 쥔 쪽이 놓은 순서다(메모리에서 버릴 차례).
        uint64 released = 0;
        Stage stage = Stage::Settled;
        // 대신 놓는 에셋이다(찾는 함수가 없으면 빈다).
        AssetId subject{};
        // 지금 내용의 키다. 없으면(hasKey 거짓) 그림이 없는 에셋이다.
        ContentHash key{};
        bool hasKey = false;
        bool isKeyStale = true;
        // 키를 셈할 때 파일이 없는 파생 에셋이었다(Docs/Design/AssetSystem 24장).
        bool isDerived = false;
        // 찍어 두는 그림이다(Refresh 없이는 만들지 않는다).
        bool isSnapshot = false;
        // Refresh가 새로 만들라고 했고 아직 끝나지 않았다.
        bool isRefreshing = false;
        // key가 저장하지 않은 변경의 것이다(파일을 읽지도 쓰지도 않는다 — STD345).
        bool isUnsaved = false;
        ContentHash readKey{};
        // 만들지 못한 키다(STD346).
        ContentHash failedKey{};
        bool hasFailed = false;
        // 읽던 파일이 옮겨지거나 바뀌어 실패했을 수 있다. 그때의 색인 판(failedRevision)이 바뀌면
        // 같은 키라도 다시 해 본다.
        bool isFailureRetriable = false;
        uint64 failedRevision = 0;
        // 오래 걸려 다음 것에 차례를 넘긴 적이 있다(로그는 처음 한 번만).
        bool hasYielded = false;
        ui::UiTextureId texture{};
        uint32 width = 0;
        uint32 height = 0;
        // 이번 Tick에 Find의 답이 바뀌었는가다.
        bool hasChanged = false;
    };

    // 요청 하나다(토큰 하나).
    struct Holder {
        uint64 handle = 0;
        AssetId asset{};
        ChangeHandler onChanged{};
    };

    // 만드는 중인 그림 하나다. 부서지면 일감 → lease 순으로 놓는다.
    struct Painting {
        AssetId asset{};
        ContentHash key{};
        ModuleLease lease;
        UniquePtr<AssetThumbnailJob> job;
        ui::UiTextureId target{};
        uint32 width = 0;
        uint32 height = 0;
        uint64 capture = 0;
        // 시작한 뒤 지난 Tick 수다(STD348).
        uint32 ticks = 0;
        // 시작할 때의 색인 판이다.
        uint64 indexRevision = 0;
        bool usesStage = false;
        // 워커에 계산을 맡겼다.
        bool usesWork = false;
        // 저장하지 않은 변경이 있는 패키지에서 만든다(파일에 쓰지 않는다).
        bool isUnsaved = false;
        bool isDrawing = false;
        // capture를 걸었고 아직 가져가지 않았다.
        bool isCapturing = false;
    };

    void Release(uint64 handle) noexcept;
    // asset의 항목이다. 없으면 만든다.
    Result<Entry*> EnsureEntry(AssetId asset) noexcept;
    // 그림을 준비할 까닭이 있는가다.
    static bool IsWanted(const Entry& entry) noexcept {
        return entry.holders > 0 || entry.isRefreshing;
    }

    // 파일에 그림이 없는 항목의 다음 단계를 정한다.
    void NoteMissing(Entry& entry) noexcept;
    // 토큰을 다 놓은 에셋도 메모리에 그림이 남아 있으면 항목이 있다.
    Entry* FindEntry(AssetId asset) noexcept;
    const Entry* FindEntry(AssetId asset) const noexcept;
    // 에셋의 썸네일 등록이다(타입 → 종류 — STD344). 없으면 null이고 type은 색인의 타입이다.
    const AssetThumbnailExtension* FindExtension(AssetId asset, TypeId& type) const noexcept;
    // 파생 에셋이 색인에 들어오거나 빠졌으면 그 키를 다시 셈하게 한다. 파생 에셋의 id는 레시피가
    // 정하므로 남아 있는 것의 내용은 바뀌지 않는다.
    void NoteDerivedChanges() noexcept;
    // 색인·등록이 바뀌었으면 모든 키를 다시 셈하게 한다.
    void NoteChanges() noexcept;
    void UpdateKey(Entry& entry) noexcept;
    // entry의 키를 셈하고 대신 놓을 에셋을 찾는다. 놓을 것이 없으면 NotFound다.
    Result<ContentHash> MakeKey(Entry& entry, const AssetThumbnailExtension& extension) noexcept;
    // 지금 키가 만들지 못한 키이고 다시 해 볼 까닭도 없는가다(STD346).
    bool HasFailedKey(const Entry& entry) const noexcept;
    void AdvanceReads() noexcept;
    void StartReads() noexcept;
    void AdvancePainting() noexcept;
    // 너무 오래 걸리면 만들던 것을 놓고 줄의 맨 뒤로 보낸다(STD348).
    void YieldPainting(Entry* entry) noexcept;
    // asset 말고 만들 차례인 항목이 있는가다.
    bool HasOtherUnpainted(AssetId asset) const noexcept;
    // 만들던 것을 한 걸음 나아가게 한다. 그림을 image에 다 읽었으면 참이다.
    Result<bool> StepPainting(Painting& painting, raster::RasterImage& image) noexcept;
    // image를 size로 만들고 job이 채우게 한다. 다 채웠으면 참이다.
    static Result<bool> PaintPixels(AssetThumbnailPixelJob& job, IntVec2 size,
                                    raster::RasterImage& image) noexcept;
    void StartPainting() noexcept;
    Result<void> BeginPainting(const Entry& entry) noexcept;
    // 만들던 것을 놓는다(렌더 타깃 포함).
    void DropPainting() noexcept;
    // 버린 그림의 읽기 결과를 렌더러에서 거둔다.
    void CollectAbandoned() noexcept;
    // 일감이 맡긴 계산을 워커에 건다(처음이면 워커를 띄운다). lease는 body가 부서질 때까지 쥔다.
    Result<WorkerTaskHandle> SubmitWork(const ModuleLease& lease,
                                        Function<void(WorkerTaskContext&)>&& body) noexcept;
    // 끝나지 않은 계산이 있는가다. 끝난 것의 핸들은 놓는다.
    bool HasUnfinishedWork() noexcept;
    // 맡긴 계산을 모두 취소하고 끝나기를 기다린다. 만들던 것은 버리고 다음 Tick에 다시 시작한다.
    void StopWork() noexcept;
    // 일감에 무대를 빌려준다(없으면 만든다).
    Result<AssetThumbnailStage*> LendStage() noexcept;
    // 만들던 일감이 무대를 쓰지 않고 쉰 지 오래면 놓는다.
    void DropIdleStage() noexcept;
    void DropStage() noexcept;
    void Fail(Entry& entry, const ContentHash& key, ErrorCode error) noexcept;
    // 그림을 UI 텍스처로 올려 entry의 그림을 바꾼다.
    Result<void> Show(Entry& entry, const raster::RasterImage& image) noexcept;
    void Hide(Entry& entry) noexcept;
    void Trim() noexcept;
    // 그림이 바뀐 요청에 알린다.
    void NotifyChanged() noexcept;
    // closure_의 에셋 가운데 편집본이 있으면 그 번호를 key에 섞고 참이다.
    bool MixEdits(ContentHash& key) const noexcept;
    // 쥔 쪽이 있고 만들 차례인 항목 가운데 가장 먼저 요청한 것이다(없으면 null).
    Entry* NextUnpainted() noexcept;
    // 지금 그리면 저장하지 않은 모습이 들어가는지다: 대상이나 거기서 닿는 에셋의 패키지가 고쳐진
    // 채 열려 있다. 이런 그림은 파일에 남기지 않는다. closure_를 다시 쓴다.
    bool ShowsUnsaved(const Entry& entry, const AssetThumbnailExtension& extension) noexcept;
    // 다음 Tick에 할 일이 있는가를 다시 셈한다.
    void NotePendingWork() noexcept;

    Allocator& allocator_;
    Sources sources_;
    SharedPtr<AssetThumbnailToken::Link> link_;
    Array<Entry> entries_;
    Array<Holder> holders_;
    // 무대는 lease보다 먼저, 만들던 일감은 무대보다 먼저 부순다.
    ModuleLease stageLease_;
    UniquePtr<AssetThumbnailStage> stage_;
    // 무대를 마지막으로 쓴 시각이다.
    double stageUsed_ = 0.0;
    double now_ = 0.0;
    UniquePtr<Painting> painting_;
    // 키를 셈할 때 닿은 에셋이다(재사용하는 버퍼).
    Array<AssetId> closure_;
    // 일감의 계산을 돌린다. 소멸자가 멈춘 뒤에 나머지가 부서진다.
    WorkerScheduler workers_;
    bool hasWorkers_ = false;
    // 맡긴 계산 가운데 끝났는지 아직 보지 않은 것이다.
    Array<WorkerTaskHandle> work_;
    // 읽기를 건 채 버린 그림의 읽기 번호다.
    Array<uint64> abandoned_;
    uint64 indexRevision_ = 0;
    uint64 derivedRevision_ = 0;
    uint64 kindRevision_ = 0;
    uint64 editRevision_ = 0;
    uint64 extensionRevision_ = 0;
    // 에셋을 옮기기 전에 워커를 멈추려고 패키지 집합에 건 것이다.
    DelegateHandle readStop_;
    uint64 nextOrder_ = 1;
    uint64 nextHandle_ = 1;
    uint64 painted_ = 0;
    // 저장소에 쓰지 못한 마지막 오류다(같은 오류가 이어지면 처음 한 번만 남긴다).
    ErrorCode reportedWrite_ = ErrorCode::None;
    // 다음 Tick에 할 일이 있는가다(NotePendingWork).
    bool hasPendingWork_ = false;
    uint32 failureCount_ = 0;
};

} // namespace rocks::editor
