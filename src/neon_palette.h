#pragma once
#include <stdint.h>

// Cyberpunk neon palette (RGB565). Body colors live in fishSpecies[];
// these are the paired accent colors for the two-tone clash look.
namespace neon {

constexpr uint16_t kCyan      = 0x07FF;  // (0,255,240)
constexpr uint16_t kMagenta   = 0xF81F;  // approx (255,0,200) -> RGB565
constexpr uint16_t kElecBlue  = 0x28FF;  // (40,140,255)
constexpr uint16_t kAcidGreen = 0x77E5;  // (120,255,40)
constexpr uint16_t kHotPink   = 0xFD75;  // (255,80,180)
constexpr uint16_t kUViolet   = 0x951E;  // (150,40,255)
constexpr uint16_t kAmber     = 0xFD20;  // (255,190,40)
constexpr uint16_t kPlasma    = 0xFA0D;  // (255,120,30)  approx orange
constexpr uint16_t kNeonRed   = 0xF911;  // (255,60,90)
constexpr uint16_t kLilac     = 0xC4DF;  // (200,140,255) approx
constexpr uint16_t kCoreWhite = 0xFFFE;  // (235,250,255) approx
constexpr uint16_t kSeafoam   = 0x4FFF;  // teal-ish accent

// Per-species accent (paired against fishSpecies base color)
constexpr uint16_t kSpeciesAccent[12] = {
    kCyan,       // 0 minnow: acid green body / cyan fin
    kCoreWhite,  // 1 dart: electric blue / white antenna
    kMagenta,    // 2 puffer: hot pink / magenta rings
    kMagenta,    // 3 emperor: amber / magenta filaments
    kCyan,       // 4 jellyfish-fish: UViolet / cyan skirt
    kAmber,      // 5 snapper: neon red / amber scales
    kCyan,       // 6 wrasse: plasma orange / cyan ribs
    kHotPink,    // 7 glider: teal / hot pink glide lines
    kAcidGreen,  // 8 indigo: royal violet / acid star
    kElecBlue,   // 9 starfish: lilac / electric blue burst
    kUViolet,    // 10 tetra: pink white / violet dorsal
    kMagenta,    // 11 minnow: neon yellow / magenta barb
};

// Bubble / flake / seaweed neon colors
constexpr uint16_t kBubbleCore = kCyan;
constexpr uint16_t kBubbleRare = kMagenta;
constexpr uint16_t kFlakeA     = kAmber;
constexpr uint16_t kFlakeB     = kHotPink;
constexpr uint16_t kWeedBase   = 0x2664;  // deep teal-green anchor
constexpr uint16_t kWeedTip    = kCyan;
constexpr uint16_t kSunfishBody = kElecBlue;
constexpr uint16_t kSunfishTent = kMagenta;
constexpr uint16_t kSunfishEye  = kCyan;
constexpr uint16_t kNautilusShell = kLilac;   // pearly lilac whorls
constexpr uint16_t kNautilusTent  = kMagenta;
constexpr uint16_t kNautilusJet   = kCyan;
constexpr uint16_t kSeahorseBody = kNeonRed;
constexpr uint16_t kSeahorseBack = kHotPink;
constexpr uint16_t kSeahorseFin  = kCoreWhite;
constexpr uint16_t kJellyBell    = kCyan;
constexpr uint16_t kJellyTent    = kUViolet;
constexpr uint16_t kSnailShell   = kHotPink;
constexpr uint16_t kSnailBody    = kCyan;
constexpr uint16_t kSquidBody    = kLilac;
constexpr uint16_t kSquidTent    = kCyan;

// Motion feel: ethereal, slow, elegant
constexpr float kWaveSpeed  = 2.6f;   // rad/s of body wave
constexpr float kWaveK      = 0.55f;  // phase gradient per px along body
constexpr float kWaveAmp    = 2.6f;   // px max tail offset

enum GlowLevel : uint8_t { kGlowOff = 0, kGlowLite = 1, kGlowFull = 2 };

}  // namespace neon
