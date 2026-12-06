#pragma once

#include <Base/NumericLimits.h>
#include <Graphics/DeviceTypes.h>

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다(UE와 같다).
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <Foundation/Foundation.h>
#include <Metal/Metal.h>
#include <QuartzCore/CAMetalLayer.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// MetalGraphics 내부 공용 도구다(Objective-C 참조, 진단 문자열, 상수). 장치 구현 파일(.mm)만 쓴다.
// Objective-C는 수동 참조 계산(MRC, -fno-objc-arc — Docs/Design/MacPlatform.ko.md MD4)이다.
namespace rocks::graphics::metal {

// 그리기별 상수(루트 상수)의 buffer 인덱스다(ShaderSystem 7.2절 2항 Metal 전개).
inline constexpr uint32 RootConstantsBufferIndex = 0;
// 정점 stream n의 buffer 인덱스는 VertexBufferTop - n이다(ShaderSystem 7.2절 4항).
inline constexpr uint32 VertexBufferTop = 30;
// Metal 단계 하나의 buffer 인덱스 수다.
inline constexpr uint32 MaxBufferIndices = 31;
// 버퍼 크기 side table이 담는 칸 수다(셰이더 buffer 인덱스 ≤ 30).
inline constexpr uint32 MaxBufferSizeEntries = 32;
// set*Bytes로 바로 올리는 상수 데이터의 최대 byte 수다(Metal 권장 4 KiB).
inline constexpr uint32 MaxInlineBytes = 4096;
// 서로 다른 SamplerDesc 조합 수의 상한이다(D3D11·D3D12와 같다).
inline constexpr uint32 SamplerCapacity = 256;
inline constexpr uint32 MaxMipLevels = 16;
// iOS 시뮬레이터는 버퍼 위 linear texture(typed view)를 Private 버퍼에만 만든다. 그래서
// 시뮬레이터에서 셰이더 view를 만들 수 있는 버퍼는 Private로 두고 초기 데이터·읽기를 blit으로
// 옮긴다 (Docs/Design/IosPlatform.ko.md 7.1절).
#if TARGET_OS_SIMULATOR
inline constexpr bool ShaderBuffersArePrivate = true;
#else
inline constexpr bool ShaderBuffersArePrivate = false;
#endif
// 업로드 ring 안 원본 정렬이다. buffer → texture blit의 원본 offset은 texel(블록) byte의 배수여야
// 하고 Metal이 받는 형식의 texel·블록 byte는 모두 16의 약수다.
inline constexpr uint64 UploadAlignment = 16;
// 소멸 때까지 놓지 않을 회수 항목의 fence 값이다. 정상 동작 중의 완료 값은 이 값에 닿지 않는다.
inline constexpr uint64 RetainUntilDestructionFence = NumericLimits<uint64>::Max();
// 장치 손실 뒤 fence(MTLSharedEvent)가 갖는 값이다(실패한 command buffer의 완료 처리기가 쓴다).
inline constexpr uint64 LostFenceValue = NumericLimits<uint64>::Max();
// 회수 항목 하나가 쥐는 Objective-C 객체 수의 상한이다(파이프라인: 상태 둘·깊이 상태·descriptor,
// 텍스처: 텍스처, 버퍼 view: 버퍼·texture buffer).
inline constexpr usize MaxRetiredObjects = 4;

// Objective-C 객체 참조 하나다(MRC). 소멸·Reset이 release한다. T는 id<MTLBuffer> 같은 객체 포인터
// 타입이다.
template <class T>
class ObjRef {
public:
    ObjRef() noexcept = default;

    ~ObjRef() {
        Reset();
    }

    ObjRef(ObjRef&& other) noexcept : object_(other.object_) {
        other.object_ = nil;
    }

    ObjRef& operator=(ObjRef&& other) noexcept {
        if (this != &other) {
            Reset();
            object_ = other.object_;
            other.object_ = nil;
        }

        return *this;
    }

