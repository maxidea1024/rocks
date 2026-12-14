#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class SWidget;
class SWindow;

// 정규화한 장면 하나(Scenes.json — Rocks.ToolTests가 Scenes/*.json5에서 만든다)를 Slate 창으로 만들고
// 단계를 실행해 결과(마디 기하·기록 줄·상태 줄)를 JSON으로 돌려준다(47.3절).
class FParityScene
{
public:
	// 실패하면 OutError에 이유를 적고 nullptr을 돌려준다.
	static TSharedPtr<FJsonObject> Run(const TSharedPtr<FJsonObject>& Scene, FString& OutError);

private:
	explicit FParityScene(const TSharedPtr<FJsonObject>& InScene);

	TSharedPtr<FJsonObject> Execute(FString& OutError);
	TSharedPtr<SWidget> BuildNode(const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildProbe(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildStack(bool bVertical, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	void Draw();
	bool RunStep(const TSharedPtr<FJsonObject>& Step, FString& OutError);
	TSharedPtr<FJsonObject> StateLine(const FString& StepId) const;
	TArray<TSharedPtr<FJsonValue>> LayoutLines() const;
	FString NodeId(const TSharedPtr<SWidget>& Widget) const;
	void SendMouse(const FString& Kind, const FVector2D& Position, const FKey& Button, int32 User);

	TSharedPtr<FJsonObject> Scene;
	TSharedPtr<SWindow> Window;
	TArray<TPair<FString, TSharedPtr<SWidget>>> Nodes;
	// 사용자별 누른 버튼과 직전 커서 자리(화면 좌표)다.
	TMap<int32, TSet<FKey>> PressedButtons;
	TMap<int32, FVector2D> LastScreenPositions;
	int32 Users = 1;
};
