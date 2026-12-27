#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::terrain_bench {

// 쿠킹한 지형 텍스처의 크기와 올리는 시간을 재는 방법이다(Docs/Design/Terrain 12.5절, TN12a6).
struct CookedBenchOptions {
    // 되풀이하는 횟수다. 0이면 재지 않는다.
    uint32 rounds = 0;
    // 지형 높이 파일이다(little-endian 16 bit, 행 우선). 정점은 CookedBenchSide()개씩 정사각형이다.
    // 비면 잡음 없는 언덕을 만들어 쓴다.
    StringView heightsPath{};
    // 칠 layer마다의 8 bit weight 파일이다(높이와 같은 정점 배치). heightsPath가 있을 때만 쓴다.
    // 비면 높이 구간으로 나눈 layer 넷을 만들어 쓴다.
    Span<const StringView> weightPaths{};
};

// 재는 지형의 한 변 정점 수다(component 8 × 8, component마다 subsection 63 quad 2 × 2).
int32 CookedBenchSide() noexcept;

// component마다 쿠킹한 다음, 레벨을 올릴 때 하는 일(레벨 bulk 풀기, 형식 읽기, heightmap 풀기,
// weightmap 풀기)의 시간을 재서 중앙값과 가장 느린 component를 찍는다. 크기는 텍스처 원본, 행,
// 레벨 bulk까지 압축한 것을 찍고, weightmap에서 쓰지 않는 channel의 비율도 찍는다.
//
// 사용 예:
//   CookedBenchOptions options;
//   options.rounds = 20;
//   const bool measured = RunCookedBench(options);
//
// 쟀으면 참이다. 파일을 읽지 못하거나 크기가 틀리면, 쿠킹이나 풀기가 실패하면 까닭을 찍고 거짓이다.
bool RunCookedBench(const CookedBenchOptions& options) noexcept;

} // namespace rocks::terrain_bench
