#include "ParityScene.h"

#include "Algo/Find.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/FlowDirection.h"
#include "ParityPreprocessor.h"
#include "ParityRecorder.h"
#include "Rendering/DrawElements.h"
#include "SParityProbe.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"

namespace ParityScenePrivate
{
	// 장면 정리 때 커서를 보내는 창 밖 자리다(남은 hover를 나가게 한다).
	static const FVector2D OutsidePosition(-10000.0, -10000.0);

	// 창 클라이언트 크기 확인의 허용값(장면 단위)이다. OS 픽셀 반올림만 받는다.
	static constexpr double WindowSizeTolerance = 0.5;

	// 배치가 안정될 때까지 그리는 횟수 상한이다(47.3절).
	static constexpr int32 MaxDraws = 8;

	// 장면 루트 기하 확인의 허용값이다(float 오차만 받는다).
	static constexpr double RootTolerance = 0.001;

	static FString LinesText(const TArray<TSharedPtr<FJsonValue>>& Lines)
	{
		FString Text;
		for (const TSharedPtr<FJsonValue>& Value : Lines)
		{
			const TSharedPtr<FJsonObject> Line = Value->AsObject();
			Text += FString::Printf(TEXT("%s %.9g %.9g %.9g %.9g %.9g\n"), *Line->GetStringField(TEXT("node")),
				Line->GetNumberField(TEXT("x")), Line->GetNumberField(TEXT("y")), Line->GetNumberField(TEXT("w")),
				Line->GetNumberField(TEXT("h")), Line->GetNumberField(TEXT("scale")));
		}

		return Text;
	}

	struct FEventName
	{
		const TCHAR* Name;
		uint32 Bit;
	};

	static const FEventName EventNames[] = {
		{TEXT("PointerDown"), SParityProbe::PointerDown},
		{TEXT("PointerUp"), SParityProbe::PointerUp},
		{TEXT("PointerMove"), SParityProbe::PointerMove},
		{TEXT("KeyDown"), SParityProbe::KeyDown},
		{TEXT("KeyUp"), SParityProbe::KeyUp},
	};

	static bool ReadEventBits(const TSharedPtr<FJsonObject>& Props, const TCHAR* Field, uint32& OutBits, FString& OutError)
	{
		OutBits = 0;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Props->TryGetArrayField(Field, Values))
		{
			OutError = FString::Printf(TEXT("probe props miss '%s'"), Field);
			return false;
		}

		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const FString Name = Value->AsString();
			bool bFound = false;
			for (const FEventName& Event : EventNames)
			{
				if (Name == Event.Name)
				{
					OutBits |= Event.Bit;
					bFound = true;
				}
			}

			if (!bFound)
			{
				OutError = FString::Printf(TEXT("unknown event name '%s'"), *Name);
				return false;
			}
		}

		return true;
	}

	static bool ReadVector(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FVector2D& OutValue)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object->TryGetArrayField(Field, Values) || Values->Num() != 2)
		{
			return false;
		}

		OutValue = FVector2D((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber());
		return true;
	}

	// 47.3.1절 속성 읽기다. 정규화한 장면은 모든 키를 채우므로 빠진 키·모르는 값은 실패다.
	static bool ReadMargin(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FMargin& OutValue, FString& OutError)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Object->TryGetArrayField(Field, Values) || Values->Num() != 4)
		{
			OutError = FString::Printf(TEXT("'%s' must be [left, top, right, bottom]"), Field);
			return false;
		}

		OutValue = FMargin(float((*Values)[0]->AsNumber()), float((*Values)[1]->AsNumber()), float((*Values)[2]->AsNumber()),
			float((*Values)[3]->AsNumber()));
		return true;
	}

	static bool ReadHAlign(const TSharedPtr<FJsonObject>& Object, EHorizontalAlignment& OutValue, FString& OutError)
	{
		const FString Name = Object->GetStringField(TEXT("hAlign"));
		static const TPair<const TCHAR*, EHorizontalAlignment> Names[] = {
			{TEXT("Fill"), HAlign_Fill}, {TEXT("Start"), HAlign_Left}, {TEXT("Center"), HAlign_Center}, {TEXT("End"), HAlign_Right}};
		for (const TPair<const TCHAR*, EHorizontalAlignment>& Entry : Names)
		{
			if (Name == Entry.Key)
			{
				OutValue = Entry.Value;
				return true;
			}
		}

		OutError = FString::Printf(TEXT("unknown hAlign '%s'"), *Name);
		return false;
	}

	static bool ReadVAlign(const TSharedPtr<FJsonObject>& Object, EVerticalAlignment& OutValue, FString& OutError)
	{
		const FString Name = Object->GetStringField(TEXT("vAlign"));
		static const TPair<const TCHAR*, EVerticalAlignment> Names[] = {
			{TEXT("Fill"), VAlign_Fill}, {TEXT("Start"), VAlign_Top}, {TEXT("Center"), VAlign_Center}, {TEXT("End"), VAlign_Bottom}};
		for (const TPair<const TCHAR*, EVerticalAlignment>& Entry : Names)
		{
			if (Name == Entry.Key)
			{
				OutValue = Entry.Value;
				return true;
			}
		}

		OutError = FString::Printf(TEXT("unknown vAlign '%s'"), *Name);
		return false;
	}

	static bool ReadInteger(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32& OutValue, FString& OutError)
	{
		const TSharedPtr<FJsonValue> Value = Object->TryGetField(Field);
		double Number = 0;
		if (!Value.IsValid() || !Value->TryGetNumber(Number) || Number != double(int32(Number)))
		{
			OutError = FString::Printf(TEXT("'%s' must be an integer"), Field);
			return false;
		}

		OutValue = int32(Number);
		return true;
	}

	// [[칸 번호, 비중], …]이다(47.3.1절).
	static bool ReadFillList(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TArray<TPair<int32, float>>& OutValue, FString& OutError)
	{
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!Object->TryGetArrayField(Field, Entries))
		{
			OutError = FString::Printf(TEXT("'%s' must be an array of [index, weight]"), Field);
			return false;
		}

		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			if (!Entry->TryGetArray(Pair) || Pair->Num() != 2)
			{
				OutError = FString::Printf(TEXT("'%s' entries must be [index, weight]"), Field);
				return false;
			}

			OutValue.Emplace(int32((*Pair)[0]->AsNumber()), float((*Pair)[1]->AsNumber()));
		}

		return true;
	}

	static bool ReadStretch(const TSharedPtr<FJsonObject>& Object, EStretch::Type& OutValue, FString& OutError)
	{
		const FString Name = Object->GetStringField(TEXT("stretch"));
		static const TPair<const TCHAR*, EStretch::Type> Names[] = {{TEXT("None"), EStretch::None}, {TEXT("Fill"), EStretch::Fill},
			{TEXT("ScaleToFit"), EStretch::ScaleToFit}, {TEXT("ScaleToFitX"), EStretch::ScaleToFitX}, {TEXT("ScaleToFitY"), EStretch::ScaleToFitY},
			{TEXT("ScaleToFill"), EStretch::ScaleToFill}, {TEXT("UserSpecified"), EStretch::UserSpecified},
			{TEXT("UserSpecifiedWithClipping"), EStretch::UserSpecifiedWithClipping}};
		for (const TPair<const TCHAR*, EStretch::Type>& Entry : Names)
		{
			if (Name == Entry.Key)
			{
				OutValue = Entry.Value;
				return true;
			}
		}

		OutError = FString::Printf(TEXT("unknown stretch '%s'"), *Name);
		return false;
	}

	static bool ReadStretchDirection(const TSharedPtr<FJsonObject>& Object, EStretchDirection::Type& OutValue, FString& OutError)
	{
		const FString Name = Object->GetStringField(TEXT("direction"));
		static const TPair<const TCHAR*, EStretchDirection::Type> Names[] = {
			{TEXT("Both"), EStretchDirection::Both}, {TEXT("DownOnly"), EStretchDirection::DownOnly}, {TEXT("UpOnly"), EStretchDirection::UpOnly}};
		for (const TPair<const TCHAR*, EStretchDirection::Type>& Entry : Names)
		{
			if (Name == Entry.Key)
			{
				OutValue = Entry.Value;
				return true;
			}
		}

		OutError = FString::Printf(TEXT("unknown stretch direction '%s'"), *Name);
		return false;
	}

	// null은 지정 없음이다.
	static bool ReadOptionalSize(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FOptionalSize& OutValue, FString& OutError)
	{
		const TSharedPtr<FJsonValue> Value = Object->TryGetField(Field);
		if (!Value.IsValid())
		{
			OutError = FString::Printf(TEXT("missing '%s'"), Field);
			return false;
		}

		OutValue = Value->IsNull() ? FOptionalSize() : FOptionalSize(float(Value->AsNumber()));
		return true;
	}

	static bool ReadVisibility(const TSharedPtr<FJsonObject>& Node, EVisibility& OutValue, FString& OutError)
	{
		const FString Name = Node->GetStringField(TEXT("visibility"));
		static const TPair<const TCHAR*, EVisibility> Names[] = {{TEXT("Visible"), EVisibility::Visible},
			{TEXT("Collapsed"), EVisibility::Collapsed}, {TEXT("Hidden"), EVisibility::Hidden},
			{TEXT("HitTestInvisible"), EVisibility::HitTestInvisible}, {TEXT("SelfHitTestInvisible"), EVisibility::SelfHitTestInvisible}};
		for (const TPair<const TCHAR*, EVisibility>& Entry : Names)
		{
			if (Name == Entry.Key)
			{
				OutValue = Entry.Value;
				return true;
			}
		}

		OutError = FString::Printf(TEXT("unknown visibility '%s'"), *Name);
		return false;
	}

	static const TCHAR* FocusCauseName(EFocusCause Cause)
	{
		switch (Cause)
		{
		case EFocusCause::Mouse:
			return TEXT("Mouse");
		case EFocusCause::Navigation:
			return TEXT("Navigation");
		case EFocusCause::SetDirectly:
			return TEXT("SetDirectly");
		case EFocusCause::Cleared:
			return TEXT("Cleared");
		case EFocusCause::OtherWidgetLostFocus:
			return TEXT("OtherWidgetLostFocus");
		case EFocusCause::WindowActivate:
			return TEXT("WindowActivate");
		}

		return TEXT("Unknown");
	}
}

