#pragma once

#include "CoreMinimal.h"
#include "Framework/Application/IInputProcessor.h"

// 장면 단계 `preprocessor`가 붙이는 입력 전처리기다(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.3절). 포인터
// 이동·누름·뗌과 키 누름·뗌을 예약 마디 이름 `preprocessor`, 단계 구분 `Preview`로 기록하고, 장면이 정한 사건만
// 처리한다(소비). 다른 입력은 기록하지 않고 처리하지 않는다.
class FParityPreprocessor : public IInputProcessor
{
public:
	// Handles는 SParityProbe::EEventBit 합이다.
	explicit FParityPreprocessor(uint32 InHandles);

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& Event) override;
	virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override;
	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override;
	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override;
	virtual const TCHAR* GetDebugName() const override;

private:
	bool Respond(uint32 Bit, const TCHAR* Event) const;

	uint32 Handles;
};
