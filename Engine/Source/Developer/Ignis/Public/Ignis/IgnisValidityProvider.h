#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <StaticLightingWorld/LightingValidityProvider.h>

namespace rocks {

class EditorPackageSet;
class StaticMesh;
class StaticMeshBakeDisplacement;
struct TargetProfile;

// 구운 조명이 지금 편집 상태와 맞는지 판정하는 에디터 hook이다(Docs/Design/Ignis 14.9.10절). 저장된
// 지문과 관련 광원은 조명 자료의 에디터 패키지에서, 메시 모양 키는 메시의 에디터 패키지에서 읽어
// 에셋마다 캐시하고, 추출과 같은 함수로 지금 지문을 만들어 견준다.
//
// hook 함수는 패키지를 열지 않는다. proxy를 만들거나 Level을 편입하는 중에 불리기 때문이다. 모르는
// 에셋은 읽을 일로 적고 "유효"로 답한다. 읽기는 Update가 프레임마다 정한 수만큼 하고, 읽을 일이 다
// 끝나면 Revision을 한 번 올려 등록부가 다시 묻게 한다.
//
// - 다시 읽기: 고친 뒤 저장하지 않은 패키지는 편집 세대, 그 밖은 파일 지문이 달라지면 다시 읽는다.
//   그동안은 옛 값으로 답한다. 열고 닫기만 해서는 다시 읽지 않는다(결정 IGD64). 조립 메시는 부품과
//   높이 텍스처가 달라져도 다시 읽는다(결정 IGD152).
// - 읽을 수 없는 메시를 쓰는 인스턴스는 무효이고, 읽을 수 없는 조명 자료는 판정하지 않는다(유효).
//   에셋마다 한 번 Warning을 남긴다.
// - 잠깐 읽을 수 없으면(다른 프로그램이 파일을 쥠, 메모리 부족 등) 앞선 값과 답을 그대로 두고
//   RetryUpdates번 뒤에 다시 읽는다. 읽을 수 있게 될 때까지 Warning은 한 번이다.
//
// 사용 예(편집기 셸):
//   IgnisValidityProvider provider(packages, HostProfile::CreateRaw(this, &Shell::Profile));
//   LightingValidityProvider* previous = SetLightingValidityProvider(&provider);
//   // 프레임마다
//   provider.Update();
//   (void)registry->UpdateValidity();
//   // packages를 닫기 전에
//   (void)SetLightingValidityProvider(previous);
//
// packages는 이 객체보다 오래 산다. 게임 스레드 전용이다.
class ROCKS_IGNIS_API IgnisValidityProvider final : public LightingValidityProvider {
public:
    // Update 한 번에 여는 에셋과 달라졌는지 보는 에셋의 기본 상한이다. 시간이 아니라 개수로 둔다.
    static constexpr uint32 DefaultReads = 8;
    static constexpr uint32 DefaultChecks = 256;
    // 잠깐 읽을 수 없던 에셋을 다시 읽기까지의 Update 횟수다.
    static constexpr uint32 RetryUpdates = 30;

    // 이 에디터의 대상 프로파일을 준다(성공이면 null이 아니다). 메시의 LOD 그룹은 플랫폼마다 굽기
    // LOD의 모양을 바꾸므로, 굽기(BakeExtractOptions::profile)와 같은 프로파일이어야 한다. LOD
    // 그룹이 있는 메시나 그런 부품을 가진 조립 메시를 읽을 때만 부르고, 돌려준 프로파일은 그 Update
    // 동안 쓴다.
    //
    // 읽지 못하면 그 오류를 돌려준다. 메시를 읽지 못한 것과 같이 다룬다: 잠깐의 실패
    // (IsPassingFailure)면 앞선 답을 두고 다시 읽고, 아니면 그 메시를 쓰는 인스턴스는 무효다.
    using HostProfile = Delegate<Result<const TargetProfile*>()>;

    // 에셋이나 설정의 잘못이 아니라 나중에 같은 읽기가 성공할 수 있는 실패인지다(메모리 부족, 다른
    // 프로그램이 파일을 쥠 등).
    static bool IsPassingFailure(ErrorCode error) noexcept;

    // hostProfile을 주지 않으면 LOD 그룹의 보정이 없는 것으로 본다.
    explicit IgnisValidityProvider(EditorPackageSet& packages,
                                   HostProfile hostProfile = {}) noexcept;
    ~IgnisValidityProvider() override;

    IgnisValidityProvider(const IgnisValidityProvider&) = delete;
    IgnisValidityProvider& operator=(const IgnisValidityProvider&) = delete;