TSharedPtr<FJsonObject> FParityScene::Run(const TSharedPtr<FJsonObject>& Scene, FString& OutError)
{
	FParityScene Runner(Scene);
	return Runner.Execute(OutError);
}

FParityScene::FParityScene(const TSharedPtr<FJsonObject>& InScene)
	: Scene(InScene)
{
}

TSharedPtr<SWidget> FParityScene::BuildNode(const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	const FString Id = Node->GetStringField(TEXT("id"));
	const FString Type = Node->GetStringField(TEXT("type"));
	TSharedPtr<SWidget> Widget;
	if (Type == TEXT("Probe"))
	{
		Widget = BuildProbe(Id, Node, OutError);
	}
	else if (Type == TEXT("VStack") || Type == TEXT("HStack"))
	{
		Widget = BuildStack(Type == TEXT("VStack"), Node, OutError);
	}
	else if (Type == TEXT("Box"))
	{
		Widget = BuildBox(Id, Node, OutError);
	}
	else if (Type == TEXT("Overlay"))
	{
		Widget = BuildOverlay(Node, OutError);
	}
	else if (Type == TEXT("Canvas"))
	{
		Widget = BuildCanvas(Node, OutError);
	}
	else if (Type == TEXT("Grid"))
	{
		Widget = BuildGrid(Id, Node, OutError);
	}
	else if (Type == TEXT("Wrap") || Type == TEXT("VWrap"))
	{
		Widget = BuildWrap(Type == TEXT("VWrap"), Id, Node, OutError);
	}
	else if (Type == TEXT("Fit"))
	{
		Widget = BuildFit(Id, Node, OutError);
	}
	else if (Type == TEXT("Scale"))
	{
		Widget = BuildScale(Id, Node, OutError);
	}
	else if (Type == TEXT("Menu"))
	{
		Widget = BuildMenu(Id, Node, OutError);
	}
	else
	{
		OutError = FString::Printf(TEXT("node '%s' has unsupported type '%s'"), *Id, *Type);
	}

	if (!Widget.IsValid())
	{
		return nullptr;
	}

	EVisibility Visibility;
	if (!ParityScenePrivate::ReadVisibility(Node, Visibility, OutError))
	{
		OutError = FString::Printf(TEXT("node '%s': %s"), *Id, *OutError);
		return nullptr;
	}

	Widget->SetVisibility(Visibility);
	// 활성은 모든 마디에 있다(47.3.3절).
	Widget->SetEnabled(Node->GetBoolField(TEXT("enabled")));
	Nodes.Emplace(Id, Widget);
	RootWidget = Widget;
	return Widget;
}

TSharedPtr<SWidget> FParityScene::BuildSingleChild(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>& Children = Node->GetArrayField(TEXT("children"));
	if (Children.Num() > 1)
	{
		OutError = FString::Printf(TEXT("node '%s' has more than one child"), *Id);
		return nullptr;
	}

	return Children.Num() == 1 ? BuildNode(Children[0]->AsObject(), OutError) : SNullWidget::NullWidget.ToSharedPtr();
}

TSharedPtr<SWidget> FParityScene::BuildBox(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	const TSharedPtr<FJsonObject> Props = Node->GetObjectField(TEXT("props"));
	FOptionalSize Width;
	FOptionalSize Height;
	FOptionalSize MinWidth;
	FOptionalSize MinHeight;
	FOptionalSize MaxWidth;
	FOptionalSize MaxHeight;
	FOptionalSize MinAspect;
	FOptionalSize MaxAspect;
	FMargin Padding;
	EHorizontalAlignment HAlign;
	EVerticalAlignment VAlign;
	if (!ReadOptionalSize(Props, TEXT("width"), Width, OutError) || !ReadOptionalSize(Props, TEXT("height"), Height, OutError)
		|| !ReadOptionalSize(Props, TEXT("minWidth"), MinWidth, OutError) || !ReadOptionalSize(Props, TEXT("minHeight"), MinHeight, OutError)
		|| !ReadOptionalSize(Props, TEXT("maxWidth"), MaxWidth, OutError) || !ReadOptionalSize(Props, TEXT("maxHeight"), MaxHeight, OutError)
		|| !ReadOptionalSize(Props, TEXT("minAspect"), MinAspect, OutError) || !ReadOptionalSize(Props, TEXT("maxAspect"), MaxAspect, OutError)
		|| !ReadMargin(Props, TEXT("padding"), Padding, OutError) || !ReadHAlign(Props, HAlign, OutError) || !ReadVAlign(Props, VAlign, OutError))
	{
		OutError = FString::Printf(TEXT("box '%s': %s"), *Id, *OutError);
		return nullptr;
	}

	const TSharedPtr<SWidget> Child = BuildSingleChild(Id, Node, OutError);
	if (!Child.IsValid())
	{
		return nullptr;
	}

	return SNew(SBox)
		.WidthOverride(Width)
		.HeightOverride(Height)
		.MinDesiredWidth(MinWidth)
		.MinDesiredHeight(MinHeight)
		.MaxDesiredWidth(MaxWidth)
		.MaxDesiredHeight(MaxHeight)
		.MinAspectRatio(MinAspect)
		.MaxAspectRatio(MaxAspect)
		.Padding(Padding)
		.HAlign(HAlign)
		.VAlign(VAlign)
		[
			Child.ToSharedRef()
		];
}

