#pragma once

#include "CoreMinimal.h"
#include "Hash/Blake3.h"

namespace RocksExport
{
	// 콘텐츠 해시 hex의 글자 수다(BLAKE3-256 32 byte의 소문자 hex).
	inline constexpr int32 ContentHashHexChars = 64;

	// 교환 묶음의 콘텐츠 해시다(UnrealExchange 11.3절). blob 이름(내용 주소)과 Rocks 리더의 검증이 쓰는
	// BLAKE3-256(UE FBlake3 — Rocks ContentHasher와 같은 함수)의 소문자 hex 64자다.
	//
	// 사용 예:
	//   const FString Hex = RocksExport::ContentHashHex(Bytes.GetData(), Bytes.Num());
	//
	// Size가 0이면 Data는 nullptr이어도 된다.
	inline FString ContentHashHex(const void* Data, uint64 Size)
	{
		return LexToString(FBlake3::HashBuffer(Data, Size));
	}

	// 조각으로 넣은 해시기의 지금까지 입력의 소문자 hex 64자다(해시기는 바뀌지 않는다).
	inline FString ContentHashHex(const FBlake3& Hasher)
	{
		return LexToString(Hasher.Finalize());
	}
}
