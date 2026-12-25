#include "RocksPhysicsAssetExtractor.h"

#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "RocksAssetBody.h"
#include "RocksExportCommon.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"

namespace RocksPhysicsAssetExtractorPrivate
{
	// 충돌을 끈 body 쌍이다(번호 순, 쓸 수 없는 항목은 OutDropped로 센다).
	static TArray<FIntPoint> CollectDisabledPairs(const UPhysicsAsset& Asset, int32& OutDropped)
	{
		TArray<FIntPoint> Pairs;
		OutDropped = 0;
		for (const TPair<FRigidBodyIndexPair, bool>& Entry : Asset.CollisionDisableTable)
		{
			// 번호 순서는 UE 생성자가 맞추지만 옛 자산은 저장된 그대로 읽는다.
			const int32 First = FMath::Min(Entry.Key.Indices[0], Entry.Key.Indices[1]);
			const int32 Second = FMath::Max(Entry.Key.Indices[0], Entry.Key.Indices[1]);
			if (First == Second || !Asset.SkeletalBodySetups.IsValidIndex(First) || !Asset.SkeletalBodySetups.IsValidIndex(Second))
			{
				++OutDropped;
				continue;
			}

			Pairs.AddUnique(FIntPoint(First, Second));
		}

		Pairs.Sort([](const FIntPoint& Left, const FIntPoint& Right) { return Left.X != Right.X ? Left.X < Right.X : Left.Y < Right.Y; });
		return Pairs;
	}
}

void FRocksPhysicsAssetExtractor::Extract(UPhysicsAsset& Asset, FRocksAssetBody& OutBody)
{
	using namespace RocksPhysicsAssetExtractorPrivate;

	FRocksPropertyDumper Dumper(&Asset);
	const FProperty* CurrentProfile = FConstraintInstance::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FConstraintInstance, ProfileInstance));
	check(CurrentProfile != nullptr);
	Dumper.ExcludeProperty(CurrentProfile);
	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Asset, Settings);
	OutBody.Settings = Settings.FinishFragment();

	int32 Dropped = 0;
	const TArray<FIntPoint> Pairs = CollectDisabledPairs(Asset, Dropped);
	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("collisionDisabledPairs"));
	Data.BeginArray();
	for (const FIntPoint& Pair : Pairs)
	{
		Data.BeginArray();
		Data.Int(Pair.X);
		Data.Int(Pair.Y);
		Data.EndArray();
	}

	Data.EndArray();
	Data.Key(TEXT("constraintDefaults"));
	Data.BeginArray();
	for (const UPhysicsConstraintTemplate* Constraint : Asset.ConstraintSetup)
	{
		if (Constraint == nullptr)
		{
			Data.Null();
			continue;
		}

		Dumper.DumpStruct(FConstraintProfileProperties::StaticStruct(), &Constraint->GetConstraintProfilePropertiesOrDefault(NAME_None), Data);
	}

	Data.EndArray();
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References = Dumper.GetReferences();
	if (Dropped != 0)
	{
		OutBody.Diagnostics.Add({TEXT("CollisionPairDropped"), RocksExport::SeverityWarning,
			FString::Printf(TEXT("%d disabled collision pairs do not name two different bodies"), Dropped)});
	}
}