TSharedPtr<SWidget> FParityScene::BuildOverlay(const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	const TSharedRef<SOverlay> Overlay = SNew(SOverlay);
	for (const TSharedPtr<FJsonValue>& Value : Node->GetArrayField(TEXT("children")))
	{
		const TSharedPtr<FJsonObject> ChildNode = Value->AsObject();
		const TSharedPtr<SWidget> Child = BuildNode(ChildNode, OutError);
		if (!Child.IsValid())
		{
			return nullptr;
		}

		const TSharedPtr<FJsonObject> Slot = ChildNode->GetObjectField(TEXT("slot"));
		const TSharedPtr<FJsonValue> ZOrder = Slot->TryGetField(TEXT("zOrder"));
		FMargin Padding;
		EHorizontalAlignment HAlign;
		EVerticalAlignment VAlign;
		if (!ZOrder.IsValid() || !ReadMargin(Slot, TEXT("padding"), Padding, OutError) || !ReadHAlign(Slot, HAlign, OutError)
			|| !ReadVAlign(Slot, VAlign, OutError))
		{
			OutError = FString::Printf(TEXT("overlay slot: %s"), ZOrder.IsValid() ? *OutError : TEXT("missing 'zOrder'"));
			return nullptr;
		}

		// zOrder null은 지정 없음(넣은 순서)이다.
		Overlay->AddSlot(ZOrder->IsNull() ? INDEX_NONE : int32(ZOrder->AsNumber())).Padding(Padding).HAlign(HAlign).VAlign(VAlign)
		[
			Child.ToSharedRef()
		];
	}

	return Overlay;
}

TSharedPtr<SWidget> FParityScene::BuildCanvas(const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	const TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
	for (const TSharedPtr<FJsonValue>& Value : Node->GetArrayField(TEXT("children")))
	{
		const TSharedPtr<FJsonObject> ChildNode = Value->AsObject();
		const TSharedPtr<SWidget> Child = BuildNode(ChildNode, OutError);
		if (!Child.IsValid())
		{
			return nullptr;
		}

		const TSharedPtr<FJsonObject> Slot = ChildNode->GetObjectField(TEXT("slot"));
		FMargin Anchors;
		FMargin Offset;
		FVector2D Alignment;
		bool bAutoSize = false;
		double ZOrder = 0;
		if (!ReadMargin(Slot, TEXT("anchors"), Anchors, OutError) || !ReadMargin(Slot, TEXT("offset"), Offset, OutError))
		{
			OutError = FString::Printf(TEXT("canvas slot: %s"), *OutError);
			return nullptr;
		}

		if (!ReadVector(Slot, TEXT("alignment"), Alignment) || !Slot->TryGetBoolField(TEXT("autoSize"), bAutoSize)
			|| !Slot->TryGetNumberField(TEXT("zOrder"), ZOrder))
		{
			OutError = TEXT("canvas slot needs alignment, autoSize and zOrder");
			return nullptr;
		}

		// FMargin 왼쪽·위·오른쪽·아래가 anchor 최소 x·y, 최대 x·y다(47.3.1절).
		Canvas->AddSlot()
			.Anchors(FAnchors(Anchors.Left, Anchors.Top, Anchors.Right, Anchors.Bottom))
			.Offset(Offset)
			.Alignment(Alignment)
			.AutoSize(bAutoSize)
			.ZOrder(float(ZOrder))
		[
			Child.ToSharedRef()
		];
	}

	return Canvas;
}

TSharedPtr<SWidget> FParityScene::BuildGrid(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	const TSharedRef<SGridPanel> Grid = SNew(SGridPanel);
	const TSharedPtr<FJsonObject> Props = Node->GetObjectField(TEXT("props"));
	TArray<TPair<int32, float>> ColumnFill;
	TArray<TPair<int32, float>> RowFill;
	if (!ReadFillList(Props, TEXT("columnFill"), ColumnFill, OutError) || !ReadFillList(Props, TEXT("rowFill"), RowFill, OutError))
	{
		OutError = FString::Printf(TEXT("grid '%s': %s"), *Id, *OutError);
		return nullptr;
	}

	for (const TPair<int32, float>& Entry : ColumnFill)
	{
		Grid->SetColumnFill(Entry.Key, Entry.Value);
	}

	for (const TPair<int32, float>& Entry : RowFill)
	{
		Grid->SetRowFill(Entry.Key, Entry.Value);
	}

	for (const TSharedPtr<FJsonValue>& Value : Node->GetArrayField(TEXT("children")))
	{
		const TSharedPtr<FJsonObject> ChildNode = Value->AsObject();
		const TSharedPtr<SWidget> Child = BuildNode(ChildNode, OutError);
		if (!Child.IsValid())
		{
			return nullptr;
		}

		const TSharedPtr<FJsonObject> Slot = ChildNode->GetObjectField(TEXT("slot"));
		int32 Column = 0;
		int32 Row = 0;
		int32 ColumnSpan = 1;
		int32 RowSpan = 1;
		int32 Layer = 0;
		FVector2D Nudge;
		FMargin Padding;
		EHorizontalAlignment HAlign;
		EVerticalAlignment VAlign;
		if (!ReadInteger(Slot, TEXT("column"), Column, OutError) || !ReadInteger(Slot, TEXT("row"), Row, OutError)
			|| !ReadInteger(Slot, TEXT("columnSpan"), ColumnSpan, OutError) || !ReadInteger(Slot, TEXT("rowSpan"), RowSpan, OutError)
			|| !ReadInteger(Slot, TEXT("layer"), Layer, OutError) || !ReadMargin(Slot, TEXT("padding"), Padding, OutError)
			|| !ReadHAlign(Slot, HAlign, OutError) || !ReadVAlign(Slot, VAlign, OutError))
		{
			OutError = FString::Printf(TEXT("grid slot: %s"), *OutError);
			return nullptr;
		}

		if (!ReadVector(Slot, TEXT("nudge"), Nudge))
		{
			OutError = TEXT("grid slot needs nudge");
			return nullptr;
		}

		Grid->AddSlot(Column, Row, SGridPanel::Layer(Layer))
			.ColumnSpan(ColumnSpan)
			.RowSpan(RowSpan)
			.Nudge(Nudge)
			.Padding(Padding)
			.HAlign(HAlign)
			.VAlign(VAlign)
		[
			Child.ToSharedRef()
		];
	}

	return Grid;
}

