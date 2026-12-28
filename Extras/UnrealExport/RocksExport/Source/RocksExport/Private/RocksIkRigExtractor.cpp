#include "RocksIkRigExtractor.h"

#include "Rig/IKRigDefinition.h"
#include "Rig/IKRigSkeleton.h"
#include "RocksAssetBody.h"
#include "RocksJsonWriter.h"
#include "RocksPropertyDumper.h"
#include "StructUtils/InstancedStruct.h"

namespace RocksIkRigExtractorPrivate
{
	// 이름이 바뀌었으면 멈춘다(빼지 못한 값이 말없이 섞이지 않게 한다).
	static void Exclude(const UClass* Class, const TCHAR* Name, FRocksPropertyDumper& Dumper)
	{
		const FProperty* Property = FindFProperty<FProperty>(Class, Name);
		check(Property != nullptr);
		Dumper.ExcludeProperty(Property);
	}

	static void WriteName(const TCHAR* Key, FName Name, FRocksJsonWriter& Writer)
	{
		Writer.Key(Key);
		Writer.String(Name.ToString());
	}

	static void WriteSolver(const FInstancedStruct& Solver, FRocksPropertyDumper& Dumper, FRocksJsonWriter& Writer)
	{
		// UE가 로드하면서 빈 솔버를 뺀다(UIKRigDefinition::PostLoad).
		check(Solver.IsValid());
		Writer.BeginObject();
		Writer.Key(TEXT("type"));
		Writer.String(Solver.GetScriptStruct()->GetPathName());
		Writer.Key(TEXT("properties"));
		Dumper.DumpStruct(Solver.GetScriptStruct(), Solver.GetMemory(), Writer);
		Writer.EndObject();
	}
}

void FRocksIkRigExtractor::Extract(UIKRigDefinition& Rig, FRocksAssetBody& OutBody)
{
	using namespace RocksIkRigExtractorPrivate;

	FRocksPropertyDumper Dumper(&Rig);
	for (const TCHAR* Name : {TEXT("Skeleton"), TEXT("Goals"), TEXT("SolverStack"), TEXT("RetargetDefinition")})
	{
		Exclude(UIKRigDefinition::StaticClass(), Name, Dumper);
	}

	for (const TCHAR* Name : {TEXT("CurrentTransform"), TEXT("InitialTransform")})
	{
		Exclude(UIKRigEffectorGoal::StaticClass(), Name, Dumper);
	}

	FRocksJsonWriter Settings(FRocksJsonWriter::EStyle::Pretty, 1);
	Dumper.DumpObject(&Rig, Settings);
	OutBody.Settings = Settings.FinishFragment();

	FRocksJsonWriter Data(FRocksJsonWriter::EStyle::Pretty, 1);
	Data.BeginObject();
	Data.Key(TEXT("goals"));
	Data.BeginArray();
	for (const UIKRigEffectorGoal* Goal : Rig.GetGoalArray())
	{
		Dumper.DumpObject(Goal, Data);
	}

	Data.EndArray();
	Data.Key(TEXT("solvers"));
	Data.BeginArray();
	for (const FInstancedStruct& Solver : Rig.GetSolverStructs())
	{
		WriteSolver(Solver, Dumper, Data);
	}

	Data.EndArray();
	Data.Key(TEXT("excludedBones"));
	Data.BeginArray();
	for (const FName Bone : Rig.GetSkeleton().ExcludedBones)
	{
		Data.String(Bone.ToString());
	}

	Data.EndArray();
	WriteName(TEXT("pelvisBone"), Rig.GetPelvis(), Data);
	WriteName(TEXT("rootBone"), Rig.GetRoot(), Data);
	Data.Key(TEXT("chains"));
	Data.BeginArray();
	for (const FBoneChain& Chain : Rig.GetRetargetChains())
	{
		Dumper.DumpStruct(FBoneChain::StaticStruct(), &Chain, Data);
	}

	Data.EndArray();
	Data.EndObject();
	OutBody.Data = Data.FinishFragment();
	OutBody.References = Dumper.GetReferences();
}
