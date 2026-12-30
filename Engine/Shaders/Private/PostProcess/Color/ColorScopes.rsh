// 색 보정 가시화의 CS 둘이 같이 쓰는 버퍼 배치다(Docs/Design/Renderer 51.8.7절 PP5b). 칸은 uint이고 번호는 byte가 아니라
// uint 단위다. C++ ColorScopeLayout과 같다.
//   - parade: 열 × 3 채널 × 1024칸(1024배 정수),
//   - vector scope: 1024(세로 Cb) × 1024(가로 Cr),
//   - histogram: 3 채널 × 1024칸, 그 뒤에 채널마다 가장 큰 칸 값 셋.
// 앞에서 포함할 것: Common/ShaderPrelude.rsh.
#pragma once

static const uint ColorScopeBins = 1024;
// parade 칸에 소수 몫을 담는 배율이다.
static const float ColorScopeFraction = 1024.0;

uint ColorScopeParadeIndex(uint column, uint channel, uint bin) {
    return (column * 3u + channel) * ColorScopeBins + bin;
}

uint ColorScopeVectorIndex(uint columns, uint blueBin, uint redBin) {
    return columns * 3u * ColorScopeBins + blueBin * ColorScopeBins + redBin;
}

uint ColorScopeHistogramIndex(uint columns, uint channel, uint bin) {
    return (columns * 3u + ColorScopeBins + channel) * ColorScopeBins + bin;
}

uint ColorScopeLargestIndex(uint columns, uint channel) {
    return (columns * 3u + ColorScopeBins + 3u) * ColorScopeBins + channel;
}
