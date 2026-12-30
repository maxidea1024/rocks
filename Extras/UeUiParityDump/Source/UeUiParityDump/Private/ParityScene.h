#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericApplication.h"

class SMenuAnchor;
class SWidget;
class SWindow;
struct FGeometry;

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
	TSharedPtr<SWidget> BuildBox(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildOverlay(const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildCanvas(const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildGrid(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildWrap(bool bVertical, const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildFit(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	TSharedPtr<SWidget> BuildScale(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	// 같은 창 메뉴다(SMenuAnchor UseCurrentWindow·BelowAnchor — 47.3.4절). 자식은 내용·메뉴 내용 둘이다.
	TSharedPtr<SWidget> BuildMenu(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	// 자식 하나를 받는 마디(Probe·Box)의 자식이다. 없으면 SNullWidget이다.
	TSharedPtr<SWidget> BuildSingleChild(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError);
	// Probe navigation 규칙을 정한다(47.3.5절). 대상이 뒤에 만들어질 수 있어 트리를 다 만든 뒤 부른다.
	bool ApplyNavigation(FString& OutError);
	// 누른 보조 키로 키 사건의 보조 키 상태를 만든다(47.3.5절 — 플랫폼 상태 대신).
	FModifierKeysState ModifierState() const;
	void Draw();
	// 배치 걸음 결과가 두 번 연달아 같을 때까지 그린다(상한 MaxDraws — 47.3절). 장면 루트 기하도 확인한다.
	bool DrawUntilStable(FString& OutError);
	bool CheckRoot(const TArray<TSharedPtr<FJsonValue>>& Lines, FString& OutError) const;
	// 창 client 크기를 장면 크기 × dpi로 맞추고 확인한다.
	bool CheckClientSize(FString& OutError) const;
	bool RunStep(const TSharedPtr<FJsonObject>& Step, FString& OutError);
	TSharedPtr<FJsonObject> StateLine(const FString& StepId) const;
	TArray<TSharedPtr<FJsonValue>> LayoutLines() const;
	void WalkLayout(const TSharedRef<SWidget>& Widget, const FGeometry& Geometry, TArray<TSharedPtr<FJsonValue>>& OutLines) const;
	FString NodeId(const TSharedPtr<SWidget>& Widget) const;
	void SendMouse(const FString& Kind, const FVector2D& Position, const FKey& Button, int32 User);

	TSharedPtr<FJsonObject> Scene;
	TSharedPtr<SWindow> Window;
	TArray<TPair<FString, TSharedPtr<SWidget>>> Nodes;
	// Menu 마디와 그 메뉴 내용 마디다. 메뉴 내용은 배치 걸음에서 뺀다(47.3.4절).
	TArray<TSharedPtr<SMenuAnchor>> Menus;
	TArray<TSharedPtr<SWidget>> MenuContents;
	// 사용자별 누른 버튼과 직전 커서 자리(화면 좌표)다.
	TMap<int32, TSet<FKey>> PressedButtons;
	TMap<int32, FVector2D> LastScreenPositions;
	// navigation 규칙이 있는 Probe와 그 규칙 JSON이다(ApplyNavigation이 쓴다).
	TArray<TPair<TSharedPtr<class SParityProbe>, TSharedPtr<FJsonObject>>> ProbeNavigations;
	// 누른 보조 키다(생성기가 장면 끝에 모두 떼였는지 본다).
	TSet<FKey> HeldModifiers;
	// preprocessor 단계가 붙인 입력 전처리기다. 정리 사건을 보내기 전에 뗀다(47.3절).
	TSharedPtr<class IInputProcessor> Preprocessor;
	int32 Users = 1;
	// 창 DPI 배율이다. 장면 좌표(논리 단위)에 곱해 물리 픽셀로 보낸다(47.3절).
	float Dpi = 1.0f;
	// 장면 앱 배율이다(UE SetApplicationScale).
	float AppScale = 1.0f;
	// 장면 크기(논리 단위)다.
	FVector2D WindowSize = FVector2D::ZeroVector;
	TSharedPtr<SWidget> RootWidget;
};
