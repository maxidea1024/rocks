#pragma once

#include <Platform/Memory.h>

namespace rocks::mesh_settings {

// 두 값의 비트가 같은지다(-0.0과 +0.0도 가른다 — 저장 byte가 같은지로 판정한다).
template <class T>
bool SameBits(const T& left, const T& right) noexcept {
    return platform::MemoryEquals(&left, &right, sizeof(T));
}

} // namespace rocks::mesh_settings
