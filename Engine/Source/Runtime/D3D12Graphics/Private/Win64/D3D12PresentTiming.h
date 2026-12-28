#pragma once

#include <Graphics/PresentTimeline.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <dxgi1_6.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::graphics::d3d12 {

// 방금 성공한 Present의 번호를 inputTime(ns)과 함께 적고, DXGI가 알린 마지막으로 화면에 나온
// present 를 찾아 입력–화면 지연(ns)을 돌려준다(Docs/Design/Renderer 57.7절 FG4). 새로 알려진 것이
// 없거나 화면이 통계를 주지 않으면(합성기를 거치는 창, 찢김 허용) 0이다. Present를 부른 스레드에서
// 부른다.
uint64 RecordPresentTiming(IDXGISwapChain3& swapChain, PresentTimeline& timeline,
                           uint64 inputTime) noexcept;

} // namespace rocks::graphics::d3d12