TSharedPtr<SWidget> FParityScene::BuildWrap(bool bVertical, const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	const TSharedPtr<FJsonObject> Props = Node->GetObjectField(TEXT("props"));
	double PreferredSize = 0;
	FVector2D InnerPadding;
	bool bUseAllottedSize = false;
	EHorizontalAlignment LineAlign;
	if (!Props->TryGetNumberField(TEXT("preferredSize"), PreferredSize) || !ReadVector(Props, TEXT("innerPadding"), InnerPadding)
		|| !Props->TryGetBoolField(TEXT("useAllottedSize"), bUseAllottedSize) || !ReadHAlign(Props, LineAlign, OutError))
	{
		OutError = FString::Printf(TEXT("wrap '%s' needs preferredSize, innerPadding, useAllottedSize and hAlign %s"), *Id, *OutError);
		return nullptr;
	}

	const TSharedRef<SWrapBox> Wrap = SNew(SWrapBox)
		.Orientation(bVertical ? Orient_Vertical : Orient_Horizontal)
		.PreferredSize(float(PreferredSize))
		.InnerSlotPadding(InnerPadding)
		.UseAllottedSize(bUseAllottedSize)
		.HAlign(LineAlign);
	for (const TSharedPtr<FJsonValue>& Value : Node->GetArrayField(TEXT("children")))
	{
		const TSharedPtr<FJsonObject> ChildNode = Value->AsObject();
		const TSharedPtr<SWidget> Child = BuildNode(ChildNode, OutError);
		if (!Child.IsValid())
		{
			return nullptr;
		}

		const TSharedPtr<FJsonObject> Slot = ChildNode->GetObjectField(TEXT("slot"));
		bool bForceNewLine = false;
		bool bFillEmptySpace = false;
		FOptionalSize FillLineWhenSizeLessThan;
		FMargin Padding;
		EHorizontalAlignment HAlign;
		EVerticalAlignment VAlign;
		if (!Slot->TryGetBoolField(TEXT("forceNewLine"), bForceNewLine) || !Slot->TryGetBoolField(TEXT("fillEmptySpace"), bFillEmptySpace)
			|| !ReadOptionalSize(Slot, TEXT("fillLineWhenSizeLessThan"), FillLineWhenSizeLessThan, OutError)
			|| !ReadMargin(Slot, TEXT("padding"), Padding, OutError) || !ReadHAlign(Slot, HAlign, OutError) || !ReadVAlign(Slot, VAlign, OutError))
		{
			OutError = FString::Printf(TEXT("wrap slot: %s"), *OutError);
			return nullptr;
		}

		TOptional<float> FillLine;
		if (FillLineWhenSizeLessThan.IsSet())
		{
			FillLine = FillLineWhenSizeLessThan.Get();
		}

		Wrap->AddSlot()
			.ForceNewLine(bForceNewLine)
			.FillEmptySpace(bFillEmptySpace)
			.FillLineWhenSizeLessThan(FillLine)
			.Padding(Padding)
			.HAlign(HAlign)
			.VAlign(VAlign)
		[
			Child.ToSharedRef()
		];
	}

	return Wrap;
}

TSharedPtr<SWidget> FParityScene::BuildFit(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	const TSharedPtr<FJsonObject> Props = Node->GetObjectField(TEXT("props"));
	EStretch::Type Stretch;
	EStretchDirection::Type Direction;
	double UserScale = 1;
	bool bIgnoreInheritedScale = false;
	EHorizontalAlignment HAlign;
	EVerticalAlignment VAlign;
	if (!ReadStretch(Props, Stretch, OutError) || !ReadStretchDirection(Props, Direction, OutError) || !ReadHAlign(Props, HAlign, OutError)
		|| !ReadVAlign(Props, VAlign, OutError))
	{
		OutError = FString::Printf(TEXT("fit '%s': %s"), *Id, *OutError);
		return nullptr;
	}

	if (!Props->TryGetNumberField(TEXT("userScale"), UserScale) || !Props->TryGetBoolField(TEXT("ignoreInheritedScale"), bIgnoreInheritedScale))
	{
		OutError = FString::Printf(TEXT("fit '%s' needs userScale and ignoreInheritedScale"), *Id);
		return nullptr;
	}

	const TSharedPtr<SWidget> Child = BuildSingleChild(Id, Node, OutError);
	if (!Child.IsValid())
	{
		return nullptr;
	}

	return SNew(SScaleBox)
		.Stretch(Stretch)
		.StretchDirection(Direction)
		.UserSpecifiedScale(float(UserScale))
		.IgnoreInheritedScale(bIgnoreInheritedScale)
		.HAlign(HAlign)
		.VAlign(VAlign)
		[
			Child.ToSharedRef()
		];
}

TSharedPtr<SWidget> FParityScene::BuildScale(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	const TSharedPtr<FJsonObject> Props = Node->GetObjectField(TEXT("props"));
	double Scale = 1;
	if (!Props->TryGetNumberField(TEXT("scale"), Scale))
	{
		OutError = FString::Printf(TEXT("scale '%s' needs scale"), *Id);
		return nullptr;
	}

	const TSharedPtr<SWidget> Child = BuildSingleChild(Id, Node, OutError);
	if (!Child.IsValid())
	{
		return nullptr;
	}

	return SNew(SDPIScaler)
		.DPIScale(float(Scale))
		[
			Child.ToSharedRef()
		];
}

TSharedPtr<SWidget> FParityScene::BuildMenu(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	// 내용과 메뉴 내용 둘이다(생성기가 확인한다). 바탕·여백 없는 Rocks MenuAnchor와 맞추려고 여백은 기본 0이다.
	const TArray<TSharedPtr<FJsonValue>>& Children = Node->GetArrayField(TEXT("children"));
	if (Children.Num() != 2)
	{
		OutError = FString::Printf(TEXT("menu '%s' needs exactly two children"), *Id);
		return nullptr;
	}

	const TSharedPtr<SWidget> Content = BuildNode(Children[0]->AsObject(), OutError);
	const TSharedPtr<SWidget> MenuContent = Content.IsValid() ? BuildNode(Children[1]->AsObject(), OutError) : nullptr;
	if (!MenuContent.IsValid())
	{
		return nullptr;
	}

	const TSharedRef<SMenuAnchor> Anchor = SNew(SMenuAnchor)
		.Method(EPopupMethod::UseCurrentWindow)
		.Placement(MenuPlacement_BelowAnchor)
		.MenuContent(MenuContent)
		[
			Content.ToSharedRef()
		];
	Menus.Add(Anchor);
	MenuContents.Add(MenuContent);
	return Anchor;
}

TSharedPtr<SWidget> FParityScene::BuildProbe(const FString& Id, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	const TSharedPtr<FJsonObject> Props = Node->GetObjectField(TEXT("props"));
	FVector2D Size;
	if (!ReadVector(Props, TEXT("size"), Size))
	{
		OutError = FString::Printf(TEXT("probe '%s' has no size"), *Id);
		return nullptr;
	}

	uint32 Handles = 0;
	uint32 PreviewHandles = 0;
	uint32 Captures = 0;
	uint32 Releases = 0;
	if (!ReadEventBits(Props, TEXT("handles"), Handles, OutError) || !ReadEventBits(Props, TEXT("previewHandles"), PreviewHandles, OutError)
		|| !ReadEventBits(Props, TEXT("captures"), Captures, OutError) || !ReadEventBits(Props, TEXT("releases"), Releases, OutError))
	{
		return nullptr;
	}

	bool bFocusable = false;
	bool bKeyNavigation = true;
	const TSharedPtr<FJsonObject>* Navigation = nullptr;
	if (!Props->TryGetBoolField(TEXT("focusable"), bFocusable) || !Props->TryGetBoolField(TEXT("keyNavigation"), bKeyNavigation)
		|| !Props->TryGetObjectField(TEXT("navigation"), Navigation))
	{
		OutError = FString::Printf(TEXT("probe '%s' needs focusable, keyNavigation and navigation"), *Id);
		return nullptr;
	}

	const TSharedPtr<SWidget> Child = BuildSingleChild(Id, Node, OutError);
	if (!Child.IsValid())
	{
		return nullptr;
	}

	const TSharedRef<SParityProbe> Probe = SNew(SParityProbe)
		.Id(Id)
		.Size(Size)
		.Focusable(bFocusable)
		.Handles(Handles)
		.PreviewHandles(PreviewHandles)
		.Captures(Captures)
		.Releases(Releases)
		.KeyNavigation(bKeyNavigation)
		[
			Child.ToSharedRef()
		];
	if ((*Navigation)->Values.Num() != 0)
	{
		ProbeNavigations.Emplace(Probe, *Navigation);
	}

	return Probe;
}

