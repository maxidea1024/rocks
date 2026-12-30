#pragma once

#include <Plume/PlumeCurveLut.h>

namespace rocks {

// LUT 굽기 설정이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.3절).
// - useLut: 거짓이면 성분 수만큼 0인 LUT(UE SetDefaultLUT — 표본은 키 길).
// - optimize·threshold: 최적화 여부와 실효 임계값(포트의 override를 반영한 값 — 0 이하이면 최적화
//   안 함).
//
// 사용 예:
//   const PlumeCurveLutSettings settings = port.LutSettings();
struct PlumeCurveLutSettings {
    bool useLut = true;
    bool optimize = true;
    float threshold = PlumeCurveLutDefaultOptimizeThreshold;
};

} // namespace rocks
