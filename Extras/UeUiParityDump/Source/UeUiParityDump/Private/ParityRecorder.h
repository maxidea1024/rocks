#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

// 기록 줄을 모은다(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.3절 기록 줄 어휘). 장면 하나를 실행하는
// 동안만 켜 두고, 켜져 있지 않을 때 들어온 사건(창 준비 중 사건)은 버린다.
class FParityRecorder
{
public:
	// 지금 실행 중인 기록기다. 없으면 nullptr이다.
	static FParityRecorder* Active();

	void Begin();
	void End();

	// 다음 기록 줄이 속할 단계 id다.
	void SetStep(const FString& InStep);

	// 기록 줄 하나를 더한다. Event·Phase·Result는 47.3절 어휘 이름이다.
	void Add(const FString& Node, const TCHAR* Event, const TCHAR* Phase, const TCHAR* Result);

	TArray<TSharedPtr<FJsonValue>> TakeRecords();

private:
	FString Step;
	TArray<TSharedPtr<FJsonValue>> Records;
};
