#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Span.h>
#include <WorldBody/WorldBodyTypes.h>

namespace rocks {

// 쿠킹한 본문 하나의 콘텐츠 해시 입력이다. 서버와 클라이언트가 같은 레벨과 prefab을 쓰는지 접속할
// 때 견주는 값에 든다(Docs/Design/GameNetworking 6.69절). 레벨, 스트리밍 셀, prefab의 쿠킹 처리기가
// 함께 쓴다.
//
// bytes는 압축하기 전의 Cooked 본문이고 types와 subobjects는 그 본문의 지문 표다. 본문은 기본값과의
// 차이만 담으므로 표가 없으면 기본값만 다른 두 콘텐츠가 같아진다. 실패는 writer의 상태로 남는다.
//
// 사용 예:
//   NuggetKeyWriter writer;
//   WriteWorldBodyContent(writer, cooked.bytes.View(), cooked.description.types.View(),
//                         cooked.description.subobjects.View());
//   auto hash = writer.Finish();
ROCKS_WORLDBODYEDITOR_API void
WriteWorldBodyContent(NuggetKeyWriter& writer, Span<const uint8> bytes,
                      Span<const WorldBodyType> types,
                      Span<const WorldBodySubobject> subobjects) noexcept;

} // namespace rocks
