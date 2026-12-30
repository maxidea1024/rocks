#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 이어 쓸 수 없는 단위 파일에서 어긋난 항목이다(IGN025의 detail — Docs/Design/Ignis 14.10.12절).
// 진단 파일에 남으므로 값을 바꾸지 않는다.
enum class BakeUnitFileField : uint8 {
    None = 0,
    FormatVersion = 1,
    SceneRevision = 2,
    Backend = 3,
    BackendVersion = 4,
    Unit = 5,
    TargetSamples = 6,
    // 항목은 맞지만 내용이 손상됐다(해시·크기·값 범위).
    Content = 7,
    // 볼륨의 격자나 벽돌이 다르다.
    VolumeTree = 8,
};

// 항목 수다(None 포함).
inline constexpr uint32 BakeUnitFileFieldCount = 9;

// 진단 문구에 쓰는 항목 이름이다(정적 문자열).
constexpr const char* BakeUnitFileFieldName(BakeUnitFileField field) noexcept {
    switch (field) {
    case BakeUnitFileField::FormatVersion:
        return "file format version";
    case BakeUnitFileField::SceneRevision:
        return "bake scene revision";
    case BakeUnitFileField::Backend:
        return "backend";
    case BakeUnitFileField::BackendVersion:
        return "backend version";
    case BakeUnitFileField::Unit:
        return "work unit";
    case BakeUnitFileField::TargetSamples:
        return "sample count";
    case BakeUnitFileField::Content:
        return "file content";
    case BakeUnitFileField::VolumeTree:
        return "volume lightmap layout";
    case BakeUnitFileField::None:
        break;
    }

    return "none";
}

} // namespace rocks::ignis
