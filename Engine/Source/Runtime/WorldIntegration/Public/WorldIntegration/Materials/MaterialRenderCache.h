#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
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
    // Loading). 오류: null id InvalidArgument, Shutdown 뒤 ShuttingDown, AssetManager 요청·등록
    // 오류, 할당 실패.
    Result<void> Acquire(AssetId material) noexcept;
    // material 사용자를 하나 뺀다. 0이면 텍스처 사용자를 놓고 lease·티켓을 놓은 뒤 항목을 지운다.
    // 렌더러에서 그 머티리얼을 지운 packet이 처리된 뒤에 부른다(desc가 빌린 artifact). 오류: 모르는
    // id NotFound.
    Result<void> Release(AssetId material) noexcept;
    // lease가 온 Loading 항목을 풀어 WaitingTextures로, 텍스처가 모두 정해진 항목을 Ready로 바꾼다.
    // 해석 실패는 Failed(Warning)다. 바뀐 항목 수를 돌려준다.
    uint32 Update() noexcept;
    bool Find(AssetId material, MaterialRenderInfo& out) const noexcept;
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

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    // 기술 저장소다(항목이 옮겨져도 desc가 가리키는 칸의 주소가 그대로다).
    struct Storage {
        explicit Storage(Allocator& allocator) noexcept
            : parameters(allocator), textureAssets(allocator), textureErrors(allocator),
              textures(allocator), textureExtents(allocator), profiles(allocator),
              userSceneTextures(allocator), baseValues(allocator),
              sparseVolumeTextureAssets(allocator) {
        }

        Array<material::MaterialParameterInfo> parameters;
        // 텍스처 표 칸마다 텍스처 에셋이다(null이면 텍스처 없음 — TextureRenderCache 사용자는
        // null이 아닌 칸마다 하나).
        Array<AssetId> textureAssets;
        // 칸마다 텍스처 요청 오류다(MaterialRenderInfo::textureErrors).
        Array<ErrorCode> textureErrors;
        Array<render::RenderTextureRef> textures;
        // textures와 같은 순서의 쿠킹 mip 0 크기다(Renderer 53.4절).
        Array<render::RenderTextureExtent> textureExtents;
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
        // 첫 SVT 파라미터의 유효 값이다(MaterialRenderInfo::firstSparseVolumeTexture).
        AssetId firstSparseVolumeTexture;
        render::RenderMaterialDesc desc;
    };

    struct Entry {
        uint64 serial = 0;
        uint32 users = 0;
        LoadTicket ticket;
        AssetLease lease;
        MaterialRenderInfo info;
        UniquePtr<Storage> storage;
    };

    void OnReady(AssetId material, uint64 serial, Result<AssetLease> lease) noexcept;
    void Resolve(AssetId material, Entry& entry) noexcept;
    // material 객체의 후처리 칸을 storage와 desc에 채운다. table은 artifact 주인의 파라미터 표(기반
    // 값)다. PostProcess 영역이 아니면 비운다.
    Result<void> ResolvePostProcess(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle material,
                                    Span<const material::MaterialParameterInfo> table,
                                    Storage& storage) noexcept;
    bool TexturesSettled(AssetId material, Entry& entry) noexcept;
    // storage의 toon profile 값마다 visit(ToonProfileRenderData&)를 부른다(칸 순, override는 끝).
    template <class Visitor>
    static void ForEachToonProfile(Storage& storage, Visitor visit) noexcept;
    // toon 패턴 텍스처의 사용자를 잡는다(실패한 패턴은 없는 것으로 둔다).
    void AcquireToonPatterns(AssetId material, Storage& storage) noexcept;
    // 패턴 텍스처가 모두 정해졌으면 렌더 텍스처를 채우고 참이다.
    bool ToonPatternsSettled(AssetId material, Storage& storage) noexcept;
    void Fail(AssetId material, Entry& entry, ErrorCode error) noexcept;
    void ReleaseTextures(Entry& entry) noexcept;

    Allocator& allocator_;
    AssetManager& manager_;
    TextureRenderCache& textures_;
    HashMap<AssetId, Entry, AssetIdHash> entries_;
    uint64 nextSerial_ = 1;
    bool shutDown_ = false;
};

} // namespace rocks
