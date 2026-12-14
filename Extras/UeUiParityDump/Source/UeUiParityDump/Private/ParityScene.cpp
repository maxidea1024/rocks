#include "ParityScene.h"

#include "Framework/Application/SlateApplication.h"
#include "ParityRecorder.h"
#include "Rendering/DrawElements.h"
#include "SParityProbe.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

namespace ParityScenePrivate
{
	// 장면 정리 때 커서를 보내는 창 밖 자리다(남은 hover를 나가게 한다).
	static const FVector2D OutsidePosition(-10000.0, -10000.0);

	// 창 클라이언트 크기 확인의 허용값(장면 단위)이다. OS 픽셀 반올림만 받는다.
	static constexpr double WindowSizeTolerance = 0.5;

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
	else
	{
		OutError = FString::Printf(TEXT("node '%s' has unsupported type '%s'"), *Id, *Type);
	}

	if (Widget.IsValid())
	{
		Nodes.Emplace(Id, Widget);
	}

	return Widget;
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
	if (!ReadEventBits(Props, TEXT("handles"), Handles, OutError) || !ReadEventBits(Props, TEXT("previewHandles"), PreviewHandles, OutError)
		|| !ReadEventBits(Props, TEXT("captures"), Captures, OutError))
	{
		return nullptr;
	}

	const TArray<TSharedPtr<FJsonValue>>& Children = Node->GetArrayField(TEXT("children"));
	TSharedPtr<SWidget> Child = SNullWidget::NullWidget;
	if (Children.Num() > 1)
	{
		OutError = FString::Printf(TEXT("probe '%s' has more than one child"), *Id);
		return nullptr;
	}

	if (Children.Num() == 1)
	{
		Child = BuildNode(Children[0]->AsObject(), OutError);
		if (!Child.IsValid())
		{
			return nullptr;
		}
	}

	return SNew(SParityProbe)
		.Id(Id)
		.Size(Size)
		.Focusable(Props->GetBoolField(TEXT("focusable")))
		.Handles(Handles)
		.PreviewHandles(PreviewHandles)
		.Captures(Captures)
		[
			Child.ToSharedRef()
		];
}

TSharedPtr<SWidget> FParityScene::BuildStack(bool bVertical, const TSharedPtr<FJsonObject>& Node, FString& OutError)
{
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
		const float Min = float(Slot->GetNumberField(TEXT("min")));
		const float Max = float(Slot->GetNumberField(TEXT("max")));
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
			else if (Rule == TEXT("FillContent"))
			{
				Args.FillContentHeight(Weight);
			}
			else
			{
				OutError = FString::Printf(TEXT("unknown stack rule '%s'"), *Rule);
				return nullptr;
			}

			Args.MinHeight(Min).MaxHeight(Max)[Child.ToSharedRef()];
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
			else if (Rule == TEXT("FillContent"))
			{
				Args.FillContentWidth(Weight);
			}
			else
			{
				OutError = FString::Printf(TEXT("unknown stack rule '%s'"), *Rule);
				return nullptr;
			}

			Args.MinWidth(Min).MaxWidth(Max)[Child.ToSharedRef()];
		}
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
	const FVector2D Origin = FVector2D(Window->GetPositionInScreen());
	const FVector2D Screen = Origin + Position;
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

		const FKeyEvent Event(Key, FModifierKeysState(), User, false, 0, 0);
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
	return State;
}

TArray<TSharedPtr<FJsonValue>> FParityScene::LayoutLines() const
{
	TArray<TSharedPtr<FJsonValue>> Lines;
	for (const TPair<FString, TSharedPtr<SWidget>>& Node : Nodes)
	{
		const FGeometry& Geometry = Node.Value->GetPaintSpaceGeometry();
		const FSlateLayoutTransform Transform = Geometry.GetAccumulatedLayoutTransform();
		TSharedRef<FJsonObject> Line = MakeShared<FJsonObject>();
		Line->SetStringField(TEXT("node"), Node.Key);
		Line->SetNumberField(TEXT("x"), Transform.GetTranslation().X);
		Line->SetNumberField(TEXT("y"), Transform.GetTranslation().Y);
		Line->SetNumberField(TEXT("w"), Geometry.GetLocalSize().X);
		Line->SetNumberField(TEXT("h"), Geometry.GetLocalSize().Y);
		Line->SetNumberField(TEXT("scale"), Transform.GetScale());
		Lines.Add(MakeShared<FJsonValueObject>(Line));
	}

	return Lines;
}

TSharedPtr<FJsonObject> FParityScene::Execute(FString& OutError)
{
	using namespace ParityScenePrivate;
	FSlateApplication& App = FSlateApplication::Get();
	const FString SceneId = Scene->GetStringField(TEXT("id"));
	FVector2D WindowSize;
	if (!ReadVector(Scene, TEXT("window"), WindowSize))
	{
		OutError = FString::Printf(TEXT("scene '%s' has no window size"), *SceneId);
		return nullptr;
	}

	Users = int32(Scene->GetNumberField(TEXT("users")));
	const TSharedPtr<SWidget> Root = BuildNode(Scene->GetObjectField(TEXT("root")), OutError);
	if (!Root.IsValid())
	{
		OutError = FString::Printf(TEXT("scene '%s': %s"), *SceneId, *OutError);
		return nullptr;
	}

	// 사용자는 미리 만들지 않는다. UE는 입력·초점 호출 때 그 사용자를 만든다(GetOrCreateUser는 protected).
	// 창 OS 크기는 장면 크기 × dpi로 정하고, 덤프하는 기계의 모니터 DPI로 다시 늘리지 않는다(47.3절).
	const float Dpi = float(Scene->GetNumberField(TEXT("dpi")));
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
	Window->SetDPIScaleFactor(Dpi);
	const FVector2D ClientSize = FVector2D(Window->GetClientSizeInScreen()) / Dpi;
	if (!ClientSize.Equals(WindowSize, WindowSizeTolerance))
	{
		OutError = FString::Printf(TEXT("scene '%s': window client size is %s, expected %s"), *SceneId, *ClientSize.ToString(),
			*WindowSize.ToString());
		App.DestroyWindowImmediately(Window.ToSharedRef());
		Window.Reset();
		return nullptr;
	}

	App.ClearAllUserFocus(EFocusCause::Cleared);
	Draw();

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
		if (!RunStep(Step, OutError))
		{
			OutError = FString::Printf(TEXT("scene '%s' step '%s': %s"), *SceneId, *StepId, *OutError);
			bOk = false;
			break;
		}

		Draw();
		States.Add(MakeShared<FJsonValueObject>(StateLine(StepId)));
	}

	Recorder.End();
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
	App.DestroyWindowImmediately(Window.ToSharedRef());
	Window.Reset();
	return bOk ? Result.ToSharedPtr() : nullptr;
}
