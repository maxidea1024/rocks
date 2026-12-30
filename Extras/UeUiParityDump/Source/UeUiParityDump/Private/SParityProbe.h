#pragma once

#include "CoreMinimal.h"
#include "Input/NavigationReply.h"
#include "Widgets/SCompoundWidget.h"

// 장면 마디 `Probe`다(47.3절). 원하는 크기는 지정 크기와 자식 원하는 크기의 성분별 큰 값이다. 받은 입력을
// 기록기에 적고, 장면이 정한 사건만 처리한다.
class SParityProbe : public SCompoundWidget
{
public:
	// 처리·capture를 정하는 사건 bit다. 장면의 사건 이름과 같은 순서다.
	enum EEventBit : uint32
	{
		PointerDown = 1u << 0,
		PointerUp = 1u << 1,
		PointerMove = 1u << 2,
		KeyDown = 1u << 3,
		KeyUp = 1u << 4,
	};

	SLATE_BEGIN_ARGS(SParityProbe)
		: _Size(FVector2D::ZeroVector)
		, _Focusable(false)
		, _Handles(0)
		, _PreviewHandles(0)
		, _Captures(0)
		, _Releases(0)
		, _KeyNavigation(true)
	{}
		SLATE_ARGUMENT(FString, Id)
		SLATE_ARGUMENT(FVector2D, Size)
		SLATE_ARGUMENT(bool, Focusable)
		SLATE_ARGUMENT(uint32, Handles)
		SLATE_ARGUMENT(uint32, PreviewHandles)
		SLATE_ARGUMENT(uint32, Captures)
		SLATE_ARGUMENT(uint32, Releases)
		SLATE_ARGUMENT(bool, KeyNavigation)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

	// 방향 하나의 경계 규칙을 정한다(47.3.5절). Explicit는 Target이 받는 위젯이고, Custom·CustomBoundary는 Target을
	// 돌려주는 위임이다(FNavigationMetaData와 같은 모양). 대상이 뒤에 만들어질 수 있어 장면을 다 만든 뒤 부른다.
	void SetNavigation(EUINavigation Direction, EUINavigationRule Rule, TSharedPtr<SWidget> Target);

	virtual bool SupportsKeyboardFocus() const override;
	virtual FReply OnPreviewMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void OnMouseEnter(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void OnMouseLeave(const FPointerEvent& Event) override;
	virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply OnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual FReply OnFocusReceived(const FGeometry& Geometry, const FFocusEvent& Event) override;
	virtual void OnFocusLost(const FFocusEvent& Event) override;
	virtual FNavigationReply OnNavigation(const FGeometry& Geometry, const FNavigationEvent& Event) override;

	const FString& GetId() const
	{
		return Id;
	}

protected:
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	// 사건 하나에 응답을 만들고 기록한다. Bit가 Handled 집합에 있으면 처리한다.
	FReply Respond(uint32 Bit, uint32 Handled, const TCHAR* Event, const TCHAR* Phase);

	FString Id;
	FVector2D Size = FVector2D::ZeroVector;
	bool bFocusable = false;
	uint32 Handles = 0;
	uint32 PreviewHandles = 0;
	uint32 Captures = 0;
	uint32 Releases = 0;
	bool bKeyNavigation = true;

	// 방향(EUINavigation 앞 여섯)마다의 규칙과 대상이다.
	static constexpr int32 DirectionCount = 6;
	EUINavigationRule Rules[DirectionCount] = {EUINavigationRule::Escape, EUINavigationRule::Escape, EUINavigationRule::Escape,
		EUINavigationRule::Escape, EUINavigationRule::Escape, EUINavigationRule::Escape};
	TWeakPtr<SWidget> Targets[DirectionCount];
};
