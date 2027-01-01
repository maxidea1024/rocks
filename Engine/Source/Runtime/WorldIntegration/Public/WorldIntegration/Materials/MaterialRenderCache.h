#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Material/MaterialDraftDefault.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Materials/MaterialProfileTable.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼 에셋(Material·MaterialInstance — AssetId)마다 렌더 머티리얼 기술 하나를 만드는
// 캐시다(Docs/Design/Renderer 23.7절 RS0b4b). TextureRenderCache와 같은 수명·사용자 수 규칙이다.
//
// - 인스턴스 사슬은 ResolveMaterialInstanceParameters로 푼다(루트 artifact 주인의 artifact,
// override를
//   반영한 parameters 사본).
// - 텍스처 표는 parameter 단위다(BuildMaterialTextureTable)(UE
// FMaterialRenderProxy::GetTextureValue): 루트 referencedTextures 순
//   handle 뒤에 override 텍스처를 덧붙이고, override된 parameter의 texture 번호만 덧붙인 번호로
//   고친다(쿠킹이 같은 텍스처를 한 자리로 합치므로 루트 자리를 바꾸면 다른 parameter·상수 샘플까지
//   바뀐다). override 텍스처의 차원이 루트 기본 텍스처와 다르면 Error 로그 후 그 parameter만 루트
//   텍스처다(UE ValidateTextureOverrides).
// - subsurface profile 표(artifact 주인 번호 공간)와 override를 풀어 칸마다 에셋 id와 값을 복사한다
//   (profile은 머티리얼의 Hard 참조라 lease와 함께 로드되어 있다 — Renderer 32.6.12절). 칸이
//   null이거나 풀리지 않으면 Failed다(렌더러는 살아 있는 profile만 받는다).
// - toon profile도 같고, 그 패턴 텍스처마다 TextureRenderCache 사용자를 더 잡는다(ToonShading 5절).
// - PostProcess 영역이면 후처리 속성과 사용자 장면 텍스처 이름 바꾸기를 사슬로 풀어 desc에 싣고
//   (ResolveMaterialPostProcess), 섞기에 쓸 기반 값을 정보에 둔다(Renderer 51.9.7절).
// - sparse volume texture 표(BuildMaterialSparseVolumeTextureTable — 번호 공간이 따로다)를 풀어
//   칸마다 에셋 id를 준다. SVT 사용자와 렌더러 id는 장면 연결이 잡는다(MaterialSystem 6.14절 8항).
//   그래서 Ready는 SVT를 기다리지 않는다.
// - 참조 텍스처와 toon 패턴마다 TextureRenderCache 사용자를 잡고, 모든 텍스처가 handle을 갖거나
// 끝난
//   상태(Failed·CpuPlaceholder — handle 없으면 null 참조)가 되면 Ready다.
//
// 사용 예(게임 lane):
//   MaterialRenderCache materials(allocator, assets.Manager(), textures);
//   materials.Acquire(materialId);
//   // 프레임마다(텍스처 캐시 Update 뒤): materials.Update();
//   MaterialRenderInfo info;
//   if (materials.Find(materialId, info) && info.desc != nullptr) { add.desc = *info.desc; }
//
// 새 판(Docs/Design/RocksStrata 49.3절): 텍스처 캐시와 같다. 에셋이 다시 저장되면 Update가 새 판을
// 옆에 준비하고, 장면 연결이 PublishNext로 바꾼 뒤 ReleaseRetired로 옛 판을 놓는다. 텍스처만 새
// 판이 되면 머티리얼을 다시 읽지 않고 desc의 handle만 새로 채운다.
//
// 저장하지 않은 기본값(Docs/Design/MaterialEditor 15.9절 MED116): 에디터가 SetDraftDefaults로 준
// 수 기본값은 쿠킹하지 않고 desc의 값만 바꾼다. 그 머티리얼이나 함수를 쓰는 모든 머티리얼에
// 보이고, 인스턴스의 override는 그대로다. 바뀐 머티리얼은 PublishNext의 refilled에 들고, 옛 값은 옛
// 판처럼 놓기를 기다린다.
//
// 스레드: 게임 lane(AssetManager 소유 스레드) 전용이다.
// 수명: manager·textures는 이 캐시보다 오래 산다. 준비 callback이 이 객체를 가리키므로 AssetManager
// Shutdown이 끝날 때까지 산다. Shutdown은 텍스처 캐시 Shutdown보다 먼저 부른다(텍스처 사용자를
// 놓는다).
class ROCKS_WORLDINTEGRATION_API MaterialRenderCache {
public:
    MaterialRenderCache(Allocator& allocator, AssetManager& manager,
                        TextureRenderCache& textures) noexcept;
    // Shutdown을 부른다.
    ~MaterialRenderCache() noexcept;

