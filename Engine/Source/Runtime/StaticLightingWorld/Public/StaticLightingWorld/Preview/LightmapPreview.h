#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLightingWorld/Preview/LightmapPreviewDesc.h>
#include <StaticLightingWorld/Preview/LightmapPreviewDisplay.h>
#include <StaticLightingWorld/Preview/LightmapPreviewRegion.h>
#include <StaticLightingWorld/Preview/LightmapPreviewVolume.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// 굽는 중에 보이는 조명 자료다(Docs/Design/Ignis 14.20.6절 — UE GPU Lightmass의 진행 중 라이트맵).
// 굽기 세션이 받은 tile을 CPU 그림에 쓰고, 그 World의 렌더 장면이 바뀐 자리를 텍스처에 올린다.
// 저장하지 않는다. 렌더 장면은 하나라고 본다(바뀐 자리를 가져가면 지워진다).
//
// 켜고 끄는 때는 렌더 장면이 정한다. 초벌이 모두 왔고(CompleteInitial) 그때까지의 그림을 다
// 올렸으면 World 전체를 한 번에 바꾼다. 그 전에는 지금 조명으로 그린다.
//
// 수명: 등록부에 넣으면 LevelLightingRegistry가 갖는다. EndPreview, 새 BeginPreview, 준비 중인
// 것으로 바뀜, World 종료에 사라지므로 주소를 간직하지 않고 매번
// LevelLightingRegistry::FindPreview로 다시 얻는다. 같은 것인지는 Serial로 안다.
//
// 스레드: 등록부에 넣은 뒤에는 게임 스레드 전용이다. 볼륨만 렌더 lane이 읽는다. Create는 어느
// 스레드에서나 부른다(allocator가 그것을 견디면).
//
// 사용 예(굽기 세션):
//   auto created = LightmapPreview::Create(allocator, Move(desc));
//   auto begun = registry->BeginNextPreview(Move(created.Value()));
//   ... tile마다: begun.Value()->Write(region, color, direction, sky);
//   ... 초벌이 끝나면: begun.Value()->CompleteInitial(Move(volume));
//   ... 게시한 뒤: registry->FinishPreview(published);
class ROCKS_STATICLIGHTINGWORLD_API LightmapPreview {
public:
    // 바뀐 자리를 적는 블록의 한 변(texel)이다.
    static constexpr uint32 BlockSize = 64;
    // 계수 하나의 채널 수다(RGBA16F).
    static constexpr usize CoefficientChannels = LightmapPreviewDesc::ChannelCount;
    static constexpr usize CoefficientTexelBytes = CoefficientChannels * sizeof(Float16);

    // desc의 그림을 0으로 채워 만든다. 오류: 크기가 0인 atlas, 순서가 틀리거나 겹치는 항목이나
    // 광원, 없는 atlas를 가리키는 항목 InvalidArgument, maximumBytes 초과 CapacityExceeded, 할당
    // 실패.
    static Result<UniquePtr<LightmapPreview>> Create(Allocator& allocator,
                                                     LightmapPreviewDesc&& desc) noexcept;

    // Create만 쓴다.
    explicit LightmapPreview(LightmapPreviewDesc&& desc, Allocator& allocator,
                             uint64 serial) noexcept;

    LightmapPreview(const LightmapPreview&) = delete;
    LightmapPreview& operator=(const LightmapPreview&) = delete;

    // desc의 CPU 그림이 차지하는 byte다.
    static uint64 ImageBytes(const LightmapPreviewDesc& desc) noexcept;

    // 이 프로세스에서 겹치지 않는 번호다(1부터). 다른 World의 것과도 겹치지 않는다.
    uint64 Serial() const noexcept {
        return serial_;
    }

    const LightmapPreviewDesc& Desc() const noexcept {
        return desc_;
    }

    // 굽는 Level이다. 켜진 동안 이 Level의 게시된 라이트맵은 화면에 없다. 처음에는 비어 있다.
    Span<const ObjectHandle> Levels() const noexcept {
        return levels_.View();
    }

    // --- 굽기 세션 ---
    // 굽는 Level을 정한다. 굽는 동안 Level이 내려갔다 다시 올라오면 handle이 달라지므로 다시
    // 부른다. 오류: 할당 실패(앞의 목록이 남는다).
    Result<void> SetLevels(Span<const ObjectHandle> levels) noexcept;

