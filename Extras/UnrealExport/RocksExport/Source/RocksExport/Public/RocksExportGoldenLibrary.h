#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "RocksExportGoldenLibrary.generated.h"

class UClothingAssetBase;
class UPhysicsAsset;
class USkeletalMesh;

// golden 콘텐츠 생성 스크립트(Scripts/Golden/make_golden_content.py)와 자기 시험이 쓰는 도우미다(UnrealExchange 20.1절
// 5번). UE에는 천을 만드는 스크립트 API가 없어(UClothingAssetFactory는 C++ 전용) 여기에 둔다. 내보내기는 쓰지 않는다.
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
};