bool FParityScene::ApplyNavigation(FString& OutError)
{
	// 생성기 NavigationDirections·NavigationRules와 같은 이름이다(47.3.5절).
	static const TPair<const TCHAR*, EUINavigation> Directions[] = {
		{TEXT("Left"), EUINavigation::Left},
		{TEXT("Right"), EUINavigation::Right},
		{TEXT("Up"), EUINavigation::Up},
		{TEXT("Down"), EUINavigation::Down},
		{TEXT("Next"), EUINavigation::Next},
		{TEXT("Previous"), EUINavigation::Previous},
	};
	static const TPair<const TCHAR*, EUINavigationRule> Rules[] = {
		{TEXT("Escape"), EUINavigationRule::Escape},
		{TEXT("Stop"), EUINavigationRule::Stop},
		{TEXT("Wrap"), EUINavigationRule::Wrap},
		{TEXT("Explicit"), EUINavigationRule::Explicit},
		{TEXT("Custom"), EUINavigationRule::Custom},
		{TEXT("CustomBoundary"), EUINavigationRule::CustomBoundary},
	};
	for (const TPair<TSharedPtr<SParityProbe>, TSharedPtr<FJsonObject>>& Entry : ProbeNavigations)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Value : Entry.Value->Values)
		{
			const TPair<const TCHAR*, EUINavigation>* Direction =
				Algo::FindByPredicate(Directions, [&Value](const TPair<const TCHAR*, EUINavigation>& Item) { return Value.Key == Item.Key; });
			const TSharedPtr<FJsonObject>* Rule = nullptr;
			FString RuleName;
			FString Target;
			if (Direction == nullptr || !Value.Value->TryGetObject(Rule) || !(*Rule)->TryGetStringField(TEXT("rule"), RuleName)
				|| !(*Rule)->TryGetStringField(TEXT("target"), Target))
			{
				OutError = FString::Printf(TEXT("probe '%s' has a bad navigation entry '%s'"), *Entry.Key->GetId(), *Value.Key);
				return false;
			}

			const TPair<const TCHAR*, EUINavigationRule>* Found =
				Algo::FindByPredicate(Rules, [&RuleName](const TPair<const TCHAR*, EUINavigationRule>& Item) { return RuleName == Item.Key; });
			if (Found == nullptr)
			{
				OutError = FString::Printf(TEXT("probe '%s' has unknown navigation rule '%s'"), *Entry.Key->GetId(), *RuleName);
				return false;
			}

			TSharedPtr<SWidget> TargetWidget;
			if (!Target.IsEmpty())
			{
				const TPair<FString, TSharedPtr<SWidget>>* Node =
					Nodes.FindByPredicate([&Target](const TPair<FString, TSharedPtr<SWidget>>& Item) { return Item.Key == Target; });
				if (Node == nullptr)
				{
					OutError = FString::Printf(TEXT("probe '%s' navigation names unknown node '%s'"), *Entry.Key->GetId(), *Target);
					return false;
				}

				TargetWidget = Node->Value;
			}

			Entry.Key->SetNavigation(Direction->Value, Found->Value, TargetWidget);
		}
	}

	return true;
}

FModifierKeysState FParityScene::ModifierState() const
{
	return FModifierKeysState(HeldModifiers.Contains(EKeys::LeftShift), HeldModifiers.Contains(EKeys::RightShift),
		HeldModifiers.Contains(EKeys::LeftControl), HeldModifiers.Contains(EKeys::RightControl), HeldModifiers.Contains(EKeys::LeftAlt),
		HeldModifiers.Contains(EKeys::RightAlt), false, false, false);
}

TSharedPtr<SWidget> FParityScene::BuildStack(bool bVertical, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
	using namespace ParityScenePrivate;
	TSharedPtr<SVerticalBox> Vertical;
	TSharedPtr<SHorizontalBox> Horizontal;
	TSharedPtr<SWidget> Panel;
	if (bVertical)
	{
		Panel = SAssignNew(Vertical, SVerticalBox);
	}
	else
	{
		Panel = SAssignNew(Horizontal, SHorizontalBox);
	}

	for (const TSharedPtr<FJsonValue>& Value : Node->GetArrayField(TEXT("children")))
	{
		const TSharedPtr<FJsonObject> ChildNode = Value->AsObject();
		const TSharedPtr<SWidget> Child = BuildNode(ChildNode, OutError);
		if (!Child.IsValid())
		{
			return nullptr;
		}

		const TSharedPtr<FJsonObject> Slot = ChildNode->GetObjectField(TEXT("slot"));
		const FString Rule = Slot->GetStringField(TEXT("rule"));
		const float Weight = float(Slot->GetNumberField(TEXT("weight")));
		const float Shrink = float(Slot->GetNumberField(TEXT("shrink")));
		const float Min = float(Slot->GetNumberField(TEXT("min")));
		const float Max = float(Slot->GetNumberField(TEXT("max")));
		FMargin Padding;
		EHorizontalAlignment HAlign;
		EVerticalAlignment VAlign;
		if (!ReadMargin(Slot, TEXT("padding"), Padding, OutError) || !ReadHAlign(Slot, HAlign, OutError) || !ReadVAlign(Slot, VAlign, OutError))
		{
			OutError = FString::Printf(TEXT("stack slot: %s"), *OutError);
			return nullptr;
		}

		if (Rule != TEXT("Auto") && Rule != TEXT("Fill") && Rule != TEXT("FillContent"))
		{
			OutError = FString::Printf(TEXT("unknown stack rule '%s'"), *Rule);
			return nullptr;
		}

		if (bVertical)
		{
			SVerticalBox::FScopedWidgetSlotArguments Args = Vertical->AddSlot();
			if (Rule == TEXT("Auto"))
			{
				Args.AutoHeight();
			}
			else if (Rule == TEXT("Fill"))
			{
				Args.FillHeight(Weight);
			}
			else
			{
				Args.FillContentHeight(Weight, Shrink);
			}

			Args.MinHeight(Min).MaxHeight(Max).Padding(Padding).HAlign(HAlign).VAlign(VAlign)[Child.ToSharedRef()];
		}
		else
		{
			SHorizontalBox::FScopedWidgetSlotArguments Args = Horizontal->AddSlot();
			if (Rule == TEXT("Auto"))
			{
				Args.AutoWidth();
			}
			else if (Rule == TEXT("Fill"))
			{
				Args.FillWidth(Weight);
			}
			else
			{
				Args.FillContentWidth(Weight, Shrink);
			}

			Args.MinWidth(Min).MaxWidth(Max).Padding(Padding).HAlign(HAlign).VAlign(VAlign)[Child.ToSharedRef()];
		}
	}

	const TSharedPtr<FJsonObject> Props = Node->GetObjectField(TEXT("props"));
	const FString Flow = Props->GetStringField(TEXT("flow"));
	if (Flow == TEXT("RightToLeft"))
	{
		Panel->SetFlowDirectionPreference(EFlowDirectionPreference::RightToLeft);
	}
	else if (Flow == TEXT("LeftToRight"))
	{
		Panel->SetFlowDirectionPreference(EFlowDirectionPreference::LeftToRight);
	}
	else if (Flow != TEXT("Inherit"))
	{
		OutError = FString::Printf(TEXT("unknown flow '%s'"), *Flow);
		return nullptr;
	}

	return Panel;
}

void FParityScene::Draw()
{
	// PrepassWindowAndChildren·PrivateDrawWindows와 같은 순서다(47.3절).
	FSlateApplication& App = FSlateApplication::Get();
	Window->ProcessWindowInvalidation();
	Window->SlatePrepass(App.GetApplicationScale() * Window->GetNativeWindow()->GetDPIScaleFactor());
	FSlateWindowElementList Elements(Window);
	Window->PaintWindow(App.GetCurrentTime(), App.GetDeltaTime(), Elements, FWidgetStyle(), true);
}

