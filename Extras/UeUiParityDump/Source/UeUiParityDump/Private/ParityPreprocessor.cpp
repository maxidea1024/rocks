#include "ParityPreprocessor.h"

#include "ParityRecorder.h"
#include "SParityProbe.h"

FParityPreprocessor::FParityPreprocessor(uint32 InHandles)
	: Handles(InHandles)
{
}

void FParityPreprocessor::Tick(const float, FSlateApplication&, TSharedRef<ICursor>)
{
}

bool FParityPreprocessor::Respond(uint32 Bit, const TCHAR* Event) const
{
	const bool bHandled = (Handles & Bit) != 0;
	if (FParityRecorder* Recorder = FParityRecorder::Active())
	{
		Recorder->Add(TEXT("preprocessor"), Event, TEXT("Preview"), bHandled ? TEXT("Handled") : TEXT("Unhandled"));
	}

	return bHandled;
}

bool FParityPreprocessor::HandleKeyDownEvent(FSlateApplication&, const FKeyEvent&)
{
	return Respond(SParityProbe::KeyDown, TEXT("KeyDown"));
}

bool FParityPreprocessor::HandleKeyUpEvent(FSlateApplication&, const FKeyEvent&)
{
	return Respond(SParityProbe::KeyUp, TEXT("KeyUp"));
}

bool FParityPreprocessor::HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent&)
{
	return Respond(SParityProbe::PointerMove, TEXT("PointerMove"));
}

bool FParityPreprocessor::HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent&)
{
	return Respond(SParityProbe::PointerDown, TEXT("PointerDown"));
}

bool FParityPreprocessor::HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent&)
{
	return Respond(SParityProbe::PointerUp, TEXT("PointerUp"));
}

const TCHAR* FParityPreprocessor::GetDebugName() const
{
	return TEXT("UeUiParityDump");
}
