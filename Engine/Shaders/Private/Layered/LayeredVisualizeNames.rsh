// 다층 표면 시각화가 찍는 이름이다(Docs/Design/LayeredSurface 13.3절). 이름 하나가 ASCII 16글자이고 uint마다 네
// 글자를 낮은 byte부터 담는다. 남는 자리는 0이다.
#pragma once

// 화소의 배치(Shared/LayeredVisualizeLayout.h LayeredVisualizeKind*)다.
static const uint4 LayeredKindNames[16] = {
    uint4(0x74706D45u, 0x00000079u, 0x00000000u, 0x00000000u), // Empty
    uint4(0x706D6953u, 0x0000656Cu, 0x00000000u, 0x00000000u), // Simple
    uint4(0x676E6953u, 0x7320656Cu, 0x0062616Cu, 0x00000000u), // Single slab
    uint4(0x706D6F43u, 0x0078656Cu, 0x00000000u, 0x00000000u), // Complex
    uint4(0x65746157u, 0x00000072u, 0x00000000u, 0x00000000u), // Water
    uint4(0x72696148u, 0x00000000u, 0x00000000u, 0x00000000u), // Hair
    uint4(0x00657945u, 0x00000000u, 0x00000000u, 0x00000000u), // Eye
    uint4(0x6E6F6F54u, 0x00000000u, 0x00000000u, 0x00000000u), // Toon
    uint4(0x63657053u, 0x206C6169u, 0x706D6F63u, 0x0078656Cu), // Special complex
    uint4(0x61656C43u, 0x6F632072u, 0x00007461u, 0x00000000u), // Clear coat
    uint4(0x746F6C43u, 0x00000068u, 0x00000000u, 0x00000000u), // Cloth
    uint4(0x70617257u, 0x00000000u, 0x00000000u, 0x00000000u), // Wrap
    uint4(0x666F7250u, 0x00656C69u, 0x00000000u, 0x00000000u), // Profile
    uint4(0x2D6F7754u, 0x65646973u, 0x72772064u, 0x00007061u), // Two-sided wrap
    uint4(0x67756F52u, 0x65722068u, 0x63617266u, 0x6E6F6974u), // Rough refraction
    uint4(0x66754247u, 0x00726566u, 0x00000000u, 0x00000000u) // GBuffer
};

// 산란 종류(LayeredScatter*)다.
static const uint4 LayeredScatterNames[8] = {
    uint4(0x656E6F4Eu, 0x00000000u, 0x00000000u, 0x00000000u), // None
    uint4(0x70617257u, 0x00000000u, 0x00000000u, 0x00000000u), // Wrap
    uint4(0x2D6F7754u, 0x65646973u, 0x72772064u, 0x00007061u), // Two-sided wrap
    uint4(0x66666944u, 0x6F697375u, 0x0000006Eu, 0x00000000u), // Diffusion
    uint4(0x666F7250u, 0x00656C69u, 0x00000000u, 0x00000000u), // Profile
    uint4(0x706D6953u, 0x7620656Cu, 0x6D756C6Fu, 0x00000065u), // Simple volume
    uint4(0x64616853u, 0x0000776Fu, 0x00000000u, 0x00000000u), // Shadow
    uint4(0x656E6F4Eu, 0x00000000u, 0x00000000u, 0x00000000u) // None
};

static const uint4 LayeredAnswerNames[2] = {
    uint4(0x00006F4Eu, 0x00000000u, 0x00000000u, 0x00000000u), // No
    uint4(0x00736559u, 0x00000000u, 0x00000000u, 0x00000000u) // Yes
};