    ObjRef(const ObjRef&) = delete;
    ObjRef& operator=(const ObjRef&) = delete;

    // +1 참조를 넘겨받는다(alloc·new·copy·retain한 값).
    static ObjRef Adopt(T object) noexcept {
        ObjRef ref;
        ref.object_ = object;
        return ref;
    }

    // 참조를 하나 더 잡는다(autorelease 값·빌린 값).
    static ObjRef Retain(T object) noexcept {
        ObjRef ref;
        ref.object_ = object;
        [object retain];
        return ref;
    }

    ObjRef Share() const noexcept {
        return Retain(object_);
    }

    T Get() const noexcept {
        return object_;
    }

    explicit operator bool() const noexcept {
        return object_ != nil;
    }

    // 참조를 내놓는다(호출자가 release한다).
    T Detach() noexcept {
        T object = object_;
        object_ = nil;
        return object;
    }

    void Reset() noexcept {
        if (object_ != nil) {
            [object_ release];
            object_ = nil;
        }
    }

private:
    T object_ = nil;
};

// 진단 문자열 조립 칸이다(셰이더 입력 대조 실패, NSError가 붙은 실패 설명). 넘치면 자른다.
class Diagnostic {
public:
    Diagnostic& Text(const char* text) noexcept {
        while (text != nullptr && *text != '\0') {
            Put(*text++);
        }

        return *this;
    }

    Diagnostic& Number(uint32 value) noexcept {
        char digits[12] = {};
        usize count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        while (count > 0) {
            Put(digits[--count]);
        }

        return *this;
    }

    const char* CStr() const noexcept {
        return buffer_;
    }

    usize Length() const noexcept {
        return length_;
    }

    bool Truncated() const noexcept {
        return truncated_;
    }

private:
    void Put(char letter) noexcept {
        if (length_ + 1 < sizeof(buffer_)) {
            buffer_[length_++] = letter;
            buffer_[length_] = '\0';
        } else {
            truncated_ = true;
        }
    }

    char buffer_[512] = {};
    usize length_ = 0;
    bool truncated_ = false;
};

// 정점 원소 형식의 Metal 형식이다(RenderBase 10.4절 표의 Metal 열).
MTLVertexFormat AttributeFormat(VertexFormat format) noexcept;

MTLCompareFunction CompareOf(CompareFunction function) noexcept;
MTLStencilOperation StencilOf(StencilOperation operation) noexcept;
MTLBlendFactor BlendOf(BlendFactor factor) noexcept;
// 알파 계수 자리의 계수다(색 계수를 알파 계수로 바꾼다 — D3D와 같은 의미).
MTLBlendFactor AlphaBlendOf(BlendFactor factor) noexcept;
MTLBlendOperation BlendOperationOf(BlendOperation operation) noexcept;
MTLColorWriteMask WriteMaskOf(ColorWriteMask mask) noexcept;
MTLPrimitiveType PrimitiveOf(PrimitiveTopology topology) noexcept;
MTLPrimitiveTopologyClass TopologyClassOf(PrimitiveTopology topology) noexcept;
MTLCullMode CullOf(CullMode mode) noexcept;
MTLSamplerAddressMode AddressOf(AddressMode mode) noexcept;
MTLSamplerBorderColor BorderOf(BorderColor color) noexcept;
MTLTextureSwizzleChannels SwizzleOf(const ChannelSwizzle& swizzle) noexcept;
// 텍스처 차원(view 차원 포함)과 표본 수의 Metal 텍스처 종류다.
MTLTextureType TextureTypeOf(TextureDimension dimension, uint32 sampleCount) noexcept;

// text를 capacity byte 칸에 NUL로 끝나게 복사한다. 잘렸으면 true다.
bool CopyTruncated(char* out, usize capacity, const char* text) noexcept;

} // namespace rocks::graphics::metal
