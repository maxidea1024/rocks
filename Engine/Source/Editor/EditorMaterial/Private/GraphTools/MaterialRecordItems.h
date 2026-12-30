#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks::nodegraph {

class NodePropertyReader;
class NodePropertyWriter;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 노드 속성의 배열을 고쳐 쓰는 도구다. 배열은 원소 Record의 목록으로 옮겼다가
// NodePropertyWriter::WriteRecordArray로 쓴다.
//
// 사용 예:
//   Array<Array<uint8>> items(allocator);
//   if (auto copied = CopyRecordItems(allocator, reader, "inputs", schema, IndexNone, items);
//       !copied) { return copied; }
//   NodePropertyWriter fresh(allocator, schema);
//   (void)AddRecordItem(fresh, items);
//   (void)writer.WriteRecordArray("inputs", schema, items.View());

// source의 field 배열에서 앞의 count개를 out에 복사한다(모자라면 있는 만큼). 오류: 속성 Record
// 오류, 할당 실패.
Result<void> CopyRecordItems(Allocator& allocator, nodegraph::NodePropertyReader& source,
                             StringView field, const TypeSchema& element, usize count,
                             Array<Array<uint8>>& out) noexcept;

// item을 끝내 out의 끝에 더한다. 오류는 CopyRecordItems와 같다.
Result<void> AddRecordItem(nodegraph::NodePropertyWriter& item, Array<Array<uint8>>& out) noexcept;

} // namespace rocks::editor
