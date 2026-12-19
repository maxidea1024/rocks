#pragma once

#include <Core/Result.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <Serialization/Archive.h>

// BakeScene chunk 하나의 원래 byte 표기다(Docs/Design/Ignis 14.8.3절 "표기"). 파일 조립(압축·해시·
// 테이블)은 BakeSceneFile.cpp가 한다.
namespace rocks::bake_scene_codec {

// scene의 kind chunk를 writer 뒤에 쓴다(schema 판 먼저). 오류: writer 오류(OutOfMemory·
// CapacityExceeded).
Result<void> EncodeChunk(const BakeScene& scene, BakeSceneChunk kind,
                         ArchiveWriter& writer) noexcept;

// reader의 kind chunk를 읽어 scene에 채운다. 끝까지 읽고 남는 byte가 없어야 한다. 오류: 표기
// 위반(잘림·bool·enum 범위·schema 판·남는 byte) CorruptData, 할당 실패 OutOfMemory.
Result<void> DecodeChunk(BakeSceneChunk kind, ArchiveReader& reader, BakeScene& scene) noexcept;

} // namespace rocks::bake_scene_codec
