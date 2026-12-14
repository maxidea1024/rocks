#include "SParityProbe.h"

#include "ParityRecorder.h"

namespace ParityProbePrivate
{
	static const TCHAR* const PhasePreview = TEXT("Preview");
	static const TCHAR* const PhaseBubble = TEXT("Bubble");
	static const TCHAR* const PhaseDirect = TEXT("Direct");
	static const TCHAR* const ResultHandled = TEXT("Handled");
	static const TCHAR* const ResultUnhandled = TEXT("Unhandled");
	static const TCHAR* const ResultNone = TEXT("None");

	static void Record(const FString& Node, const TCHAR* Event, const TCHAR* Phase, const TCHAR* Result)
	{
		if (FParityRecorder* Recorder = FParityRecorder::Active())
		{
			Recorder->Add(Node, Event, Phase, Result);
		}
	}
}

void SParityProbe::Construct(const FArguments& Args)
{
	Id = Args._Id;
	Size = Args._Size;
	bFocusable = Args._Focusable;
	Handles = Args._Handles;
	PreviewHandles = Args._PreviewHandles;
	Captures = Args._Captures;
	Releases = Args._Releases;
	ChildSlot[Args._Content.Widget];
}

bool SParityProbe::SupportsKeyboardFocus() const
{
	return bFocusable;
}

FVector2D SParityProbe::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const FVector2D Child = SCompoundWidget::ComputeDesiredSize(LayoutScaleMultiplier);
	return FVector2D(FMath::Max(Size.X, Child.X), FMath::Max(Size.Y, Child.Y));
}

FReply SParityProbe::Respond(uint32 Bit, uint32 Handled, const TCHAR* Event, const TCHAR* Phase)
{
	using namespace ParityProbePrivate;
	const bool bHandled = (Handled & Bit) != 0;
	Record(Id, Event, Phase, bHandled ? ResultHandled : ResultUnhandled);
	if (!bHandled)
	{
		return FReply::Unhandled();
	}

	FReply Reply = FReply::Handled();
	if ((Captures & Bit) != 0 && FCString::Strcmp(Phase, PhaseBubble) == 0)
	{
		Reply.CaptureMouse(SharedThis(this));
	}

	if ((Releases & Bit) != 0 && FCString::Strcmp(Phase, PhaseBubble) == 0)
	{
		Reply.ReleaseMouseCapture();
	}

	return Reply;
}

FReply SParityProbe::OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
	return Respond(PointerDown, PreviewHandles, TEXT("PointerDown"), ParityProbePrivate::PhasePreview);
}

FReply SParityProbe::OnMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
	return Respond(PointerDown, Handles, TEXT("PointerDown"), ParityProbePrivate::PhaseBubble);
}

FReply SParityProbe::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	return Respond(PointerUp, Handles, TEXT("PointerUp"), ParityProbePrivate::PhaseBubble);
}

FReply SParityProbe::OnMouseMove(const FGeometry&, const FPointerEvent&)
{
	return Respond(PointerMove, Handles, TEXT("PointerMove"), ParityProbePrivate::PhaseBubble);
}

void SParityProbe::OnMouseEnter(const FGeometry& Geometry, const FPointerEvent& Event)
{
	SCompoundWidget::OnMouseEnter(Geometry, Event);
	ParityProbePrivate::Record(Id, TEXT("PointerEnter"), ParityProbePrivate::PhaseDirect, ParityProbePrivate::ResultNone);
}

void SParityProbe::OnMouseLeave(const FPointerEvent& Event)
{
	SCompoundWidget::OnMouseLeave(Event);
	ParityProbePrivate::Record(Id, TEXT("PointerLeave"), ParityProbePrivate::PhaseDirect, ParityProbePrivate::ResultNone);
}

FReply SParityProbe::OnPreviewKeyDown(const FGeometry&, const FKeyEvent&)
{
	return Respond(KeyDown, PreviewHandles, TEXT("KeyDown"), ParityProbePrivate::PhasePreview);
}

FReply SParityProbe::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if ((Handles & KeyDown) != 0)
	{
		return Respond(KeyDown, Handles, TEXT("KeyDown"), ParityProbePrivate::PhaseBubble);
	}

	// 처리하지 않는 키는 SWidget 기본 동작을 따른다. 초점 가능한 위젯은 Tab·방향키를 navigation 응답으로 바꾼다
	// (SWidget.cpp 416-429행, 47.3절).
	const FReply Reply = SCompoundWidget::OnKeyDown(Geometry, Event);
	ParityProbePrivate::Record(Id, TEXT("KeyDown"), ParityProbePrivate::PhaseBubble,
		Reply.IsEventHandled() ? ParityProbePrivate::ResultHandled : ParityProbePrivate::ResultUnhandled);
	return Reply;
}

FReply SParityProbe::OnKeyUp(const FGeometry&, const FKeyEvent&)
{
	return Respond(KeyUp, Handles, TEXT("KeyUp"), ParityProbePrivate::PhaseBubble);
}

FReply SParityProbe::OnFocusReceived(const FGeometry&, const FFocusEvent&)
{
	ParityProbePrivate::Record(Id, TEXT("FocusReceived"), ParityProbePrivate::PhaseDirect, ParityProbePrivate::ResultNone);
	// SWidget 기본 응답과 같다(초점 통지 응답은 Rocks에 없다).
	return FReply::Unhandled();
}

void SParityProbe::OnFocusLost(const FFocusEvent&)
{
	ParityProbePrivate::Record(Id, TEXT("FocusLost"), ParityProbePrivate::PhaseDirect, ParityProbePrivate::ResultNone);
}
