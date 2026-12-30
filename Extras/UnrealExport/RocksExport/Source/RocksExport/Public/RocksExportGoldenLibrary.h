#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "RocksExportGoldenLibrary.generated.h"

class UAnimMontage;
class UAnimSequence;
class UBlendSpace;
class UBlendSpace1D;
class UClothingAssetBase;
class UCurveFloat;
class UIKRetargeter;
class UIKRigDefinition;
class UPhysicalMaterialMask;
class UPhysicsAsset;
class USkeletalMesh;
class USkeleton;
struct FBlendSample;

// golden 콘텐츠 생성 스크립트(Scripts/Golden/make_golden_content.py)와 자기 시험이 쓰는 도우미다(UnrealExchange 12.3절,
// 20.1절 5번). Python이 쓸 수 없는 프로퍼티(montage의 슬롯 트랙과 섹션, 커브 에셋의 키)를 채우고, UE에 스크립트 API가 없는
// 일(천 만들기 — UClothingAssetFactory는 C++ 전용)을 한다. 내보내기는 쓰지 않는다.
//
// 사용 예(Python):
//   cape = unreal.RocksExportGoldenLibrary.create_cloth_from_section(mesh, 0, 1, "Cape")
//   unreal.RocksExportGoldenLibrary.paint_cloth_max_distance(cape, "Drop", 40.0)
//
// 게임 스레드에서 부른다. 실패는 로그 오류와 nullptr·false다.
UCLASS()
class ROCKSEXPORT_API URocksExportGoldenLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Folder(예: "/Game/RxGolden") 아래에 커브 C_GoldenBlend와 montage AM_Golden을 만들고, Clip의 스켈레톤에 블렌드
	// 프로필을 더한다. 저장은 부르는 쪽이 한다(스켈레톤도). Clip이 null이거나 스켈레톤이 없으면 거짓이다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export")
	static bool CreateMontageAssets(const FString& Folder, UAnimSequence* Clip);

	// 빈 커브에 키 셋(Cubic·Constant·Linear), 외삽, 기본값을 넣는다.
	static void FillCurve(UCurveFloat& Curve);

	// 스켈레톤에 블렌드 프로필 RxFast(TimeFactor — 마지막 본 0.5, 그 부모 0)와 RxSoft(WeightFactor — 마지막 본 0.25)를
	// 더한다. 본이 둘 이상이어야 한다. 같은 이름이 있으면 그대로 둔다.
	static void AddBlendProfiles(USkeleton& Skeleton);

	// 블렌드 인에 RxFast, 블렌드 아웃에 RxSoft와 관성 블렌드를 쓰게 한다. Skeleton에 AddBlendProfiles를 불렀어야 한다.
	static void UseBlendProfiles(UAnimMontage& Montage, USkeleton& Skeleton);

	// 새 montage를 채운다. 클립 길이를 L이라 하면:
	// - 트랙 DefaultSlot: 두 번 반복(2L), 역재생으로 앞 절반(L/2).
	// - 트랙 RxUpperBody: 배율 0인 세그먼트(UE는 1배로 재생 — L).
	// - 섹션 Start(0) → Loop(L) → Loop, End(2L)는 다음이 없다.
	// - 이벤트 RxHit(L/2)와 branching point RxWindow(L), float 커브 RxCurve.
	// - 블렌드 인 0.1초 Custom(Curve), 아웃 0.3초 CubicInOut, 트리거 0.2초, RateScale 1.5.
	static void FillMontage(UAnimMontage& Montage, UAnimSequence& Clip, UCurveFloat& Curve);

	// 스킨 메시 편집기의 "Create Clothing Data from Section"과 "Apply Clothing Data"를 이어서 한다: LodIndex LOD의
	// SectionIndex 섹션을 시뮬레이션 메시로 하는 천 Name을 만들어 메시에 넣고 그 섹션에 묶는다(천의 LOD 0). 섹션은 메시에
	// 남는다. 이미 천이 붙은 섹션이면 실패다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static UClothingAssetBase* CreateClothFromSection(USkeletalMesh* Mesh, int32 LodIndex, int32 SectionIndex, const FString& Name);

	// 천의 모든 LOD에 MaxDistance map 하나(이름 MapName, 켜짐)만 남기고 높이로 칠한다: 가장 높은 정점은 0(고정 입자),
	// 가장 낮은 정점은 MaxDistance, 그 사이는 비례한다. 칠한 값은 천 칠하기 도구처럼 시뮬레이션 메시에 밀어 넣는다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool PaintClothMaxDistance(UClothingAssetBase* Cloth, FName MapName, float MaxDistance);

	// Object의 속성 Property에 UE 글자 표현 Value를 넣는다(예: MassMode에 "UniformMass"). Python이 볼 수 없는
	// enum(EClothMassMode처럼 BlueprintType이 아닌 것)을 쓰는 속성 때문에 둔다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool SetPropertyText(UObject* Object, FName Property, const FString& Value);

	// 물리 에셋의 body(USkeletalBodySetup) 목록이다(배열 순서). 배열이 Python에 보이지 않아(편집 표시 없는 UPROPERTY) 둔다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static TArray<UObject*> GetPhysicsBodies(UPhysicsAsset* Asset);

	// 물리 에셋의 constraint(UPhysicsConstraintTemplate) 목록이다(배열 순서).
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static TArray<UObject*> GetPhysicsConstraints(UPhysicsAsset* Asset);

	// 물리 에셋의 body 둘 사이 충돌을 끈다(물리 에셋 편집기의 "Disable Collision"). 번호가 body가 아니거나 같으면 실패다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool DisablePhysicsCollision(UPhysicsAsset* Asset, int32 First, int32 Second);

	// 물리 재질 마스크를 Folder/Name에 만들고 여덟 색 그림을 넣는다(UnrealExchange 19.7절). 그림을 넣는 함수가 C++
	// 전용이라 둔다. 저장은 부르는 쪽이 한다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static UPhysicalMaterialMask* CreateMaterialMask(const FString& Folder, const FString& Name);

	// 빈 마스크를 위 내용으로 채운다: UV 채널 1, X는 Clamp, Y는 Mirror, 폭 8·높이 2의 BGRA8 그림이다. 윗줄은 빨강, 초록,
	// 파랑, 청록, 자홍, 노랑, 흰색, 검정이고 아랫줄은 그 역순이다. UE의 색 번호 만들기는 폭이 8의 배수인 그림만 받는다.
	static void FillMaterialMask(UPhysicalMaterialMask& Mask);

	// 재생 비교용 Blend Space 셋을 Folder 아래에 만들고, 고정 60 Hz로 진행한 재생 위치와 표본 가중을 로그로 남긴다
	// (UnrealExchange 23.7절). 길이가 다른 클립 셋(걷기, 뛰기, 달리기 순서)의 스켈레톤이 같아야 한다. 저장은 부르는 쪽이 한다.
	// - BS_GoldenLine: 1차원. 입력은 스프링, 가중은 일정한 속도로 완화하고, 재생 속도를 축에 맞춘다.
	// - BS_GoldenPlane: 2차원. 감싸는 방향 축과 속도 축, 삼각형 보간, 두 축의 완화 방식이 다르다.
	// - BS_GoldenGrid: 같은 표본을 격자로 보간한다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool CreateBlendAssets(const FString& Folder, UAnimSequence* Walk, UAnimSequence* Jog, UAnimSequence* Run);

	// 클립의 길이를 프레임 수로 바꾼다. 줄이면 뒤쪽을 자르고, 늘리면 마지막 자세가 이어진다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool SetClipFrames(UAnimSequence* Clip, int32 FrameCount);

	// 빈 1차원, 2차원 Blend Space를 위 내용으로 채운다.
	static void FillLineBlend(UBlendSpace1D& BlendSpace, UAnimSequence& Walk, UAnimSequence& Jog, UAnimSequence& Run);
	static void FillPlaneBlend(UBlendSpace& BlendSpace, UAnimSequence& Walk, UAnimSequence& Jog, UAnimSequence& Run, bool bUseGrid);

	// 표본 하나를 고칠 수 있게 돌려준다(UE의 배열은 protected다). 자기 시험이 유효하지 않은 표본을 만들 때도 쓴다.
	static FBlendSample& EditBlendSample(UBlendSpace& BlendSpace, int32 Index);

	// 리타기팅 golden의 에셋 셋을 Folder 아래에 만든다: IK_GoldenTall(Source의 rig), IK_GoldenShort(Target의 rig), 둘을 잇는
	// RTG_Golden. 내용은 FillIkRig와 FillRetargeter가 채운다. 저장은 부르는 쪽이 한다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool CreateRetargetAssets(const FString& Folder, USkeletalMesh* Source, USkeletalMesh* Target);

	// 재생 비교용 pose를 글자 파일로 쓴다(UnrealExchange 26.7절). Retargeter는 CreateRetargetAssets가 만든 것이어야 한다. 저장하기
	// 전에 부르며, op과 솔버와 팔 IK의 켜짐을 잠시 바꿨다가 되돌린다. 자리는 component 공간이고 30 Hz로 12 프레임을 진행한다.
	// - source <프레임> <본> <이동 셋> <회전 넷>: 넣은 pose다. 모든 프레임이 있다.
	// - run <이름> <켠 솔버> <켠 op>: 다음 target 줄들의 설정이다. op이나 솔버를 하나씩 켜 본다. 솔버가 없으면 -1이다.
	// - target <프레임> <본> <이동 셋> <회전 넷>: UE의 결과다. 프레임 5와 11만 쓴다.
	// - goal <프레임> <목표> <이동 셋> <회전 넷>: op이 정한 목표다(Hand, Foot, Knee 차례). IK op을 켠 때만 있다.
	// 한 번에 걸린 시간은 로그 "RXGOLDEN retarget <이름> <시간> us"로 남긴다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool WriteRetargetPoses(UIKRetargeter* Retargeter, USkeletalMesh* Source, USkeletalMesh* Target, const FString& File);

	// 클립에 애니메이션 속성 여섯(타입마다 하나)을 더하고, UE가 낸 값을 로그 "RXGOLDEN attribute <본> <이름> <시각> <값>"으로 남긴다
	// (UnrealExchange 7.2절 9번). 클립의 길이는 1초이고 스켈레톤에 본이 둘 이상이어야 한다. 저장은 부르는 쪽이 한다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool AddClipAttributes(UAnimSequence* Clip);

	// Control Rig golden의 에셋 일곱을 Folder 아래에 만든다(UnrealExchange 28.14절): 팔 IK, 척추의 스플라인과 사슬 IK, 조준과
	// 제약과 스프링, 다른 rig의 함수를 부르는 반복과 그 라이브러리, 같은 모듈 둘을 끼운 조립 rig와 그 모듈. 저장은 부르는 쪽이
	// 한다. 거부된 것이 있으면 거짓이다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool CreateControlRigAssets(const FString& Folder);

	// 위 rig를 UE가 돌린 자세를 글자 파일로 쓴다. 30 Hz로 12 프레임을 진행하고 프레임마다 모든 본과 컨트롤을 흔든다.
	// - rig <이름>: 다음 줄들의 rig다. 라이브러리와 모듈은 없다.
	// - bone <프레임> <본> <이동 셋> <회전 넷> <크기 셋>: 넣은 로컬 변환이다.
	// - float·position·transform <프레임> <컨트롤> <값>: 넣은 컨트롤의 값이다.
	// - result <프레임> <본> <이동 셋> <회전 넷> <크기 셋>: 돌린 뒤의 전역 변환이다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export|Golden")
	static bool WriteControlRigPoses(const FString& Folder, const FString& File);

	// 빈 IK rig를 UE 편집기와 같은 순서로 채운다(UnrealExchange 25.7절): 목표 셋, 여섯 솔버 하나씩(값은 기본값과 다르고
	// 첫 솔버는 꺼짐), 뺀 본 둘, 골반과 루트, 사슬 여섯. 메시의 본 이름은 UE 마네킹과 같아야 한다. 거부된 것이 있으면 거짓이다.
	static bool FillIkRig(UIKRigDefinition& Rig, USkeletalMesh& Mesh);

	// 빈 리타기터를 채운다(UnrealExchange 26.7절): op 스물하나(IK op 하나와 그 목표 op 여덟), 두 뼈대의 pose, 프로필 둘,
	// 부모가 있는 오버라이드 묶음 둘, 변수 셋. rig는 FillIkRig로 채운 것이어야 한다. 거부된 것이 있으면 거짓이다.
	static bool FillRetargeter(UIKRetargeter& Retargeter, UIKRigDefinition& Source, UIKRigDefinition& Target);
};
