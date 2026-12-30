#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ParityScene.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, UeUiParityDump)

namespace ParityTestsPrivate
{
	// 장면 묶음 하나(Scenes.json의 Suite 배열)를 실행해 Dump/<Suite>.json에 쓴다. Rocks.ToolTests
	// ue-ui-parity-dump가 Scenes.json을 프로젝트 폴더에 두고 결과를 거둔다(47.4절).
	static bool RunSuite(FAutomationTestBase& Test, const TCHAR* Suite)
	{
		if (!FSlateApplication::IsInitialized())
		{
			Test.AddError(TEXT("FSlateApplication is not initialized"));
			return false;
		}

		const FString ScenesPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Scenes.json"));
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *ScenesPath))
		{
			Test.AddError(FString::Printf(TEXT("cannot read %s"), *ScenesPath));
			return false;
		}

		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			Test.AddError(FString::Printf(TEXT("cannot parse %s"), *ScenesPath));
			return false;
		}

		const TArray<TSharedPtr<FJsonValue>>* Scenes = nullptr;
		if (!Root->TryGetArrayField(Suite, Scenes))
		{
			Test.AddError(FString::Printf(TEXT("Scenes.json has no '%s' suite"), Suite));
			return false;
		}

		TArray<TSharedPtr<FJsonValue>> Results;
		for (const TSharedPtr<FJsonValue>& Scene : *Scenes)
		{
			FString Error;
			const TSharedPtr<FJsonObject> Result = FParityScene::Run(Scene->AsObject(), Error);
			if (!Result.IsValid())
			{
				Test.AddError(Error);
				return false;
			}

			Results.Add(MakeShared<FJsonValueObject>(Result));
		}

		TSharedRef<FJsonObject> Output = MakeShared<FJsonObject>();
		Output->SetArrayField(TEXT("scenes"), Results);
		FString Json;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(Output, Writer);
		const FString OutputPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Dump"), FString(Suite) + TEXT(".json"));
		if (!FFileHelper::SaveStringToFile(Json, *OutputPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			Test.AddError(FString::Printf(TEXT("cannot write %s"), *OutputPath));
			return false;
		}

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksParityLayoutTest, "Rocks.Parity.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRocksParityLayoutTest::RunTest(const FString&)
{
	return ParityTestsPrivate::RunSuite(*this, TEXT("Layout"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksParityRoutingTest, "Rocks.Parity.Routing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRocksParityRoutingTest::RunTest(const FString&)
{
	return ParityTestsPrivate::RunSuite(*this, TEXT("Routing"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRocksParityFocusTest, "Rocks.Parity.Focus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRocksParityFocusTest::RunTest(const FString&)
{
	return ParityTestsPrivate::RunSuite(*this, TEXT("Focus"));
}