    // 아는 에셋을 돌아가며 checks개까지 달라졌는지 보고, 읽을 에셋을 reads개까지 읽는다. 조립
    // 메시는 부품까지 센다. 읽으려고 연 패키지는 바로 닫는다. 프레임에 한 번, 등록부의
    // UpdateValidity보다 먼저 부른다. FindTable이 준 포인터는 여기서 무효가 된다. hook 함수 안에서
    // 부르지 않는다.
    void Update(uint32 reads = DefaultReads, uint32 checks = DefaultChecks) noexcept;

    // 아직 읽지 않은 에셋 수다(진단·시험).
    usize PendingCount() const noexcept;

    // 제약을 적용한 메시의 라이트맵 해상도다. 아직 읽지 않았거나 읽을 수 없는 메시, 라이트맵을 받지
    // 않는 조립 메시면 비어 있다.
    // 처음 묻는 메시는 읽을 일로 적으며, 다 읽으면 Revision이 오른다.
    Optional<int32> FindLightmapResolution(AssetId mesh) noexcept;

    // 에셋을 읽은 누적 수다(진단·시험).
    uint64 ReadCount() const noexcept {
        return readCount_;
    }

    uint32 FingerprintVersion() const noexcept override;

    uint64 Revision() const noexcept override {
        return revision_;
    }

    const LightingValidityTable* FindTable(AssetId lightingData) noexcept override;
    bool IsInstanceValid(World& world, ObjectHandle component,
                         const LightmapInstanceEntry& entry) noexcept override;
    bool AreInstancesValid(World& world, const LightBakeInstanceQuery& query,
                           const LightmapInstanceEntry& entry) noexcept override;
    bool IsLightValid(World& world, ObjectHandle light,
                      const LightBakeLightEntry& entry) noexcept override;

private:
    enum class AssetKind : uint8 {
        Mesh,
        LightingData
    };

    struct AssetState;
    struct StampedAsset;

    // id의 상태다. 처음이면 읽을 일로 적는다. 할당에 실패하거나 다른 종류로 아는 id면 null이다.
    AssetState* Ask(AssetId id, AssetKind kind) noexcept;
    void Enqueue(AssetState& state) noexcept;
    // 앞선 값을 두고 나중에 다시 읽게 한다(잠깐 읽을 수 없음).
    void Postpone(AssetState& state, ErrorCode error) noexcept;
    // 에셋을 읽어 값을 바꾼다. 답이 달라질 수 있으면 참이다.
    bool Read(AssetState& state) noexcept;
    // 아래 여섯은 성공할 때만 state를 바꾼다. parts에는 실패해도 그때까지 읽은 다른 에셋을 담는다.
    Result<void> ReadValue(AssetState& state, Array<StampedAsset>& parts) noexcept;
    Result<void> ReadPackage(AssetState& state, ObjectHandle package,
                             Array<StampedAsset>& parts) noexcept;
    Result<void> ReadMesh(AssetState& state, ObjectHandle mesh,
                          Array<StampedAsset>& parts) noexcept;
    Result<void> ReadPlainMesh(AssetState& state, ObjectHandle mesh, bool hasDisplacementMaps,
                               Array<StampedAsset>& parts) noexcept;
    Result<void> ReadPlainShape(AssetState& state, const StaticMesh& mesh,
                                const StaticMeshBakeDisplacement& displacement) noexcept;
    Result<void> ReadAssembly(AssetState& state, ObjectHandle mesh,
                              Array<StampedAsset>& parts) noexcept;
    // 방금 읽어 아직 열려 있는 dependencies를 지금의 판과 함께 parts에 더한다.
    Result<void> StampParts(const Array<AssetId>& dependencies,
                            Array<StampedAsset>& parts) noexcept;
    // 마지막으로 읽은 뒤에 state나 그것이 기댄 에셋이 달라졌는지다.
    bool IsStale(const AssetState& state) const noexcept;

    EditorPackageSet& packages_;
    HostProfile hostProfile_;
    // 주소가 고정되어 표 포인터가 다음 Update까지 산다.
    Array<UniquePtr<AssetState>> assets_;
    // 에셋 id → assets_ 번호다.
    HashMap<Guid, usize> indices_;
    // 읽을 에셋 번호다. queueHead_부터 남았고 다 읽으면 비운다.
    Array<usize> queue_;
    usize queueHead_ = 0;
    // 다음에 달라졌는지 볼 번호다.
    usize cursor_ = 0;
    uint64 revision_ = 0;
    uint64 readCount_ = 0;
    uint64 updateCount_ = 0;
    // 마지막 Revision 뒤로 답이 달라질 수 있는 값이 있다.
    bool changed_ = false;
};

} // namespace rocks