    MaterialRenderCache(const MaterialRenderCache&) = delete;
    MaterialRenderCache& operator=(const MaterialRenderCache&) = delete;

    // material 사용자를 하나 더한다. 첫 사용자면 에셋을 요청한다(기대 타입 MaterialBase — 항목
    // Loading). kind는 쓰는 쪽이 텍스처의 크기를 따로 알리는지다. Unmeasured인 사용자가 있는 동안
    // 텍스처 표의 텍스처는 모든 mip을 요구한다(TextureStreamer::AddUnmeasuredUser). 오류: null id
    // InvalidArgument, Shutdown 뒤 ShuttingDown, AssetManager 요청·등록 오류, 할당 실패.
    Result<void> Acquire(AssetId material,
                         MaterialUserKind kind = MaterialUserKind::Unmeasured) noexcept;
    // material 사용자를 하나 뺀다. 0이면 텍스처 사용자를 놓고 lease·티켓을 놓은 뒤 항목을 지운다.
    // 렌더러에서 그 머티리얼을 지운 packet이 처리된 뒤에 부른다(desc가 빌린 artifact). 다른
    // 사용자가 남아 있으면 바로 불러도 된다. kind는 Acquire에 준 것이다. 오류: 모르는 id
    // NotFound, 그 종류의 사용자가 없음 InvalidArgument(Error 로그).
    Result<void> Release(AssetId material,
                         MaterialUserKind kind = MaterialUserKind::Unmeasured) noexcept;
    // lease가 온 Loading 항목을 풀어 WaitingTextures로, 텍스처가 모두 정해진 항목을 Ready로 바꾼다.
    // 해석 실패는 Failed(Warning)다. 판 번호가 바뀐 항목은 새 판을 요청해 같은 단계로 준비한다
    // (실패는 Error — 옛 판이 남는다). 바뀐 항목 수를 돌려준다.
    uint32 Update() noexcept;
    bool Find(AssetId material, MaterialRenderInfo& out) const noexcept;
    // changedTextures(방금 새 판으로 바뀐 텍스처)를 쓰는 머티리얼의 handle을 새로 채우고, Ready인
    // 새 판을 judge에게 물어 항목으로 옮긴다. 새 판이 된 머티리얼은 published, 텍스처 handle만 바뀐
    // 머티리얼은 refilled 뒤에 붙인다(머티리얼마다 한 곳에 한 번 — 둘 다 Count()만큼 자리가 있어야
    // 한다). 모두 렌더러에 다시 보내야 한다. 옛 판은 놓기 대기 줄에 넣고 그 수를 돌려준다. judge가
    // 버린 새 판은 다음 바꾸기가 끝난 뒤 다시 요청한다. 저장하지 않은 기본값이 바뀐 머티리얼도
    // refilled에 든다.
    uint32 PublishNext(Span<const AssetId> changedTextures, MaterialNextJudge judge, void* context,
                       Array<AssetId>& published, Array<AssetId>& refilled) noexcept;
    // owner(머티리얼이나 함수)의 저장하지 않은 수 기본값을 drafts로 바꾼다. drafts의 owner 칸은
    // 보지 않는다. 같은 값이면 무동작이고, 비면 저장된 기본값으로 돌아간다. 화면은 다음
    // PublishNext에서 바뀐다. 오류: Shutdown 뒤 ShuttingDown, 할당 실패(앞의 값이 남는다).
    //
    // 사용 예(편집기 창):
    //   (void)materials.SetDraftDefaults(asset, drafts.View());   // 편집할 때마다
    //   materials.ReleaseDraftDefaults(asset);                    // 창을 닫을 때
    Result<void> SetDraftDefaults(AssetId owner, Span<const MaterialDraftDefault> drafts) noexcept;
    // owner의 값을 더 주지 않는다. 지금 보이는 판은 그 값을 지니고, 뒤에 준비하는 판은 저장된
    // 기본값을 쓴다. 적용한 값이 새 판으로 올 때까지 옛 값이 보이지 않는다. 적용하지 않은 값을
    // 버리려면 적용한 값으로 SetDraftDefaults를 부른 뒤에 부른다.
    void ReleaseDraftDefaults(AssetId owner) noexcept;
    // 다음 PublishNext가 값을 다시 채울 머티리얼이 있을 수 있는가다.
    bool HasDraftChanges() const noexcept {
        return !draftChanges_.IsEmpty();
    }

