// LUT 셰이더 상수 텍스처의 칸 번호다(Docs/Design/Renderer 51.8.4절 PP5a). C++ Renderer/Private/PostColorValues.h와
// 같은 값이다. 텍스처는 높이 1의 RGBA32Float이다.
#pragma once

// CombineLutCompute다. film: (기울기, toe, shoulder, 검은 끝).
static const int ColorLutFilm = 0;
// (흰 끝, 파랑 보정, 색역 확장, 톤 곡선의 정도)다.
static const int ColorLutFilmMore = 1;
// 흰색 균형 행렬의 세 줄이다. 셋째 줄 w는 켬(0·1)이다.
static const int ColorLutWhiteBalance = 2;
// 구간마다 다섯 칸(채도, 대비, 1 ÷ gamma, gain, offset)이고 어두운·중간·밝은 차례다.
static const int ColorLutGrades = 5;
static const int ColorLutGradeStride = 5;
// (1 ÷ 어두운 구간의 끝, 밝은 구간의 시작, 1 ÷ 밝은 구간의 폭, 켬)이다.
static const int ColorLutGradeRange = 20;
// 표시 색 이차식의 (a, b, c)다.
static const int ColorLutPolynomial = 21;
// fade의 배율 rgb와 덮는 색 rgba다.
static const int ColorLutFadeScale = 22;
static const int ColorLutFadeOverlay = 23;
// LUT 텍스처 넷의 가중, (원래 색의 가중, BT.1886 되돌림, ACES LUT의 한 변), LUT 텍스처 넷의 높이다.
static const int ColorLutWeights = 24;
static const int ColorLutOptions = 25;
static const int ColorLutHeights = 26;

// AcesOutputLut2Compute다. AP1 → 원추 행렬의 세 줄이고 w는 (AP1 상한, 입력 무채색 응답, 장면 배율)이다.
static const int Aces2ApToCone = 0;
// 원추 → limiting 행렬의 세 줄이고 w는 (limiting 무채색 응답, RGB 상한, 0)이다.
static const int Aces2ConeToLimit = 3;
static const int Aces2LimitToOutput = 6;
// Color/AcesOutputTransform2.rsh Aces2Parameters의 lightness·tone·hull·chroma다.
static const int Aces2Lightness = 9;
static const int Aces2Tone = 10;
static const int Aces2Hull = 11;
static const int Aces2Chroma = 12;

// AcesOutputLut1Compute다. Color/AcesOutputTransform1.rsh Aces1Parameters의 ends·middle·low·high와
// (last, 장면 배율, 0)이다.
static const int Aces1Ends = 0;
static const int Aces1Middle = 1;
static const int Aces1Low = 2;
static const int Aces1High = 3;
static const int Aces1Last = 4;
// AP1 → 출력 색역 행렬의 세 줄이다.
static const int Aces1ToOutput = 5;
