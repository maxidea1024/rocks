#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "RocksExportGoldenLibrary.generated.h"

class UAnimMontage;
class UAnimSequence;
class UCurveFloat;
class USkeleton;

// golden 콘텐츠를 만드는 도우미다(UnrealExchange 12.3절). Python이 쓸 수 없는 프로퍼티(montage의 슬롯 트랙과 섹션,
// 커브 에셋의 키)를 채운다. 자기 시험도 같은 함수로 시험 대상을 만든다.
//
// 게임 스레드에서 부른다.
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
};