    // 이 그림을 구운 뒤 라이트맵 UV가 바뀐 메시를 정한다. 그 메시의 항목은 쓰지 않는다. 메시를
    // 되돌려 목록에서 빠지면 다시 쓴다. meshes는 Guid 오름차순이고 겹치지 않는다. 오류: 순서가 틀린
    // 목록 InvalidArgument, 할당 실패(앞의 목록이 남는다).
    //
    // 예: preview->SetChangedMeshes(changed.View());   // 아무것도 바뀌지 않았으면 빈 목록
    Result<void> SetChangedMeshes(Span<const AssetId> meshes) noexcept;

    // region의 값을 줄 순서로 바꾸고 바뀐 자리로 적는다. color와 direction은 texel마다
    // CoefficientChannels개, skyOcclusion은 texel마다 하나다(하늘 가림을 굽지 않으면 비운다). 오류:
    // atlas 밖의 자리나 크기가 맞지 않는 값 InvalidArgument(아무것도 바꾸지 않는다).
    Result<void> Write(const LightmapPreviewRegion& region, Span<const Float16> color,
                       Span<const Float16> direction, Span<const Color> skyOcclusion) noexcept;

    // 모든 라이트맵의 초벌이 왔다. volume은 초벌 볼륨이다(없거나 읽지 못했으면 null — 게시된
    // 볼륨을 그대로 쓴다). 두 번째부터는 volume만 바꾼다.
    void CompleteInitial(SharedPtr<const LightmapPreviewVolume> volume) noexcept;

    // 더 나은 볼륨으로 바꾼다. 준비될 때까지 앞의 것을 쓰고, 쓸 수 없으면 앞의 것이 남는다.
    void SetVolume(SharedPtr<const LightmapPreviewVolume> volume) noexcept;

    // 진행 막대 하나의 자리와 채운 폭(texel)을 정한다. region의 왼쪽 filled칸이 막대로 보이고
    // 나머지는 그림이 보인다. 0이면 막대가 없다. CPU 그림은 바꾸지 않고 올리는 값에만 덧그린다.
    // 오류: atlas 밖의 자리나 region보다 넓은 filled InvalidArgument.
    //
    // 예: tile 아래 두 줄에 절반까지: SetBar({atlas, x, y + 62, 64, 2}, 32)
    Result<void> SetBar(const LightmapPreviewRegion& region, uint32 filled) noexcept;

    // 막대를 보이거나 감춘다(처음에는 감춘다). 감추면 그 자리의 그림을 다시 올린다.
    void ShowBars(bool isShown) noexcept;

    // 화면에서만 감춘다. 받은 그림은 계속 올리므로 다시 보이면 바로 켜진다.
    void SetHidden(bool hidden) noexcept {
        isHidden_ = hidden;
    }

    // 굽기가 취소되었는지다(desc.cancel).
    bool IsCancelled() const noexcept {
        return desc_.cancel.IsCancellationRequested();
    }

    // --- 렌더 장면 ---
    bool IsInitialComplete() const noexcept {
        return isInitialComplete_;
    }

    bool IsHidden() const noexcept {
        return isHidden_;
    }

    const SharedPtr<const LightmapPreviewVolume>& Volume() const noexcept {
        return volume_;
    }

    // SetChangedMeshes의 목록에 있는 메시인지다.
    bool IsChangedMesh(const AssetId& mesh) const noexcept;

    // SetChangedMeshes가 목록을 바꾼 횟수다. 달라졌으면 항목의 답을 다시 묻는다.
    uint32 ChangedMeshesRevision() const noexcept {
        return changedMeshesRevision_;
    }

    // (key, lod) 항목의 번호다. 없으면 desc.entries의 크기다.
    usize FindEntry(const LightBakeKey& key, uint32 lod) const noexcept;

    // 굽는 장면에 있던 Static 광원인지다.
    bool HasStaticLight(const LightBakeKey& key) const noexcept;

