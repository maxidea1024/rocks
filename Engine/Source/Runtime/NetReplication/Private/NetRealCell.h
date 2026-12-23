#pragma once

#include <NetReplication/NetValueNode.h>

// 실수·벡터·회전 값을 상태 칸과 bit로 옮긴다(Docs/Design/GameNetworking 6.3절). 네 가지 형태(Real,
// Vector, Rotation, Angles)가 성분 수와 방식만 다르고 길은 같다.
namespace rocks::net::real_cell {

// 어느 방식이든 이 크기 안에 든다(double 성분 넷).
inline constexpr usize MaxBytes = 32;

uint32 StateBytes(const NetValueNode& node, const NetEncoding& encoding) noexcept;
uint32 StateAlignment(const NetValueNode& node, const NetEncoding& encoding) noexcept;
uint64 MaxBits(const NetValueNode& node, const NetEncoding& encoding) noexcept;

// 칸을 0(회전은 항등, 방향은 +X)으로 채운다. 범위에 0이 없으면 가장 가까운 끝이다.
void Initialize(const NetValueNode& node, uint8* cell) noexcept;

void Quantize(const NetValueNode& node, const void* value, uint8* cell, bool& clamped) noexcept;
void Dequantize(const NetValueNode& node, const uint8* cell, void* value) noexcept;

// wire가 node.stored와 다르면 그 방식으로 다시 바꿔 싣고 읽는다.
void Write(const NetValueNode& node, const NetEncoding& wire, const uint8* cell,
           NetBitWriter& writer) noexcept;
void Read(const NetValueNode& node, const NetEncoding& wire, NetBitReader& reader,
          uint8* cell) noexcept;

} // namespace rocks::net::real_cell
