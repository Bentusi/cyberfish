#pragma once
#include <stdint.h>

// Vector outline geometry for the neon creatures. Coordinates are local:
// +x = head side, -x = tail side, y down, in pixels (int8).
namespace neon {

struct Seg {
  int8_t x0, y0, x1, y1;
};

// role: 0=body, 1=accent; waveW 0..7 part flexibility; back: draws 2.5D rear layer
struct Part {
  const Seg* segs;
  uint8_t n;
  uint8_t role;
  uint8_t waveW;
  uint8_t back;
};

struct CritterDef {
  const Part* parts;
  uint8_t nParts;
  int8_t halfLen;
  int8_t eyeX, eyeY;
};

// ---- Fish 0: Small Minnow (diamond) ----
inline constexpr Seg f0body[] = {{-8,0,-2,-4},{-2,-4,6,-2},{6,-2,8,0},{8,0,6,2},{6,2,-2,4},{-2,4,-8,0}};
inline constexpr Seg f0tail[] = {{-8,0,-13,-3},{-8,0,-13,3},{0,-3,2,-6}};
inline constexpr Part f0parts[] = {
    {f0body, 6, 0, 3, 1}, {f0tail, 3, 1, 7, 0}};

// ---- Fish 1: Blue Dart (torpedo + ribs + antenna) ----
inline constexpr Seg f1body[] = {{-10,-1,8,-3},{8,-3,10,0},{10,0,8,3},{8,3,-10,1},{-10,1,-10,-1}};
inline constexpr Seg f1rib[] = {{1,-2,0,0},{0,0,1,2},{4,-2,3,0},{3,0,4,2},{7,-2,6,0},{6,0,7,2}};
inline constexpr Seg f1tail[] = {{-10,-1,-14,-4},{-10,1,-14,4},{10,0,14,-4}};
inline constexpr Part f1parts[] = {
    {f1body, 5, 0, 3, 1}, {f1rib, 6, 1, 2, 0}, {f1tail, 3, 1, 7, 0}};

// ---- Fish 2: Pink Puffer (rings) ----
inline constexpr Seg f2main[] = {{6,0,4,4},{4,4,0,6},{0,6,-4,4},{-4,4,-6,0},{-6,0,-4,-4},{-4,-4,0,-6},{0,-6,4,-4},{4,-4,6,0}};
inline constexpr Seg f2small[] = {{9,-1,8,1},{8,1,6,1},{6,1,7,-1},{7,-1,9,-1}};
inline constexpr Seg f2tail[] = {{-6,0,-10,-3},{-6,0,-10,3}};
inline constexpr Part f2parts[] = {
    {f2main, 8, 0, 2, 1}, {f2small, 4, 1, 1, 0}, {f2tail, 2, 1, 6, 0}};

// ---- Fish 3: Golden Emperor (tall + filaments) ----
inline constexpr Seg f3body[] = {{-6,0,-2,-6},{-2,-6,5,-5},{5,-5,9,-2},{9,-2,9,2},{9,2,5,5},{5,5,-2,6},{-2,6,-6,0}};
inline constexpr Seg f3rib[] = {{0,-5,-1,0},{-1,0,0,5},{4,-4,3,0},{3,0,4,4}};
inline constexpr Seg f3fil[] = {{-6,0,-10,-4},{-6,0,-10,4},{2,-6,4,-12},{2,6,0,12}};
inline constexpr Part f3parts[] = {
    {f3body, 7, 0, 3, 1}, {f3rib, 4, 1, 2, 0}, {f3fil, 4, 1, 6, 0}};

// ---- Fish 4: Purple Bell (jellyfish-fish) ----
inline constexpr Seg f4bell[] = {{-7,-2,-4,-6},{-4,-6,0,-7},{0,-7,4,-6},{4,-6,7,-2}};
inline constexpr Seg f4skirt[] = {{-7,-2,-5,0},{-5,0,-2,-2},{-2,-2,1,0},{1,0,4,-2},{4,-2,7,-2}};
inline constexpr Seg f4inner[] = {{2,-3,0,-1},{0,-1,-2,-3},{-2,-3,0,-5},{0,-5,2,-3}};
inline constexpr Seg f4tail[] = {{0,0,-3,5},{-3,5,-6,3}};
inline constexpr Part f4parts[] = {
    {f4bell, 4, 0, 2, 1}, {f4skirt, 5, 1, 3, 0}, {f4inner, 4, 1, 1, 0}, {f4tail, 2, 1, 6, 0}};

// ---- Fish 5: Red Snapper (spindle + fork) ----
inline constexpr Seg f5body[] = {{-9,0,-4,-5},{-4,-5,4,-5},{4,-5,9,-3},{9,-3,10,0},{10,0,9,3},{9,3,4,5},{4,5,-4,5},{-4,5,-9,0}};
inline constexpr Seg f5rib[] = {{0,-4,-1,0},{-1,0,0,4},{3,-4,2,0},{2,0,3,4},{6,-3,5,0},{5,0,6,3}};
inline constexpr Seg f5tail[] = {{-9,0,-15,-5},{-9,0,-15,0},{-9,0,-15,5}};
inline constexpr Part f5parts[] = {
    {f5body, 8, 0, 3, 1}, {f5rib, 6, 1, 2, 0}, {f5tail, 3, 1, 7, 0}};

// ---- Fish 6: Orange Wrasse (streamlined) ----
inline constexpr Seg f6body[] = {{-11,0,-6,-2},{-6,-2,4,-3},{4,-3,9,-2},{9,-2,12,0},{12,0,9,2},{9,2,4,3},{4,3,-6,2},{-6,2,-11,0}};
inline constexpr Seg f6rib[] = {{-3,2,-2,-2},{0,2,1,-2},{3,2,4,-2},{6,1,7,-2}};
inline constexpr Seg f6fin[] = {{-6,-2,-1,-5},{-1,-5,4,-3},{12,0,14,-1},{-11,0,-15,-3},{-11,0,-15,3}};
inline constexpr Part f6parts[] = {
    {f6body, 8, 0, 3, 1}, {f6rib, 4, 1, 2, 0}, {f6fin, 5, 1, 6, 0}};

// ---- Fish 7: Teal Glider (flat wedge) ----
inline constexpr Seg f7body[] = {{-10,0,-4,-3},{-4,-3,6,-3},{6,-3,10,0},{10,0,6,3},{6,3,-4,3},{-4,3,-10,0}};
inline constexpr Seg f7rib[] = {{-1,-3,-2,0},{-2,0,-1,3},{2,-3,1,0},{1,0,2,3},{5,-2,4,0},{4,0,5,2}};
inline constexpr Seg f7fin[] = {{2,2,-2,6},{0,2,-4,6},{-10,0,-13,-2},{-10,0,-13,2}};
inline constexpr Part f7parts[] = {
    {f7body, 6, 0, 3, 1}, {f7rib, 6, 1, 2, 0}, {f7fin, 4, 1, 6, 0}};

// ---- Fish 8: Royal Indigo (crest + star) ----
inline constexpr Seg f8body[] = {{-9,0,-3,-5},{-3,-5,5,-5},{5,-5,9,-2},{9,-2,9,2},{9,2,5,5},{5,5,-3,5},{-3,5,-9,0}};
inline constexpr Seg f8crest[] = {{9,-2,12,-6},{7,-4,8,-8},{5,-5,3,-9}};
inline constexpr Seg f8star[] = {{0,-1,0,3},{-2,1,2,1},{-1,0,1,2},{1,0,-1,2}};
inline constexpr Seg f8tail[] = {{-9,0,-14,-4},{-9,0,-14,4}};
inline constexpr Part f8parts[] = {
    {f8body, 7, 0, 3, 1}, {f8crest, 3, 1, 1, 0}, {f8star, 4, 1, 2, 0}, {f8tail, 2, 1, 7, 0}};

// ---- Fish 9: Lilac Star (burst fins) ----
inline constexpr Seg f9body[] = {{-9,0,-2,-4},{-2,-4,6,-4},{6,-4,10,0},{10,0,6,4},{6,4,-2,4},{-2,4,-9,0}};
inline constexpr Seg f9rib[] = {{0,-4,-1,0},{-1,0,0,4},{3,-4,2,0},{2,0,3,4}};
inline constexpr Seg f9burst[] = {{-1,-4,-4,-9},{-1,-4,-1,-10},{-1,-4,2,-9},{-1,-4,4,-7},{-1,-4,0,-6}};
inline constexpr Seg f9tail[] = {{-9,0,-13,-3},{-9,0,-13,3}};
inline constexpr Part f9parts[] = {
    {f9body, 6, 0, 3, 1}, {f9rib, 4, 1, 2, 0}, {f9burst, 5, 1, 5, 0}, {f9tail, 2, 1, 7, 0}};

// ---- Fish 10: Pink Tetra (small) ----
inline constexpr Seg f10body[] = {{-7,0,-1,-4},{-1,-4,5,-2},{5,-2,7,0},{7,0,5,2},{5,2,-1,4},{-1,4,-7,0}};
inline constexpr Seg f10fin[] = {{-1,-4,2,-6},{2,-6,5,-2},{-7,0,-10,-2},{-7,0,-10,2}};
inline constexpr Part f10parts[] = {
    {f10body, 6, 0, 3, 1}, {f10fin, 4, 1, 6, 0}};

// ---- Fish 11: Yellow Minnow (thin) ----
inline constexpr Seg f11body[] = {{-8,0,-2,-2},{-2,-2,8,-1},{8,-1,11,0},{11,0,8,1},{8,1,-2,2},{-2,2,-8,0}};
inline constexpr Seg f11fin[] = {{-8,0,-12,-2},{-8,0,-12,2},{9,1,11,3},{0,-2,1,2}};
inline constexpr Part f11parts[] = {
    {f11body, 6, 0, 3, 1}, {f11fin, 4, 1, 6, 0}};

inline constexpr CritterDef kFishDefs[12] = {
    {f0parts, 2, 13, 6, 0},
    {f1parts, 3, 14, 8, 0},
    {f2parts, 3, 10, 2, -1},
    {f3parts, 3, 12, 7, 0},
    {f4parts, 4, 7, -3, -3},
    {f5parts, 3, 15, 7, 0},
    {f6parts, 3, 15, 9, 0},
    {f7parts, 3, 13, 7, 0},
    {f8parts, 4, 14, 6, 0},
    {f9parts, 4, 13, 7, 0},
    {f10parts, 2, 10, 5, 0},
    {f11parts, 2, 12, 8, 0},
};

}  // namespace neon
