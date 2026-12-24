#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "RocksExportGoldenLibrary.generated.h"

class UAnimMontage;
class UAnimSequence;
class UCurveFloat;

// golden 콘텐츠를 만드는 도우미다(UnrealExchange 12.3절). Python이 쓸 수 없는 프로퍼티(montage의 슬롯 트랙과 섹션,
// 커브 에셋의 키)를 채운다. 자기 시험도 같은 함수로 시험 대상을 만든다.
//
// 게임 스레드에서 부른다.
UCLASS()
class ROCKSEXPORT_API URocksExportGoldenLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Folder(예: "/Game/RxGolden") 아래에 커브 C_GoldenBlend와 montage AM_Golden을 만든다. 저장은 부르는 쪽이 한다.
	// Clip이 null이거나 스켈레톤이 없으면 거짓이다.
	UFUNCTION(BlueprintCallable, Category = "Rocks Export")
	static bool CreateMontageAssets(const FString& Folder, UAnimSequence* Clip);

	// 빈 커브에 키 셋(Cubic·Constant·Linear), 외삽, 기본값을 넣는다.
	static void FillCurve(UCurveFloat& Curve);

	// 새 montage를 채운다. 클립 길이를 L이라 하면:
	// - 트랙 DefaultSlot: 두 번 반복(2L), 역재생으로 앞 절반(L/2).
	// - 트랙 RxUpperBody: 배율 0인 세그먼트(UE는 1배로 재생 — L).
	// - 섹션 Start(0) → Loop(L) → Loop, End(2L)는 다음이 없다.
	// - 이벤트 RxHit(L/2)와 branching point RxWindow(L), float 커브 RxCurve.
	// - 블렌드 인 0.1초 Custom(Curve), 아웃 0.3초 CubicInOut, 트리거 0.2초, RateScale 1.5.
	static void FillMontage(UAnimMontage& Montage, UAnimSequence& Clip, UCurveFloat& Curve);
};