bool FParityScene::DrawUntilStable(FString& OutError)
{
	using namespace ParityScenePrivate;
	FString Previous;
	for (int32 Count = 0; Count < MaxDraws; ++Count)
	{
		Draw();
		const TArray<TSharedPtr<FJsonValue>> Lines = LayoutLines();
		if (!CheckRoot(Lines, OutError))
		{
			return false;
		}

		FString Current = LinesText(Lines);
		if (Count > 0 && Current == Previous)
		{
			return true;
		}

		Previous = MoveTemp(Current);
	}

	OutError = FString::Printf(TEXT("layout did not settle after %d draws"), MaxDraws);
	return false;
}

bool FParityScene::CheckRoot(const TArray<TSharedPtr<FJsonValue>>& Lines, FString& OutError) const
{
	using namespace ParityScenePrivate;
	// 접힌 루트는 줄이 없어 볼 것이 없다.
	if (RootWidget->GetVisibility() == EVisibility::Collapsed)
	{
		return true;
	}

	const FString RootId = NodeId(RootWidget);
	for (const TSharedPtr<FJsonValue>& Value : Lines)
	{
		const TSharedPtr<FJsonObject> Line = Value->AsObject();
		if (Line->GetStringField(TEXT("node")) != RootId)
		{
			continue;
		}

		// 루트는 창 영역 전체다: 위치 0, 크기 = 창 크기 ÷ 앱 배율, 배율 = dpi × 앱 배율(47.3절).
		const double Scale = double(Dpi) * AppScale;
		const bool bMatch = FMath::IsNearlyEqual(Line->GetNumberField(TEXT("x")), 0.0, RootTolerance) &&
			FMath::IsNearlyEqual(Line->GetNumberField(TEXT("y")), 0.0, RootTolerance) &&
			FMath::IsNearlyEqual(Line->GetNumberField(TEXT("w")), WindowSize.X / AppScale, RootTolerance) &&
			FMath::IsNearlyEqual(Line->GetNumberField(TEXT("h")), WindowSize.Y / AppScale, RootTolerance) &&
			FMath::IsNearlyEqual(Line->GetNumberField(TEXT("scale")), Scale, RootTolerance);
		if (!bMatch)
		{
			OutError = FString::Printf(TEXT("scene root geometry (%g, %g, %g x %g, scale %g) is not the window area"),
				Line->GetNumberField(TEXT("x")), Line->GetNumberField(TEXT("y")), Line->GetNumberField(TEXT("w")),
				Line->GetNumberField(TEXT("h")), Line->GetNumberField(TEXT("scale")));
		}

		return bMatch;
	}

	OutError = TEXT("scene root has no layout line");
	return false;
}

bool FParityScene::CheckClientSize(FString& OutError) const
{
	using namespace ParityScenePrivate;
	const FVector2D ClientSize = FVector2D(Window->GetClientSizeInScreen()) / Dpi;
	if (!ClientSize.Equals(WindowSize, WindowSizeTolerance))
	{
		OutError = FString::Printf(TEXT("window client size is %s at dpi %g, expected %s"), *ClientSize.ToString(), Dpi,
			*WindowSize.ToString());
		return false;
	}

	return true;
}

FString FParityScene::NodeId(const TSharedPtr<SWidget>& Widget) const
{
	// none·window는 장면 마디 id로 못 쓰는 예약 이름이다(47.6절).
	if (!Widget.IsValid())
	{
		return TEXT("none");
	}

	if (Widget == Window)
	{
		return TEXT("window");
	}

	for (const TPair<FString, TSharedPtr<SWidget>>& Node : Nodes)
	{
		if (Node.Value == Widget)
		{
			return Node.Key;
		}
	}

	return FString::Printf(TEXT("<%s>"), *Widget->GetTypeAsString());
}

void FParityScene::SendMouse(const FString& Kind, const FVector2D& Position, const FKey& Button, int32 User)
{
	FSlateApplication& App = FSlateApplication::Get();
	// 장면 좌표는 논리 단위다. dpi를 곱해 물리 픽셀로 보낸다(47.3절).
	const FVector2D Origin = FVector2D(Window->GetPositionInScreen());
	const FVector2D Screen = Origin + Position * Dpi;
	TSet<FKey>& Pressed = PressedButtons.FindOrAdd(User);
	if (Kind == TEXT("down"))
	{
		Pressed.Add(Button);
	}
	else if (Kind == TEXT("up"))
	{
		Pressed.Remove(Button);
	}

	// 실제 마우스 경로와 같은 커서 포인터 번호다(SlateApplication.cpp 5280행). capture·커서 상태가 이 번호에 걸린다.
	const FVector2D Last = LastScreenPositions.FindOrAdd(User, Origin + ParityScenePrivate::OutsidePosition);
	const FPointerEvent Event(User, FSlateApplication::CursorPointerIndex, Screen, Last, Pressed,
		Kind == TEXT("move") ? EKeys::Invalid : Button, 0.0f, FModifierKeysState());
	LastScreenPositions.Add(User, Screen);
	if (Kind == TEXT("down"))
	{
		App.ProcessMouseButtonDownEvent(Window->GetNativeWindow(), Event);
	}
	else if (Kind == TEXT("up"))
	{
		App.ProcessMouseButtonUpEvent(Event);
	}
	else
	{
		App.ProcessMouseMoveEvent(Event);
	}
}

