#pragma once

// 외부 라이브러리(libtiff·OpenEXRCore·libjpeg-turbo) 할당 연결은 RasterCodec 공용 구현이다 —
// 호출하는 곳은 raster::detail:: 이름을 그대로 쓴다(namespace 범위 using으로 다시 내보내지 않는다).
#include <RasterCodec/Detail/ExternalAllocation.h>
