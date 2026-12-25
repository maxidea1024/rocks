#pragma once

#include <Animation/BoneBlendProfile.h>
#include <Animation/BoneHierarchy.h>
#include <AssetRuntime/Package.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/SoftObjectRef.h>

// 스켈레톤 에셋이다(Docs/Design/MeshAnimationAssets 6.2·6.4절, UE USkeleton).
namespace rocks {

// 본마다 이동 트랙을 리타깃하는 방식이다(UE EBoneTranslationRetargetingMode와 같은 순서·뜻). 번호는
// 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class BoneTranslationRetarget : uint8 {
    // 애니메이션의 이동을 그대로 쓴다(UE 기본).
    Animation = 0,
    // 스켈레톤 기준 pose 이동을 쓴다.
    Skeleton = 1,
    // 애니메이션 이동을 스켈레톤 길이 비율로 늘인다.
    AnimationScaled = 2,
    // 애니메이션 이동의 기준 pose 대비 차이를 더한다.
    AnimationRelative = 3,
    // 방향과 길이를 맞춘다.
    OrientAndScale = 4
};

// BoneTranslationRetarget 값의 수다.
inline constexpr uint32 BoneTranslationRetargetCount = 5;

// 가상 본 이름의 접두사다(UE VirtualBoneNameHelpers::VirtualBonePrefix, ASCII 대소문자 무시).
inline constexpr StringView VirtualBonePrefix{"VB "};

// 원본 본 둘 사이에 두는 가상 본이다(UE FVirtualBone). 계층에 저장하지 않고 로드 때
// 덧붙인다(6.1절).
ROCKS_STRUCT()
struct VirtualBone {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name sourceBone;
    ROCKS_PROPERTY() Name targetBone;
    // "VB " 접두사로 시작한다.
    ROCKS_PROPERTY() Name name;
};

// 본에 붙은 소켓이다(UE USkeletalMeshSocket — Rocks는 값 구조체, 결정 MA-D6).
ROCKS_STRUCT()
struct BoneSocket {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(DisplayOnly, Category = "Socket Parameters", DisplayName = "Socket Name")
    Name name;
    ROCKS_PROPERTY(DisplayOnly, Category = "Socket Parameters") Name boneName;
    ROCKS_PROPERTY(Edit, Category = "Socket Parameters") Vec3d relativeLocation;
    ROCKS_PROPERTY(Edit, Category = "Socket Parameters") Rotator<double> relativeRotation;
    ROCKS_PROPERTY(Edit, Category = "Socket Parameters") Vec3d relativeScale = Vec3d(1.0, 1.0, 1.0);
    ROCKS_PROPERTY(Edit, Category = "Socket Parameters") bool forceAlwaysAnimated = true;
};

// 스켈레톤 커브 정보다(UE FCurveMetaData — 이름, 머티리얼·morph 표시, 연결 본, LOD 상한).
ROCKS_STRUCT()
struct SkeletonCurveInfo {
    ROCKS_GENERATED_BODY()

    explicit SkeletonCurveInfo(Allocator& allocator) noexcept : linkedBones(allocator) {
    }

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() bool isMaterial = false;
    ROCKS_PROPERTY() bool isMorphTarget = false;
    ROCKS_PROPERTY() Array<Name> linkedBones;
    ROCKS_PROPERTY() uint8 maxLod = NumericLimits<uint8>::Max();
};

// 애니메이션 슬롯 그룹이다(UE FAnimSlotGroup — Docs/Design/AnimationComposition 2장). 한 그룹에서는
// 새 컴포지션 재생이 앞 재생을 끊는다.
ROCKS_STRUCT()
struct AnimationSlotGroup {
    ROCKS_GENERATED_BODY()

    explicit AnimationSlotGroup(Allocator& allocator) noexcept : slots(allocator) {
    }

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Array<Name> slots;
};

// 항상 있는 슬롯 그룹과 그 슬롯의 이름이다(UE FAnimSlotGroup::DefaultGroupName·DefaultSlotName).
inline constexpr StringView DefaultAnimationSlotGroupName{"DefaultGroup"};
inline constexpr StringView DefaultAnimationSlotName{"DefaultSlot"};

// FindAnimationSlotGroup이 스켈레톤에 적혀 있지 않은 기본 그룹을 가리키는 번호다.
inline constexpr uint32 ImplicitAnimationSlotGroup = NumericLimits<uint32>::Max();

// 이름 있는 리타깃 기준 pose다(UE FReferencePose). 보존 필드다.
ROCKS_STRUCT()
struct NamedReferencePose {
    ROCKS_GENERATED_BODY()

    explicit NamedReferencePose(Allocator& allocator) noexcept : pose(allocator) {
    }

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Array<Transform> pose;
};