bool FParityScene::RunStep(const TSharedPtr<FJsonObject>& Step, FString& OutError)
{
	using namespace ParityScenePrivate;
	FSlateApplication& App = FSlateApplication::Get();
	const FString Kind = Step->GetStringField(TEXT("kind"));
	const int32 User = int32(Step->GetNumberField(TEXT("user")));
	if (Kind == TEXT("down") || Kind == TEXT("up") || Kind == TEXT("move"))
	{
		FVector2D Position;
		if (!ReadVector(Step, TEXT("pos"), Position))
		{
			OutError = TEXT("pointer step has no pos");
			return false;
		}

		const FString ButtonName = Step->GetStringField(TEXT("button"));
		FKey Button = EKeys::LeftMouseButton;
		if (ButtonName == TEXT("Right"))
		{
			Button = EKeys::RightMouseButton;
		}
		else if (ButtonName == TEXT("Middle"))
		{
			Button = EKeys::MiddleMouseButton;
		}
		else if (ButtonName != TEXT("Left"))
		{
			OutError = FString::Printf(TEXT("unknown button '%s'"), *ButtonName);
			return false;
		}

		SendMouse(Kind, Position, Button, User);
		return true;
	}

	if (Kind == TEXT("keyDown") || Kind == TEXT("keyUp"))
	{
		const FKey Key(*Step->GetStringField(TEXT("key")));
		if (!Key.IsValid())
		{
			OutError = FString::Printf(TEXT("unknown key '%s'"), *Step->GetStringField(TEXT("key")));
			return false;
		}

		// 보조 키 자신의 사건도 바뀐 상태로 보낸다(OS 순서 — 누름 뒤 상태를 읽는다).
		if (Key.IsModifierKey())
		{
			if (Kind == TEXT("keyDown"))
			{
				HeldModifiers.Add(Key);
			}
			else
			{
				HeldModifiers.Remove(Key);
			}
		}

		const FKeyEvent Event(Key, ModifierState(), User, false, 0, 0);
		if (Kind == TEXT("keyDown"))
		{
			App.ProcessKeyDownEvent(Event);
		}
		else
		{
			App.ProcessKeyUpEvent(Event);
		}

		return true;
	}

	if (Kind == TEXT("focus"))
	{
		const FString Target = Step->GetStringField(TEXT("node"));
		for (const TPair<FString, TSharedPtr<SWidget>>& Node : Nodes)
		{
			if (Node.Key == Target)
			{
				App.SetUserFocus(User, Node.Value, EFocusCause::SetDirectly);
				return true;
			}
		}

		OutError = FString::Printf(TEXT("focus step names unknown node '%s'"), *Target);
		return false;
	}

	if (Kind == TEXT("preprocessor"))
	{
		// 장면에 하나다(생성기가 확인한다). 맨 뒤에 붙인다(47.3절).
		uint32 Handles = 0;
		if (Preprocessor.IsValid() || !ReadEventBits(Step, TEXT("handles"), Handles, OutError))
		{
			OutError = Preprocessor.IsValid() ? TEXT("a scene registers at most one preprocessor") : OutError;
			return false;
		}

		Preprocessor = MakeShared<FParityPreprocessor>(Handles);
		if (!App.RegisterInputPreProcessor(Preprocessor))
		{
			Preprocessor.Reset();
			OutError = TEXT("RegisterInputPreProcessor failed");
			return false;
		}

		return true;
	}

	if (Kind == TEXT("setVisibility") || Kind == TEXT("setEnabled"))
	{
		const FString Target = Step->GetStringField(TEXT("node"));
		const TPair<FString, TSharedPtr<SWidget>>* Found =
			Nodes.FindByPredicate([&Target](const TPair<FString, TSharedPtr<SWidget>>& Node) { return Node.Key == Target; });
		if (!Found)
		{
			OutError = FString::Printf(TEXT("%s step names unknown node '%s'"), *Kind, *Target);
			return false;
		}

		// 커서를 옮기지 않는다 — hover는 다음 frame 단계의 합성 이동까지 그대로다(47.3절).
		if (Kind == TEXT("setEnabled"))
		{
			Found->Value->SetEnabled(Step->GetBoolField(TEXT("enabled")));
			return true;
		}

		EVisibility Visibility;
		if (!ReadVisibility(Step, Visibility, OutError))
		{
			return false;
		}

		Found->Value->SetVisibility(Visibility);
		return true;
	}

	if (Kind == TEXT("openMenu"))
	{
		// SetIsOpen(true, 초점, 사용자)만 부른다. 열린 메뉴는 다음 그리기에서 자리를 잡는다(47.3.4절).
		const FString Target = Step->GetStringField(TEXT("node"));
		const TPair<FString, TSharedPtr<SWidget>>* Found =
			Nodes.FindByPredicate([&Target](const TPair<FString, TSharedPtr<SWidget>>& Node) { return Node.Key == Target; });
		const TSharedPtr<SMenuAnchor>* Menu = Found
			? Menus.FindByPredicate([Found](const TSharedPtr<SMenuAnchor>& Anchor) { return Anchor == Found->Value; })
			: nullptr;
		if (!Menu)
		{
			OutError = FString::Printf(TEXT("openMenu step names '%s', which is not a menu"), *Target);
			return false;
		}

		// 키가 없으면 GetBoolField가 경고만 남기고 거짓을 돌려준다. 조용히 초점 없는 열기가 되지 않게 실패한다.
		bool bFocus = false;
		if (!Step->TryGetBoolField(TEXT("focus"), bFocus))
		{
			OutError = FString::Printf(TEXT("openMenu step on '%s' has no boolean 'focus'"), *Target);
			return false;
		}

		(*Menu)->SetIsOpen(true, bFocus, User);
		return true;
	}

	if (Kind == TEXT("frame"))
	{
		// FSlateUser::SynthesizeCursorMoveIfNeeded와 같은 모양의 합성 이동이다(SlateUser.cpp 738–770행 — 같은 자리
		// 두 개, EKeys::Invalid, 커서 포인터 번호). 사용자 0의 커서는 OS 커서라 그 함수를 그대로 부르지 않고
		// 마지막 포인터 단계 자리로 만든다. 포인터 단계가 없던 사용자는 UE에도 없어 건너뛴다(47.3.3절).
		for (const TPair<int32, FVector2D>& Last : LastScreenPositions)
		{
			const FPointerEvent Event(Last.Key, FSlateApplication::CursorPointerIndex, Last.Value, Last.Value,
				PressedButtons.FindOrAdd(Last.Key), EKeys::Invalid, 0.0f, FModifierKeysState());
			App.ProcessMouseMoveEvent(Event, true);
		}

		return true;
	}

	if (Kind == TEXT("setDpi"))
	{
		// 실제 모니터를 옮길 때처럼 배율과 물리 크기가 함께 바뀐다(47.3절).
		Dpi = float(Step->GetNumberField(TEXT("dpi")));
		FSlateApplication::Get().SetApplicationScale(AppScale * Dpi);
		Window->Resize(WindowSize * Dpi);
		return CheckClientSize(OutError);
	}

	OutError = FString::Printf(TEXT("unknown step kind '%s'"), *Kind);
	return false;
}

TSharedPtr<FJsonObject> FParityScene::StateLine(const FString& StepId) const
{
	using namespace ParityScenePrivate;
	FSlateApplication& App = FSlateApplication::Get();
	TSharedRef<FJsonObject> State = MakeShared<FJsonObject>();
	State->SetStringField(TEXT("step"), StepId);
	TArray<TSharedPtr<FJsonValue>> UserLines;
	for (int32 User = 0; User < Users; ++User)
	{
		TSharedRef<FJsonObject> Line = MakeShared<FJsonObject>();
		// 아직 입력이 없어 UE가 만들지 않은 사용자는 capture·초점이 없다.
		const TSharedPtr<FSlateUser> SlateUser = App.GetUser(User);
		const TSharedPtr<SWidget> Focused = App.GetUserFocusedWidget(User);
		Line->SetNumberField(TEXT("user"), User);
		Line->SetStringField(TEXT("capture"), SlateUser.IsValid() ? NodeId(SlateUser->GetCursorCaptor()) : NodeId(nullptr));
		Line->SetStringField(TEXT("node"), NodeId(Focused));
		FString Cause;
		if (Focused.IsValid())
		{
			const TOptional<EFocusCause> Reason = Focused->HasUserFocus(User);
			Cause = Reason.IsSet() ? FocusCauseName(Reason.GetValue()) : TEXT("Unknown");
		}

		Line->SetStringField(TEXT("cause"), Cause);
		UserLines.Add(MakeShared<FJsonValueObject>(Line));
	}

	State->SetArrayField(TEXT("users"), UserLines);
	// 열린 Menu 마디다. 둘 이상이면 생성기가 모르는 이름으로 실패하게 '<several>'을 적는다(47.3절).
	FString OpenMenu = TEXT("none");
	for (const TSharedPtr<SMenuAnchor>& Menu : Menus)
	{
		if (Menu->IsOpen())
		{
			OpenMenu = OpenMenu == TEXT("none") ? NodeId(Menu) : TEXT("<several>");
		}
	}

	State->SetStringField(TEXT("menu"), OpenMenu);
	return State;
}

TArray<TSharedPtr<FJsonValue>> FParityScene::LayoutLines() const
{
	// 그리기 결과(GetPaintSpaceGeometry)가 아니라 배치를 다시 걸어 읽는다. 안 그려진 마디의 옛 값이 섞이지 않는다(47.3절).
	TArray<TSharedPtr<FJsonValue>> Lines;
	WalkLayout(Window.ToSharedRef(), Window->GetWindowGeometryInWindow(), Lines);
	return Lines;
}