    // 바뀐 블록 하나를 out에 주고 바뀌지 않은 것으로 적는다. 부를 때마다 앞에 준 것의 다음
    // 블록부터 보므로 계속 바뀌는 자리가 다른 자리를 굶기지 않는다. 바뀐 것이 없으면 거짓이다.
    bool TakeChanged(LightmapPreviewRegion& out) noexcept;

    // region을 다시 바뀐 자리로 적는다(올리지 못했다). TakeChanged가 준 것이어야 한다.
    void ReturnChanged(const LightmapPreviewRegion& region) noexcept;

    // 모든 자리를 바뀐 것으로 적는다(빈 텍스처를 새로 만들었다).
    void MarkAllChanged() noexcept;

    // 바뀐 블록 수, 전체 블록 수, TakeChanged가 지금까지 지나간 블록 수다. 어느 때부터
    // BlockCount개를 지났으면 그때 바뀌어 있던 자리는 모두 준 것이다.
    usize ChangedBlocks() const noexcept {
        return changedBlocks_;
    }

    usize BlockCount() const noexcept {
        return blocks_.Size();
    }

    uint64 PassedBlocks() const noexcept {
        return passedBlocks_;
    }

    // region의 계수 half(0 색, 1 방향)를 줄을 붙여 out에 복사한다. out의 크기는
    // region.TexelCount() × CoefficientTexelBytes다. region은 TakeChanged가 준 것이어야 한다.
    void CopyCoefficients(const LightmapPreviewRegion& region, uint32 half,
                          Span<uint8> out) const noexcept;
    // 하늘 가림을 texel마다 4 byte로 복사한다. hasSkyOcclusion일 때만 부른다.
    void CopySkyOcclusion(const LightmapPreviewRegion& region, Span<uint8> out) const noexcept;

    // 렌더 장면이 적는 상태다.
    void NoteDisplay(const LightmapPreviewDisplay& display) noexcept {
        display_ = display;
    }

    const LightmapPreviewDisplay& Display() const noexcept {
        return display_;
    }

private:
    // 블록 안의 바뀐 사각형이다. right가 0이면 바뀌지 않았다.
    struct Block {
        uint8 left = 0;
        uint8 top = 0;
        uint8 right = 0;
        uint8 bottom = 0;
    };

    struct Image {
        explicit Image(Allocator& allocator) noexcept
            : coefficients(allocator), skyOcclusion(allocator) {
        }

        uint32 blockColumns = 0;
        uint32 blockRows = 0;
        // blocks_에서 이 atlas의 첫 자리다.
        usize firstBlock = 0;
        // 위 절반이 색, 아래 절반이 방향이다.
        Array<Float16> coefficients;
        Array<Color> skyOcclusion;
    };

    static bool IsValid(const LightmapPreviewDesc& desc) noexcept;
    Result<void> AllocateImages() noexcept;
    bool IsInside(const LightmapPreviewRegion& region) const noexcept;
    void MarkChanged(const LightmapPreviewRegion& region) noexcept;
    // block을 changed만큼 더 바뀐 것으로 적는다.
    void MarkBlock(usize block, const Block& changed) noexcept;
    usize BlockAt(uint32 atlas, uint32 x, uint32 y) const noexcept;
    // region의 막대를 out에 덧그린다.
    void DrawBars(const LightmapPreviewRegion& region, uint32 half, uint8* out) const noexcept;
    LightmapPreviewRegion RegionOf(usize block) const noexcept;

    LightmapPreviewDesc desc_;
    Array<ObjectHandle> levels_;
    // Guid 오름차순이다.
    Array<AssetId> changedMeshes_;
    Array<Image> images_;
    Array<Block> blocks_;
    // 블록의 줄마다 막대인 칸의 bit다(블록마다 BlockSize개).
    Array<uint64> bars_;
    SharedPtr<const LightmapPreviewVolume> volume_;
    LightmapPreviewDisplay display_;
    uint64 serial_ = 0;
    uint64 passedBlocks_ = 0;
    usize changedBlocks_ = 0;
    // TakeChanged가 다음에 볼 블록이다.
    usize cursor_ = 0;
    uint32 changedMeshesRevision_ = 0;
    bool isInitialComplete_ = false;
    bool isHidden_ = false;
    bool areBarsShown_ = false;
};

} // namespace rocks

#endif