// 스켈레톤 에셋이다(6.2절). 메시·클립이 본 이름으로 맞추는 공통 본 계층과 본별 리타깃 방식, 가상
// 본, 소켓, 커브 정보, 슬롯 그룹, 본별 블렌드 프로필, 보존 필드(리타깃 원본·호환 스켈레톤)를
// 담는다.
//
// 사용 예(검증):
//   SkeletonDiagnostic failure;
//   if (auto valid = ValidateSkeleton(*skeleton, names, allocator, &failure); !valid) {
//       Report(AssetDiagnosticName(failure.code), SkeletonIssueName(failure.issue), failure.index);
//   }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class Skeleton final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit Skeleton(Allocator& allocator) noexcept
        : bones(allocator), retargetModes(allocator), virtualBones(allocator), sockets(allocator),
          curves(allocator), slotGroups(allocator), blendProfiles(allocator),
          retargetSources(allocator), compatibleSkeletons(allocator) {
    }

    ROCKS_PROPERTY() BoneHierarchy bones;
    // bones와 같은 길이다(구현 — 애니메이션 평가가 쓴다).
    ROCKS_PROPERTY(Edit, Category = "Skeleton", FixedSize,
                   DisplayName = "Translation Retargeting Modes",
                   Help = "Translation retargeting mode of each bone.")
    Array<BoneTranslationRetarget> retargetModes;
    ROCKS_PROPERTY() Array<VirtualBone> virtualBones;
    ROCKS_PROPERTY() Array<BoneSocket> sockets;
    ROCKS_PROPERTY() Array<SkeletonCurveInfo> curves;
    // 슬롯 그룹이다. DefaultGroup의 DefaultSlot은 여기 없어도 항상 있다(FindAnimationSlotGroup).
    ROCKS_PROPERTY() Array<AnimationSlotGroup> slotGroups;
    // 본별 블렌드 프로필이다. 이름은 서로 다르다.
    ROCKS_PROPERTY(Edit, Category = "Blend Profiles") Array<BoneBlendProfile> blendProfiles;
    ROCKS_PROPERTY() Array<NamedReferencePose> retargetSources;
    ROCKS_PROPERTY(Edit, Category = "Compatible Skeletons")
    Array<SoftObjectRef<Skeleton>> compatibleSkeletons;
    ROCKS_PROPERTY(Edit, Category = "Compatible Skeletons")
    bool useRetargetModesFromCompatibleSkeleton = false;
};

// skeleton이 6.2·6.4절 불변식을 지키는지 본다. 차례: 본 계층(ValidateBoneHierarchy), retargetModes
// 길이·값, 가상 본(이름 접두사·유일·쌍 유일·원본과 대상이 본 또는 앞 가상 본), 소켓(이름 유일·본
// 또는 가상 본·유한 변환), 커브(이름 유일·연결 본), 슬롯 그룹(이름 유일, 슬롯은 모든 그룹에서
// 유일), 본별 블렌드 프로필(이름 유일·방식 값·본 이름 유일·유한하고 0 이상인 scale), 리타깃
// 원본(이름 유일·유한 pose). compatibleSkeletons와 프로필의 본이 스켈레톤에 있는지는 보지 않는다.
//
// 인자: names는 skeleton의 Name을 발급한 pool이다(가상 본 접두사를 원문으로 본다). scratch는 이름
// 정렬 표의 할당기다.
// 오류: 위반은 failure->code InvalidSkeletonData, ErrorCode InvalidArgument(본 수만
// CapacityExceeded)다. 이름 원문을 읽지 못하면(stale 토큰 등) 그 pool 오류, 할당 실패는 그 오류이고
// 진단 코드는 None이다.
// 스레드: skeleton을 읽기만 한다.
ROCKS_ANIMATION_API Result<void> ValidateSkeleton(const Skeleton& skeleton, NamePool& names,
                                                  Allocator& scratch,
                                                  SkeletonDiagnostic* failure = nullptr) noexcept;

// slot이 속한 슬롯 그룹의 번호(skeleton.slotGroups)다. DefaultSlot은 스켈레톤에 적혀 있지 않아도
// DefaultGroup에 있는 것으로 본다. 그 그룹도 적혀 있지 않으면 ImplicitAnimationSlotGroup이다.
// 스켈레톤이 DefaultSlot을 다른 그룹에 적었으면 그 그룹이다.
//
// 인자: names는 skeleton의 Name을 발급한 pool이다.
// 오류: 없는 슬롯(None 포함) NotFound, pool 조회의 오류. 스레드: 읽기만 한다. 할당하지 않는다.
//
// 사용 예:
//   auto group = FindAnimationSlotGroup(*skeleton, names, track.slot);
//   if (!group) { ... }   // 스켈레톤에 없는 슬롯
ROCKS_ANIMATION_API Result<uint32>
FindAnimationSlotGroup(const Skeleton& skeleton, const NamePool& names, Name slot) noexcept;

// Animation 리플렉션 타입(BoneInfo·BoneHierarchy·Skeleton 등)을 등록한다(생성 집계 함수
// generated::Animation::RegisterModuleTypes를 부른다 — 의존 모듈 타입도 함께). 도구·시험은 직접,
// 엔진은 애니메이션 에셋 모듈이 부른다.
ROCKS_ANIMATION_API Result<void> RegisterAnimationTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
