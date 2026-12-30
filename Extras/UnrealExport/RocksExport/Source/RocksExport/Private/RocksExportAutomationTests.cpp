#include "Misc/AutomationTest.h"
#include "RocksExportSelfTest.h"

// UE Automation 시험 RocksExport.*이다(12.2절). commandlet -SelfTest와 같은 함수를 부른다.
#if WITH_DEV_AUTOMATION_TESTS

namespace RocksExportAutomationPrivate
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter;

	static bool Report(FAutomationTestBase& Test, void (*Run)(TArray<FString>&))
	{
		TArray<FString> Errors;
		Run(Errors);
		for (const FString& Error : Errors)
		{
			Test.AddError(Error);
		}

		// 돌지 않은 시험은 경고로 보인다(통과와 구별한다).
		for (const FString& Reason : RocksExportSelfTest::TakeNotRun())
		{
			Test.AddWarning(Reason);
		}

		return Errors.IsEmpty();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportBlake3Test, "RocksExport.Blake3", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportNumberFormatTest, "RocksExport.NumberFormat", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportJsonWriterTest, "RocksExport.JsonWriter", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportPropertyDumpTest, "RocksExport.PropertyDump", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportBundleWriterTest, "RocksExport.BundleWriter", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportDeterminismTest, "RocksExport.ExportDeterminism", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportTextureTest, "RocksExport.TextureExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportStaticMeshTest, "RocksExport.StaticMeshExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportSkeletalTest, "RocksExport.SkeletalExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportClothingTest, "RocksExport.ClothingExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportControlRigTest, "RocksExport.ControlRigExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportRigNodeListTest, "RocksExport.RigNodeList", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportAnimationTest, "RocksExport.AnimationExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportAttributeTest, "RocksExport.AttributeExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportMontageTest, "RocksExport.MontageExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportBlendSpaceTest, "RocksExport.BlendSpaceExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportPhysicalMaterialTest, "RocksExport.PhysicalMaterialExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportPhysicalMaterialMaskTest, "RocksExport.PhysicalMaterialMaskExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportPhysicsAssetTest, "RocksExport.PhysicsAssetExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportLodSettingsTest, "RocksExport.SkeletalMeshLodSettingsExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportGrassTypeTest, "RocksExport.GrassTypeExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportMaterialTest, "RocksExport.MaterialExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportSubstrateTest, "RocksExport.SubstrateExtraction", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportBakingTest, "RocksExport.MaterialBaking", RocksExportAutomationPrivate::Flags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksExportMeshWriterTest, "RocksExport.MeshWriterEdgeCases", RocksExportAutomationPrivate::Flags)

bool FRocksExportBlake3Test::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunBlake3);
}

bool FRocksExportNumberFormatTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunNumberFormat);
}

bool FRocksExportJsonWriterTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunJsonWriter);
}

bool FRocksExportPropertyDumpTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunPropertyDump);
}

bool FRocksExportBundleWriterTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunBundleWriter);
}

bool FRocksExportDeterminismTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunExportDeterminism);
}

bool FRocksExportTextureTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunTextureExtraction);
}

bool FRocksExportStaticMeshTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunStaticMeshExtraction);
}

bool FRocksExportSkeletalTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunSkeletalExtraction);
}

bool FRocksExportClothingTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunClothingExtraction);
}

bool FRocksExportControlRigTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunControlRigExtraction);
}

bool FRocksExportRigNodeListTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunRigNodeList);
}

bool FRocksExportAnimationTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunAnimationExtraction);
}

bool FRocksExportAttributeTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunAttributeExtraction);
}

bool FRocksExportMontageTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunMontageExtraction);
}

bool FRocksExportBlendSpaceTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunBlendSpaceExtraction);
}

bool FRocksExportPhysicalMaterialTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunPhysicalMaterialExtraction);
}

bool FRocksExportPhysicalMaterialMaskTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunPhysicalMaterialMaskExtraction);
}

bool FRocksExportPhysicsAssetTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunPhysicsAssetExtraction);
}

bool FRocksExportLodSettingsTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunSkeletalMeshLodSettingsExtraction);
}

bool FRocksExportGrassTypeTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunGrassTypeExtraction);
}

bool FRocksExportMaterialTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunMaterialExtraction);
}

bool FRocksExportSubstrateTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunSubstrateExtraction);
}

bool FRocksExportBakingTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunMaterialBaking);
}

bool FRocksExportMeshWriterTest::RunTest(const FString&)
{
	return RocksExportAutomationPrivate::Report(*this, &RocksExportSelfTest::RunMeshWriterEdgeCases);
}

#endif