    // 놓기 대기 줄의 앞 count개를 놓는다(텍스처 사용자 → lease). 렌더러가 새 판을 받은 packet이
    // lane에서 끝난 뒤에 부른다.
    void ReleaseRetired(uint32 count) noexcept;
    // 준비 중인 새 판 수와, 판정을 물을 수 있는 새 판이 있는지다.
    uint32 NextCount() const noexcept;
    bool HasReadyNext() const noexcept;
    // 텍스처의 새 판을 기다리며 비워 둔 칸이 있는지다(PublishNext가 채운다).
    bool HasBlankTextures() const noexcept;

    uint32 RetiredCount() const noexcept {
        return static_cast<uint32>(retired_.Size());
    }

    // 모든 텍스처 사용자를 놓은 뒤 lease·티켓을 놓는다. 이후 Acquire는 ShuttingDown이다.
    void Shutdown() noexcept;

    bool IsShutDown() const noexcept {
        return shutDown_;
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Count());
    }

    uint32 CountIn(MaterialRenderState state) const noexcept;
    uint32 UsersOf(AssetId material) const noexcept;
    // UsersOf 가운데 크기를 재지 않는 사용자의 수다.
    uint32 UnmeasuredUsersOf(AssetId material) const noexcept;

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    // 텍스처 표 칸이 처음 받은 텍스처의 차원이다. 새 판의 차원이 다르면 지금 셰이더가 읽을 수 없다.
    // waiting은 텍스처의 새 판을 기다리며 비워 둔 칸이다. reportedInteger는 정수 형식이라 비운 것을
    // 이미 알린 칸이다(정수 형식으로 남는 동안 다시 알리지 않는다).
    struct TextureShape {
        bool known = false;
        bool waiting = false;
        graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
        bool reportedInteger = false;
    };

    // 기술 저장소다(항목이 옮겨져도 desc가 가리키는 칸의 주소가 그대로다).
    struct Storage {
        explicit Storage(Allocator& allocator) noexcept
            : parameters(allocator), textureAssets(allocator), textureUsers(allocator),
              textureErrors(allocator), textures(allocator), textureExtents(allocator),
              textureShapes(allocator), textureScales(allocator), profiles(allocator),
              userSceneTextures(allocator), baseValues(allocator),
              sparseVolumeTextureAssets(allocator), physicalMaterialOutputs(allocator),
              virtualTextures(allocator), collections(allocator), collectionValues(allocator) {
        }

        Array<material::MaterialParameterInfo> parameters;
        // 텍스처 표 칸마다 텍스처 에셋이다(null이면 텍스처 없음 — TextureRenderCache 사용자는
        // null이 아닌 칸마다 하나).
        Array<AssetId> textureAssets;
        // 칸마다 텍스처를 잡은 사용자 종류다. 같은 종류로 찾고 놓는다.
        Array<TextureUserKind> textureUsers;
        // 칸마다 텍스처 요청 오류다(MaterialRenderInfo::textureErrors).
        Array<ErrorCode> textureErrors;
        Array<render::RenderTextureRef> textures;
        // textures와 같은 순서의 쿠킹 mip 0 크기다(Renderer 53.4절).
        Array<render::RenderTextureExtent> textureExtents;
        Array<TextureShape> textureShapes;
        // 지금 파라미터 값의 배율이다(MaterialRenderInfo::textureScales).
        Array<MaterialTextureScale> textureScales;
        // subsurface·toon profile 칸과 override다(MaterialRenderInfo::subsurfaceProfileAssets).
        MaterialProfileTable profiles;
        // PostProcess 영역의 속성, 이름 바꾸기, 기반 값이다(그 밖의 영역은 hasPostProcess가 거짓).
        material::MaterialPostProcessTraits postProcess;
        Array<render::RenderUserSceneTextureOverride> userSceneTextures;
        Array<Vec4d> baseValues;
        AssetId rootMaterial;
        bool hasPostProcess = false;
        bool isInstance = false;
        // SVT 표 칸마다 에셋이다(MaterialRenderInfo::sparseVolumeTextureAssets).
        Array<AssetId> sparseVolumeTextureAssets;
        // MaterialRenderInfo::physicalMaterialOutputs다.
        Array<AssetId> physicalMaterialOutputs;
        // desc.virtualTextures다.
        Array<render::RenderVirtualTextureId> virtualTextures;
        // desc.parameterCollections와 그 값을 이어 붙인 것이다.
        Array<material::MaterialCollectionValues> collections;
        Array<Vec4> collectionValues;
        // 첫 SVT 파라미터의 유효 값이다(MaterialRenderInfo::firstSparseVolumeTexture).
        AssetId firstSparseVolumeTexture;
        material::PolyteMaterialSupport polyte = material::PolyteMaterialSupport::Opaque;
        // MaterialRenderInfo::polyteOverride다.
        AssetId polyteOverride;
        // MaterialRenderInfo::hasTexturedShape다.
        bool hasTexturedShape = false;
        // MaterialRenderInfo::drawsVirtualTextures다.
        bool drawsVirtualTextures = false;
        // MaterialRenderInfo의 같은 이름이다.
        float worldOffsetReach = 0.0f;
        float displacementReach = 0.0f;
        render::RenderMaterialDesc desc;
    };

    // 머티리얼 한 판의 자원이다(텍스처 사용자는 ReleaseTextures로 놓는다).
    struct Version {
        // 준비 callback이 판을 알아보는 순번이다.
        uint64 serial = 0;
        // 보이는 값의 번호다(MaterialRenderInfo::version). 저장하지 않은 기본값이 바뀌면 새로
        // 매긴다.
        uint64 shown = 0;
        LoadTicket ticket;
        AssetLease lease;
        MaterialRenderInfo info;
        UniquePtr<Storage> storage;
        // 텍스처 표의 텍스처마다 재지 않는 사용자를 하나 더해 두었다.
        bool unmeasuredCounted = false;
    };

    struct Entry {
        uint32 users = 0;
        // users 가운데 텍스처의 크기를 재지 않는 사용자다.
        uint32 unmeasuredUsers = 0;
        // 마지막으로 요청한 판이다.
        AssetVersionWatch watch;
        // 마지막으로 요청한 새 판이 실패해 버려졌다(다음 바꾸기가 끝나면 다시 요청한다).
        bool nextFailed = false;
        // 실패한 새 판이 있은 뒤 아직 새 판을 보이지 못했다(다시 요청하는 동안에도 참이다 — 고칠
        // 때마다 안내가 깜박이지 않게).
        bool refreshFailed = false;
        // 보이는 값의 번호다(MaterialRenderInfo::revision).
        uint64 revision = 0;
        Version current;
        // 준비하는 새 판이다(없으면 null).
        UniquePtr<Version> next;
    };

    // 에셋을 요청하고 준비 callback을 건다.
    Result<void> Request(AssetId material, Version& version) noexcept;
    // reported: 실패의 원인을 이미 Error로 남겼다(AssetDiagnostic::reported).
    void OnReady(AssetId material, uint64 serial, Result<AssetLease> lease, bool reported) noexcept;
    // 판 번호가 바뀌었으면 새 판을 만든다(준비하던 새 판은 버린다).
    void StartNext(AssetId material, Entry& entry) noexcept;
    void DropNext(Entry& entry) noexcept;
    // 새 판이 실패로 끝났다고 적는다.
    static void NoteNextFailed(Entry& entry) noexcept;
    // Loading → WaitingTextures → Ready로 한 번 진행한다. 바뀐 단계 수를 돌려준다.
    uint32 Advance(AssetId material, const Entry& entry, Version& version) noexcept;
    void Resolve(AssetId material, const Entry& entry, Version& version) noexcept;
    // 저장하지 않은 기본값이 바뀐 판이면 desc의 수 값을 다시 푼다. 바뀐 값이 있으면 참이다. 놓기
    // 대기 줄에 넣은 수를 retired에 더한다.
    bool RefillDrafts(AssetId material, Version& version, uint32& retired) noexcept;
    // storage의 파라미터를 parameters로 바꾸고 텍스처 배율을 다시 계산한다. 옛 배열은 놓기 대기
    // 줄에 넣는다. 오류: 할당 실패(그대로다).
    Result<void> ReplaceParameters(Storage& storage,
                                   Array<material::MaterialParameterInfo>&& parameters) noexcept;
    void EraseDrafts(AssetId owner) noexcept;
    // artifact 주인의 번호 순 컬렉션마다 배치와 기본값을 storage와 desc에 채운다. 오류: 할당 실패,
    // 객체를 열지 못함.
    Result<void> FillCollections(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 AssetId material, Span<const ObjectHandle> collections,
                                 Storage& storage) noexcept;
    // material 객체의 후처리 칸을 storage와 desc에 채운다. table은 artifact 주인의 파라미터 표(기반
    // 값)다. PostProcess 영역이 아니면 비운다.
    Result<void> ResolvePostProcess(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle material,
                                    Span<const material::MaterialParameterInfo> table,
                                    Storage& storage) noexcept;
    // 지금 판보다 새로운 판이 있거나 있을 수 있는가다(MaterialRenderInfo::refreshPending).
    bool IsRefreshPending(AssetId material, const Entry& entry) const noexcept;
    // 텍스처의 새 판을 기다리며 비워 둔 칸이 지금 판에 있는지다.
    static bool HasBlankTexture(const Entry& entry) noexcept;
    // 칸 index의 텍스처를 그 칸의 사용자 종류로 찾는다. 모든 mip이 필요한 텍스처의 큰 mip을 읽지
    // 못했으면 지금 있는 mip이다.
    bool FindTexture(const Storage& storage, usize index, TextureRenderInfo& out) const noexcept;
    // 텍스처가 모두 정해졌으면 desc에 handle을 채우고 참이다. version이 새 판이면 shown은 지금
    // 판이고 텍스처의 새 판까지 기다린다. 아니면 shown은 null이다.
    bool TexturesSettled(AssetId material, Version& version, const Version* shown) noexcept;
    // changedTextures를 쓰는 칸과 profile 텍스처의 handle을 새로 채운다. 하나라도 채웠으면 참이다.
    // shown은 위와 같다.
    bool RefillTextures(AssetId material, Version& version, const Version* shown,
                        Span<const AssetId> changedTextures) noexcept;
    // shown이 texture의 정수 형식을 이미 알렸는지다. 새 판은 같은 것을 또 알리지 않는다.
    static bool HasReportedInteger(const Version* shown, AssetId texture) noexcept;
    // storage의 profile 텍스처(toon 패턴, specular profile 텍스처)마다
    // visit(AssetId&, render::RenderProfileTexture&)를 부른다(null 에셋은 건너뛴다).
    template <class Visitor>
    static void ForEachProfileTexture(Storage& storage, Visitor visit) noexcept;
    // profile 텍스처의 사용자를 잡는다(실패한 텍스처는 없는 것으로 둔다).
    void AcquireProfileTextures(AssetId material, Storage& storage) noexcept;
    // profile 텍스처가 모두 정해졌으면 렌더 텍스처를 채우고 참이다.
    bool ProfileTexturesSettled(AssetId material, Storage& storage) noexcept;
    // 정수 형식이라 읽지 못하는 텍스처를 Error로 알린다(그 칸은 비워 둔다).
    void ReportIntegerTexture(AssetId material, AssetId texture) const noexcept;
    // profile 텍스처 하나의 지금 렌더 텍스처다(없거나 2D가 아니면 빈 값 — 그 텍스처 없이 그린다).
    render::RenderProfileTexture ProfileTexture(AssetId material, AssetId texture) const noexcept;
    // Failed로 바꾸고 알린다(첫 판은 Warning, 새 판은 Error).
    void Fail(AssetId material, const Entry& entry, Version& version, ErrorCode error) noexcept;
    void ReleaseTextures(Version& version) noexcept;
    // 재지 않는 사용자가 있는지에 맞춰 두 판의 텍스처마다 streamer의 재지 않는 사용자를 더하거나
    // 뺀다. 메모리가 모자라 더하지 못하면 다음 Update에서 다시 한다.
    void SyncUnmeasured(AssetId material, Entry& entry) noexcept;
    void SyncUnmeasured(AssetId material, bool wanted, Version& version) noexcept;
    void RemoveUnmeasured(Version& version) noexcept;

    Allocator& allocator_;
    AssetManager& manager_;
    TextureRenderCache& textures_;
    HashMap<AssetId, Entry, AssetIdHash> entries_;
    uint64 nextRevision_ = 1;
    // 놓기를 기다리는 옛 판이다(바뀐 순서).
    Array<Version> retired_;
    // 저장하지 않은 수 기본값과, 그 가운데 값이 바뀌었거나(다음 PublishNext가 채운다) 더 주지 않는
    // (채운 뒤 지운다) 주인이다.
    Array<MaterialDraftDefault> drafts_;
    Array<AssetId> draftChanges_;
    Array<AssetId> releasedDrafts_;
    uint64 nextSerial_ = 1;
    // 재지 않는 사용자를 더하지 못했다고 알렸다(성공하면 지운다).
    bool unmeasuredFailureLogged_ = false;
    bool shutDown_ = false;
};

} // namespace rocks