void FParityScene::WalkLayout(const TSharedRef<SWidget>& Widget, const FGeometry& Geometry, TArray<TSharedPtr<FJsonValue>>& OutLines) const
{
	// 접힌 마디와 그 아래는 줄이 없다(47.3절). 메뉴 내용과 그 아래도 없다(팝업 자리는 UV1 밖 — 47.3.4절).
	if (Widget->GetVisibility() == EVisibility::Collapsed || MenuContents.Contains(Widget))
	{
		return;
	}

	const FString Id = NodeId(Widget);
	if (!Id.StartsWith(TEXT("<")) && Id != TEXT("window"))
	{
		const FSlateLayoutTransform Transform = Geometry.GetAccumulatedLayoutTransform();
		TSharedRef<FJsonObject> Line = MakeShared<FJsonObject>();
		Line->SetStringField(TEXT("node"), Id);
		Line->SetNumberField(TEXT("x"), Transform.GetTranslation().X);
		Line->SetNumberField(TEXT("y"), Transform.GetTranslation().Y);
		Line->SetNumberField(TEXT("w"), Geometry.GetLocalSize().X);
		Line->SetNumberField(TEXT("h"), Geometry.GetLocalSize().Y);
		Line->SetNumberField(TEXT("scale"), Transform.GetScale());
		OutLines.Add(MakeShared<FJsonValueObject>(Line));
	}

	// UE는 흐름 방향 전역 값을 Paint에서만 바꾸고 패널 배치가 그 값을 읽는다. 걸음도 같은 값 안에서 배치한다(47.3절,
	// SWidget::ComputeFlowDirection과 같은 규칙 — 그 함수는 protected다).
	EFlowDirection Flow = GSlateFlowDirection;
	switch (Widget->GetFlowDirectionPreference())
	{
	case EFlowDirectionPreference::Culture:
		Flow = FLayoutLocalization::GetLocalizedLayoutDirection();
		break;
	case EFlowDirectionPreference::LeftToRight:
		Flow = EFlowDirection::LeftToRight;
		break;
	case EFlowDirectionPreference::RightToLeft:
		Flow = EFlowDirection::RightToLeft;
		break;
	case EFlowDirectionPreference::Inherit:
		break;
	}

	TGuardValue<EFlowDirection> FlowGuard(GSlateFlowDirection, Flow);
	FArrangedChildren Arranged(EVisibility::All);
	Widget->ArrangeChildren(Geometry, Arranged);
	for (int32 Index = 0; Index < Arranged.Num(); ++Index)
	{
		WalkLayout(Arranged[Index].Widget, Arranged[Index].Geometry, OutLines);
	}
}

TSharedPtr<FJsonObject> FParityScene::Execute(FString& OutError)
{
	using namespace ParityScenePrivate;
	FSlateApplication& App = FSlateApplication::Get();
	const FString SceneId = Scene->GetStringField(TEXT("id"));
	if (!ReadVector(Scene, TEXT("window"), WindowSize))
	{
		OutError = FString::Printf(TEXT("scene '%s' has no window size"), *SceneId);
		return nullptr;
	}

	// 앱 배율은 장면이 정한다. 에디터 설정이 섞이지 않게 시작 값이 1이 아니면 실패한다(47.3절).
	if (App.GetApplicationScale() != 1.0f)
	{
		OutError = FString::Printf(TEXT("scene '%s': application scale is %g before the scene, expected 1"), *SceneId,
			App.GetApplicationScale());
		return nullptr;
	}

	AppScale = float(Scene->GetNumberField(TEXT("appScale")));
	Users = int32(Scene->GetNumberField(TEXT("users")));
	const TSharedPtr<SWidget> Root = BuildNode(Scene->GetObjectField(TEXT("root")), OutError);
	if (!Root.IsValid() || !ApplyNavigation(OutError))
	{
		OutError = FString::Printf(TEXT("scene '%s': %s"), *SceneId, *OutError);
		return nullptr;
	}

	// 사용자는 미리 만들지 않는다. UE는 입력·초점 호출 때 그 사용자를 만든다(GetOrCreateUser는 protected).
	// 창 OS 크기는 장면 크기 × dpi로 정하고, 덤프하는 기계의 모니터 DPI로 다시 늘리지 않는다(47.3절).
	Dpi = float(Scene->GetNumberField(TEXT("dpi")));
	Window = SNew(SWindow)
		.ClientSize(WindowSize * Dpi)
		.AdjustInitialSizeAndPositionForDPIScale(false)
		.ScreenPosition(FVector2D::ZeroVector)
		.AutoCenter(EAutoCenter::None)
		.SizingRule(ESizingRule::FixedSize)
		.CreateTitleBar(false)
		.UseOSWindowBorder(true)
		.HasCloseButton(false)
		.bManualManageDPI(true)
		[
			Root.ToSharedRef()
		];
	App.AddWindow(Window.ToSharedRef(), true);
	// 창 DPI는 native 창 종류와 기계 모니터 DPI에 따라 다르다(FWindowsWindow는 모니터 DPI로 시작하고,
	// 이 덤프 실행에서는 SetDPIScaleFactor(1.5)가 루트 배율에 반영되지 않았다 — 47.3절). 그래서 창 DPI를
	// 1로 고정하고, UE 배치가 쓰는 앱 배율 × 창 DPI 곱(SWindow::GetLocalToWindowTransform, SlatePrepass)을
	// 앱 배율로 만든다. 고정한 뒤에도 1이 아니면 두 번 곱하게 되므로 실패한다.
	Window->SetDPIScaleFactor(1.0f);
	if (Window->GetNativeWindow()->GetDPIScaleFactor() != 1.0f)
	{
		OutError = FString::Printf(TEXT("scene '%s': native window DPI is %g, expected the headless 1"), *SceneId,
			Window->GetNativeWindow()->GetDPIScaleFactor());
		App.DestroyWindowImmediately(Window.ToSharedRef());
		Window.Reset();
		return nullptr;
	}

	App.SetApplicationScale(AppScale * Dpi);
	App.ClearAllUserFocus(EFocusCause::Cleared);
	if (!CheckClientSize(OutError) || !DrawUntilStable(OutError))
	{
		OutError = FString::Printf(TEXT("scene '%s': %s"), *SceneId, *OutError);
		App.SetApplicationScale(1.0f);
		App.DestroyWindowImmediately(Window.ToSharedRef());
		Window.Reset();
		return nullptr;
	}

	// 창 준비 사건은 기록하지 않는다(47.3절).
	FParityRecorder Recorder;
	Recorder.Begin();
	TArray<TSharedPtr<FJsonValue>> States;
	bool bOk = true;
	for (const TSharedPtr<FJsonValue>& Value : Scene->GetArrayField(TEXT("steps")))
	{
		const TSharedPtr<FJsonObject> Step = Value->AsObject();
		const FString StepId = Step->GetStringField(TEXT("id"));
		Recorder.SetStep(StepId);
		if (!RunStep(Step, OutError) || !DrawUntilStable(OutError))
		{
			OutError = FString::Printf(TEXT("scene '%s' step '%s': %s"), *SceneId, *StepId, *OutError);
			bOk = false;
			break;
		}

		States.Add(MakeShared<FJsonValueObject>(StateLine(StepId)));
	}

	Recorder.End();
	// 전처리기가 정리 사건을 소비하지 않게 먼저 뗀다.
	if (Preprocessor.IsValid())
	{
		App.UnregisterInputPreProcessor(Preprocessor);
		Preprocessor.Reset();
	}

	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("id"), SceneId);
	Result->SetArrayField(TEXT("layout"), LayoutLines());
	Result->SetArrayField(TEXT("records"), Recorder.TakeRecords());
	Result->SetArrayField(TEXT("states"), States);

	// 다음 장면에 남지 않게 사용자마다 버튼을 떼고 커서를 창 밖으로 보낸 뒤 창을 없앤다.
	TArray<int32> MovedUsers;
	LastScreenPositions.GetKeys(MovedUsers);
	for (const int32 User : MovedUsers)
	{
		for (const FKey& Button : PressedButtons.FindOrAdd(User).Array())
		{
			SendMouse(TEXT("up"), OutsidePosition, Button, User);
		}

		SendMouse(TEXT("move"), OutsidePosition, EKeys::Invalid, User);
	}

	App.ReleaseAllPointerCapture();
	App.ClearAllUserFocus(EFocusCause::Cleared);
	App.SetApplicationScale(1.0f);
	App.DestroyWindowImmediately(Window.ToSharedRef());
	Window.Reset();
	return bOk ? Result.ToSharedPtr() : nullptr;
}
